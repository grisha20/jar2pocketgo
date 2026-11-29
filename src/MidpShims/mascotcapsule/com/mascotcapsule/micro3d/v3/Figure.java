package com.mascotcapsule.micro3d.v3;

import jar2pocketgo.NativeBridge;
import jar2pocketgo.PakResources;

public class Figure {
    private static final int[] V2_BITS = new int[] { 8, 10, 13, 16 };
    private static final int[] POOL_NORMALS = new int[] { 0, 0, 4096, 0, 0, -4096, 0, 0 };

    private Texture[] textures = new Texture[0];
    private int selectedTex = 0;
    int numPatterns = 1;
    int numTexSlots = 1;
    private int activePattern = 0;
    private int dynamicPattern = 0;

    /* Bone-local geometry and skeleton for live MTRA skinning */
    private int numVerts;
    private int[] vx, vy, vz;
    private int[] nx, ny, nz;
    private int numBones;
    private int[] boneSegVerts;
    private int[] boneParent;
    private int[] bindBoneMats412;
    private int[] scratchBoneMats412;
    private int[] worldBoneMats412;
    private final int[] tmpLocalMat412 = new int[12];
    private int[] wx, wy, wz;
    private short[] wnx, wny, wnz;

    /* Colored triangle source references + flattened Q16.16 buffers */
    private int cTriCount;
    private int[] cTriV;      /* 3 vertex indices per tri */
    private int[] cTriPat;    /* pattern bitmask (0 = always visible) */
    private byte[] cTriBucket;/* material bucket 0..9 */
    int cBucketMask;
    int[] cPosQ16;
    int[] cColorsArgb;
    short[] cNormsQ14;
    short[] cIndicesU16;
    int cVertCount;
    int cIdxCount;

    /* Textured triangle source references + flattened Q16.16 buffers */
    private int tTriCount;
    private int[] tTriV;      /* 3 vertex indices per tri */
    private int[] tTriPat;    /* pattern bitmask */
    private int[] tTriTex;    /* texture slot index */
    private byte[] tTriBucket;/* material bucket 0..9 */
    int tBucketMask;
    int[] tPosQ16;
    short[] tNormsQ14;
    short[] tIndicesU16;
    int[] tUvPx;
    int[] tUvQ16;
    int lastTexW = -1;
    int lastTexH = -1;
    int tVertCount;
    int tIdxCount;

    /* Posture cache to skip redundant skinning */
    private ActionTable lastAct;
    private int lastActionIdx = -1;
    private int lastFrameQ16 = Integer.MIN_VALUE;

    public Figure(byte[] b) {
        if (b == null) throw new NullPointerException();
        parseMbac(b);
    }

    public Figure(String name) {
        if (name == null) throw new NullPointerException();
        byte[] data = PakResources.readAllBytes(name);
        if (data == null && !name.startsWith("/")) {
            data = PakResources.readAllBytes("/" + name);
        }
        if (data != null) {
            parseMbac(data);
        } else {
            NativeBridge.logOnce(512, "MascotCapsule Figure resource not found: " + name);
        }
    }

    public void setPosture(ActionTable act, int action, int frame) {
        if (act == null || numBones <= 0 || numVerts <= 0) return;
        if (act == lastAct && action == lastActionIdx && frame == lastFrameQ16) return;
        lastAct = act;
        lastActionIdx = action;
        lastFrameQ16 = frame;

        if (scratchBoneMats412 == null || scratchBoneMats412.length < numBones * 12) {
            scratchBoneMats412 = new int[numBones * 12];
        }
        if (act.evaluateFrame(action, frame, scratchBoneMats412)) {
            int dp = act.getDynamicPattern(action, frame);
            this.dynamicPattern = (dp >= 0) ? dp : 0;
            applyBonePose(scratchBoneMats412);
        }
    }

    public void setTexture(Texture tex) {
        if (tex == null) throw new NullPointerException();
        this.textures = new Texture[] { tex };
        this.selectedTex = 0;
    }

    public void setTexture(Texture[] tex) {
        if (tex == null) throw new NullPointerException();
        this.textures = tex;
        this.selectedTex = 0;
    }

    public Texture getTexture() {
        if (textures.length == 0) return null;
        return (selectedTex >= 0 && selectedTex < textures.length) ? textures[selectedTex] : textures[0];
    }

    Texture getTextureAt(int slot) {
        if (textures.length == 0) return null;
        if (slot >= 0 && slot < textures.length && textures[slot] != null) return textures[slot];
        return getTexture();
    }

    public int getNumTextures() { return textures.length; }
    public int getNumPattern() { return numPatterns; }

    public void selectTexture(int idx) {
        if (idx >= 0 && idx < textures.length) this.selectedTex = idx;
    }

    public void setPattern(int pattern) {
        if (this.activePattern != pattern) {
            this.activePattern = pattern;
            rebuildActiveIndices();
        }
    }

    public int getPattern() { return activePattern; }
    public void dispose() {}

    int[] getNormalizedUvQ16(int texW, int texH) {
        if (tUvPx == null || tVertCount <= 0 || texW <= 0 || texH <= 0) return null;
        if (tUvQ16 != null && lastTexW == texW && lastTexH == texH) return tUvQ16;
        if (tUvQ16 == null || tUvQ16.length < tVertCount * 2) {
            tUvQ16 = new int[tVertCount * 2];
        }
        for (int i = 0; i < tVertCount; i++) {
            tUvQ16[i * 2]     = (tUvPx[i * 2] << 16) / texW;
            tUvQ16[i * 2 + 1] = (tUvPx[i * 2 + 1] << 16) / texH;
        }
        lastTexW = texW;
        lastTexH = texH;
        return tUvQ16;
    }

    private static byte encodeMatBucket(int mat) {
        int colorkey = (mat & 1) != 0 ? 1 : 0;
        int blend = (mat >> 1) & 3; /* 0=normal, 1=half, 2=add, 3=sub */
        int dbl = (mat & 0x10) != 0 ? 1 : 0;
        if (blend == 0) {
            /* 0: opaque single, 1: opaque double, 2: colorkey single, 3: colorkey double */
            return (byte) ((colorkey << 1) | dbl);
        }
        /* 4: half, 5: half+ck, 6: add, 7: add+ck, 8: sub, 9: sub+ck */
        return (byte) (4 + ((blend - 1) << 1) + colorkey);
    }

    int buildColoredIndicesForBucket(int bucket, short[] outIdx) {
        if (cTriCount <= 0 || cTriBucket == null) return 0;
        int mask = activePattern | dynamicPattern;
        int out = 0;
        for (int t = 0; t < cTriCount; t++) {
            if (cTriBucket[t] != bucket) continue;
            int p = cTriPat[t];
            if (p != 0 && (p & mask) == 0) continue;
            int b = t * 3;
            outIdx[out++] = (short) b;
            outIdx[out++] = (short) (b + 1);
            outIdx[out++] = (short) (b + 2);
        }
        return out;
    }

    int buildIndicesForTexBucket(int texSlot, int bucket, short[] outIdx) {
        if (tTriCount <= 0 || tTriTex == null || tTriBucket == null) return 0;
        int mask = activePattern | dynamicPattern;
        int out = 0;
        for (int t = 0; t < tTriCount; t++) {
            if (tTriTex[t] != texSlot) continue;
            if (tTriBucket[t] != bucket) continue;
            int p = tTriPat[t];
            if (p != 0 && (p & mask) == 0) continue;
            int b = t * 3;
            outIdx[out++] = (short) b;
            outIdx[out++] = (short) (b + 1);
            outIdx[out++] = (short) (b + 2);
        }
        return out;
    }

    private void rebuildActiveIndices() {
        int mask = activePattern | dynamicPattern;
        if (cTriCount > 0 && cIndicesU16 != null) {
            int out = 0;
            for (int t = 0; t < cTriCount; t++) {
                int p = cTriPat[t];
                if (p != 0 && (p & mask) == 0) continue;
                int b = t * 3;
                cIndicesU16[out++] = (short) b;
                cIndicesU16[out++] = (short) (b + 1);
                cIndicesU16[out++] = (short) (b + 2);
            }
            cIdxCount = out;
        }
        if (tTriCount > 0 && tIndicesU16 != null) {
            int out = 0;
            for (int t = 0; t < tTriCount; t++) {
                int p = tTriPat[t];
                if (p != 0 && (p & mask) == 0) continue;
                int b = t * 3;
                tIndicesU16[out++] = (short) b;
                tIndicesU16[out++] = (short) (b + 1);
                tIndicesU16[out++] = (short) (b + 2);
            }
            tIdxCount = out;
        }
    }

    private void applyBonePose(int[] actionMats412) {
        if (numBones > 0 && bindBoneMats412 != null) {
            int vCursor = 0;
            for (int b = 0; b < numBones; b++) {
                int lo = b * 12;
                int parent = boneParent[b];
                if (actionMats412 != null && !isIdentity412(actionMats412, lo)) {
                    /* Mascot Capsule v3: local = bindBoneMat * actionMat, world = parentWorld * local */
                    mulMat412(bindBoneMats412, lo, actionMats412, lo, tmpLocalMat412, 0);
                    if (parent >= 0 && parent < b) {
                        mulMat412(worldBoneMats412, parent * 12, tmpLocalMat412, 0, worldBoneMats412, lo);
                    } else {
                        System.arraycopy(tmpLocalMat412, 0, worldBoneMats412, lo, 12);
                    }
                } else {
                    if (parent >= 0 && parent < b) {
                        mulMat412(worldBoneMats412, parent * 12, bindBoneMats412, lo, worldBoneMats412, lo);
                    } else {
                        System.arraycopy(bindBoneMats412, lo, worldBoneMats412, lo, 12);
                    }
                }
                int m00 = worldBoneMats412[lo],      m01 = worldBoneMats412[lo + 1], m02 = worldBoneMats412[lo + 2], m03 = worldBoneMats412[lo + 3];
                int m10 = worldBoneMats412[lo + 4],  m11 = worldBoneMats412[lo + 5], m12 = worldBoneMats412[lo + 6], m13 = worldBoneMats412[lo + 7];
                int m20 = worldBoneMats412[lo + 8],  m21 = worldBoneMats412[lo + 9], m22 = worldBoneMats412[lo + 10], m23 = worldBoneMats412[lo + 11];
                int seg = boneSegVerts[b];
                for (int k = 0; k < seg && vCursor < numVerts; k++, vCursor++) {
                    int x = vx[vCursor], y = vy[vCursor], z = vz[vCursor];
                    wx[vCursor] = ((m00 * x + m01 * y + m02 * z) >> 12) + m03;
                    wy[vCursor] = ((m10 * x + m11 * y + m12 * z) >> 12) + m13;
                    wz[vCursor] = ((m20 * x + m21 * y + m22 * z) >> 12) + m23;
                    if (wnx != null) {
                        int bx = nx[vCursor], by = ny[vCursor], bz = nz[vCursor];
                        wnx[vCursor] = (short) (((m00 * bx + m01 * by + m02 * bz) >> 12) << 2);
                        wny[vCursor] = (short) (((m10 * bx + m11 * by + m12 * bz) >> 12) << 2);
                        wnz[vCursor] = (short) (((m20 * bx + m21 * by + m22 * bz) >> 12) << 2);
                    }
                }
            }
        } else {
            System.arraycopy(vx, 0, wx, 0, numVerts);
            System.arraycopy(vy, 0, wy, 0, numVerts);
            System.arraycopy(vz, 0, wz, 0, numVerts);
            if (wnx != null) {
                for (int i = 0; i < numVerts; i++) {
                    wnx[i] = (short) (nx[i] << 2);
                    wny[i] = (short) (ny[i] << 2);
                    wnz[i] = (short) (nz[i] << 2);
                }
            }
        }

        /* Update flattened Q16.16 buffers in-place (zero allocation!) */
        if (cTriCount > 0 && cPosQ16 != null) {
            for (int i = 0; i < cVertCount; i++) {
                int vi = cTriV[i];
                int d3 = i * 3;
                cPosQ16[d3]     = wx[vi] << 16;
                cPosQ16[d3 + 1] = wy[vi] << 16;
                cPosQ16[d3 + 2] = wz[vi] << 16;
                if (cNormsQ14 != null) {
                    cNormsQ14[d3]     = wnx[vi];
                    cNormsQ14[d3 + 1] = wny[vi];
                    cNormsQ14[d3 + 2] = wnz[vi];
                }
            }
        }
        if (tTriCount > 0 && tPosQ16 != null) {
            for (int i = 0; i < tVertCount; i++) {
                int vi = tTriV[i];
                int d3 = i * 3;
                tPosQ16[d3]     = wx[vi] << 16;
                tPosQ16[d3 + 1] = wy[vi] << 16;
                tPosQ16[d3 + 2] = wz[vi] << 16;
                if (tNormsQ14 != null) {
                    tNormsQ14[d3]     = wnx[vi];
                    tNormsQ14[d3 + 1] = wny[vi];
                    tNormsQ14[d3 + 2] = wnz[vi];
                }
            }
        }
        rebuildActiveIndices();
    }

    private static boolean isIdentity412(int[] m, int o) {
        return m[o] == 4096 && m[o + 1] == 0 && m[o + 2] == 0 && m[o + 3] == 0
            && m[o + 4] == 0 && m[o + 5] == 4096 && m[o + 6] == 0 && m[o + 7] == 0
            && m[o + 8] == 0 && m[o + 9] == 0 && m[o + 10] == 4096 && m[o + 11] == 0;
    }

    private static void mulMat412(int[] a, int ao, int[] b, int bo, int[] dst, int d) {
        int a00 = a[ao],     a01 = a[ao + 1], a02 = a[ao + 2], a03 = a[ao + 3];
        int a10 = a[ao + 4], a11 = a[ao + 5], a12 = a[ao + 6], a13 = a[ao + 7];
        int a20 = a[ao + 8], a21 = a[ao + 9], a22 = a[ao + 10], a23 = a[ao + 11];
        int b00 = b[bo],     b01 = b[bo + 1], b02 = b[bo + 2], b03 = b[bo + 3];
        int b10 = b[bo + 4], b11 = b[bo + 5], b12 = b[bo + 6], b13 = b[bo + 7];
        int b20 = b[bo + 8], b21 = b[bo + 9], b22 = b[bo + 10], b23 = b[bo + 11];

        dst[d]      = (a00 * b00 + a01 * b10 + a02 * b20) >> 12;
        dst[d + 1]  = (a00 * b01 + a01 * b11 + a02 * b21) >> 12;
        dst[d + 2]  = (a00 * b02 + a01 * b12 + a02 * b22) >> 12;
        dst[d + 3]  = ((a00 * b03 + a01 * b13 + a02 * b23) >> 12) + a03;

        dst[d + 4]  = (a10 * b00 + a11 * b10 + a12 * b20) >> 12;
        dst[d + 5]  = (a10 * b01 + a11 * b11 + a12 * b21) >> 12;
        dst[d + 6]  = (a10 * b02 + a11 * b12 + a12 * b22) >> 12;
        dst[d + 7]  = ((a10 * b03 + a11 * b13 + a12 * b23) >> 12) + a13;

        dst[d + 8]  = (a20 * b00 + a21 * b10 + a22 * b20) >> 12;
        dst[d + 9]  = (a20 * b01 + a21 * b11 + a22 * b21) >> 12;
        dst[d + 10] = (a20 * b02 + a21 * b12 + a22 * b22) >> 12;
        dst[d + 11] = ((a20 * b03 + a21 * b13 + a22 * b23) >> 12) + a23;
    }

    private void parseMbac(byte[] data) {
        if (data.length < 16 || data[0] != 'M' || data[1] != 'B') {
            NativeBridge.logOnce(513, "MascotCapsule Figure: invalid MBAC header");
            return;
        }
        BitReader r = new BitReader(data);
        r.pos = 2;
        int ver = r.u8();
        int pad = r.u8();
        if (pad != 0 || ver < 2 || ver > 5) {
            NativeBridge.logOnce(514, "MascotCapsule Figure: unsupported MBAC version " + ver);
            return;
        }

        int vfmt, nfmt, pfmt, bfmt;
        if (ver > 3) {
            vfmt = r.u8(); nfmt = r.u8(); pfmt = r.u8(); bfmt = r.u8();
        } else {
            vfmt = 1; nfmt = 0; pfmt = 1; bfmt = 1;
        }
        if (bfmt != 1) return;

        int nv = r.u16();
        int numPolyT3 = r.u16();
        int numPolyT4 = r.u16();
        int nb = r.u16();

        int numPolyC3 = 0, numPolyC4 = 0, numTextures = 1, numColors = 0;
        this.numPatterns = 1;
        if (pfmt >= 3) {
            numPolyC3 = r.u16();
            numPolyC4 = r.u16();
            numTextures = r.u16();
            this.numPatterns = r.u16();
            numColors = r.u16();
        }
        if (nv <= 0 || nv > 21845) return;
        this.numVerts = nv;
        this.numBones = nb;
        this.numTexSlots = Math.max(1, numTextures);

        int[][][] patterns = new int[numPatterns][numTextures + 1][2];
        if (ver == 5) {
            for (int i = 0; i < numPatterns; i++) {
                patterns[i][0][0] = r.u16();
                patterns[i][0][1] = r.u16();
                for (int j = 1; j <= numTextures; j++) {
                    patterns[i][j][0] = r.u16();
                    patterns[i][j][1] = r.u16();
                }
            }
        } else {
            patterns[0][0][0] = numPolyC3;
            patterns[0][0][1] = numPolyC4;
            if (numTextures > 0) {
                patterns[0][1][0] = numPolyT3;
                patterns[0][1][1] = numPolyT4;
            }
        }

        /* 1. Vertices */
        vx = new int[nv]; vy = new int[nv]; vz = new int[nv];
        if (vfmt == 1) {
            for (int i = 0; i < nv; i++) {
                vx[i] = r.s16(); vy[i] = r.s16(); vz[i] = r.s16();
            }
        } else if (vfmt == 2) {
            int got = 0;
            while (got < nv) {
                int chunk = r.ubits(8);
                int bits = V2_BITS[(chunk >> 6) & 3];
                int cnt = (chunk & 0x3F) + 1;
                for (int i = 0; i < cnt && got < nv; i++, got++) {
                    vx[got] = r.sbits(bits); vy[got] = r.sbits(bits); vz[got] = r.sbits(bits);
                }
            }
        } else {
            return;
        }
        r.clearCache();

        /* 2. Normals */
        if (nfmt == 1) {
            nx = new int[nv]; ny = new int[nv]; nz = new int[nv];
            for (int i = 0; i < nv; i++) {
                nx[i] = r.s16(); ny[i] = r.s16(); nz[i] = r.s16();
            }
        } else if (nfmt == 2) {
            nx = new int[nv]; ny = new int[nv]; nz = new int[nv];
            for (int i = 0; i < nv; i++) {
                int x = r.ubits(7);
                if (x == 64) {
                    int type = r.ubits(3);
                    if (type > 5) type = 0;
                    nz[i] = POOL_NORMALS[type];
                    ny[i] = POOL_NORMALS[type + 1];
                    nx[i] = POOL_NORMALS[type + 2];
                } else {
                    int sx = (x << 25) >> 19;
                    int sy = (r.ubits(7) << 25) >> 19;
                    int sign = r.ubits(1);
                    int dq = 4096 * 4096 - sx * sx - sy * sy;
                    int sz = dq > 0 ? (int) Math.sqrt(dq) : 0;
                    if (sign == 1) sz = -sz;
                    nx[i] = sx; ny[i] = sy; nz[i] = sz;
                }
            }
        }
        r.clearCache();

        /* Assign pattern & texture index to each polygon C3/C4 and T3/T4 */
        int[] polyCPat = new int[numPolyC3 + numPolyC4];
        int[] polyTPat = new int[numPolyT3 + numPolyT4];
        int[] polyTTex = new int[numPolyT3 + numPolyT4];
        int c3i = 0, c4i = numPolyC3, t3i = 0, t4i = numPolyT3;
        for (int p = 0; p < numPatterns; p++) {
            int pBit = (p == 0) ? 0 : (1 << p);
            int cnt = patterns[p][0][0];
            for (int k = 0; k < cnt && c3i < polyCPat.length; k++) polyCPat[c3i++] = pBit;
            cnt = patterns[p][0][1];
            for (int k = 0; k < cnt && c4i < polyCPat.length; k++) polyCPat[c4i++] = pBit;
            for (int j = 0; j < numTextures; j++) {
                cnt = patterns[p][j + 1][0];
                for (int k = 0; k < cnt && t3i < polyTPat.length; k++) { polyTPat[t3i] = pBit; polyTTex[t3i] = j; t3i++; }
                cnt = patterns[p][j + 1][1];
                for (int k = 0; k < cnt && t4i < polyTPat.length; k++) { polyTPat[t4i] = pBit; polyTTex[t4i] = j; t4i++; }
            }
        }

        /* 3. Colored polygons */
        int totalC = numPolyC3 + numPolyC4;
        if (totalC > 0) {
            int matBits = r.u8();
            int vidxBits = r.u8();
            int colBits = r.u8();
            int cidBits = r.u8();
            r.u8();
            int[] palette = new int[Math.max(1, numColors)];
            for (int i = 0; i < numColors; i++) {
                int cr = r.ubits(colBits), cg = r.ubits(colBits), cb = r.ubits(colBits);
                if (colBits < 8 && colBits > 0) {
                    cr <<= (8 - colBits); cg <<= (8 - colBits); cb <<= (8 - colBits);
                }
                palette[i] = 0xFF000000 | ((cr & 0xFF) << 16) | ((cg & 0xFF) << 8) | (cb & 0xFF);
            }
            int maxCTri = numPolyC3 + numPolyC4 * 2;
            cTriV = new int[maxCTri * 3];
            cTriPat = new int[maxCTri];
            cTriBucket = new byte[maxCTri];
            cColorsArgb = new int[maxCTri * 3];
            cTriCount = 0;
            cBucketMask = 0;
            for (int i = 0; i < numPolyC3; i++) {
                int mat = r.ubits(matBits);
                byte bkt = encodeMatBucket(mat & ~1); /* colored polys have no texture colorkey */
                cBucketMask |= (1 << bkt);
                int a = r.ubits(vidxBits), b = r.ubits(vidxBits), c = r.ubits(vidxBits);
                int cid = r.ubits(cidBits);
                int col = (cid >= 0 && cid < palette.length) ? palette[cid] : 0xFFFFFFFF;
                if (a < nv && b < nv && c < nv) {
                    int o = cTriCount * 3;
                    cTriV[o] = a; cTriV[o + 1] = b; cTriV[o + 2] = c;
                    cColorsArgb[o] = col; cColorsArgb[o + 1] = col; cColorsArgb[o + 2] = col;
                    cTriPat[cTriCount] = polyCPat[i];
                    cTriBucket[cTriCount] = bkt;
                    cTriCount++;
                }
            }
            for (int i = 0; i < numPolyC4; i++) {
                int mat = r.ubits(matBits);
                byte bkt = encodeMatBucket(mat & ~1);
                cBucketMask |= (1 << bkt);
                int a = r.ubits(vidxBits), b = r.ubits(vidxBits), c = r.ubits(vidxBits), d = r.ubits(vidxBits);
                int cid = r.ubits(cidBits);
                int col = (cid >= 0 && cid < palette.length) ? palette[cid] : 0xFFFFFFFF;
                int pat = polyCPat[numPolyC3 + i];
                if (a < nv && b < nv && c < nv && d < nv) {
                    int o = cTriCount * 3;
                    cTriV[o] = a; cTriV[o + 1] = b; cTriV[o + 2] = c;
                    cColorsArgb[o] = col; cColorsArgb[o + 1] = col; cColorsArgb[o + 2] = col;
                    cTriPat[cTriCount] = pat;
                    cTriBucket[cTriCount] = bkt;
                    cTriCount++;
                    o = cTriCount * 3;
                    /* MBAC quads use Z-strip order (a,b,c,d): tris are (a,b,c) and (b,d,c) */
                    cTriV[o] = b; cTriV[o + 1] = d; cTriV[o + 2] = c;
                    cColorsArgb[o] = col; cColorsArgb[o + 1] = col; cColorsArgb[o + 2] = col;
                    cTriPat[cTriCount] = pat;
                    cTriBucket[cTriCount] = bkt;
                    cTriCount++;
                }
            }
            cVertCount = cTriCount * 3;
            cPosQ16 = new int[cVertCount * 3];
            cNormsQ14 = (nx != null) ? new short[cVertCount * 3] : null;
            cIndicesU16 = new short[cVertCount];
        }

        /* 4. Textured polygons */
        int totalT = numPolyT3 + numPolyT4;
        if (totalT > 0) {
            int maxTTri = numPolyT3 + numPolyT4 * 2;
            tTriV = new int[maxTTri * 3];
            tTriPat = new int[maxTTri];
            tTriTex = new int[maxTTri];
            tTriBucket = new byte[maxTTri];
            tUvPx = new int[maxTTri * 6];
            tTriCount = 0;
            tBucketMask = 0;
            if (pfmt == 3) {
                int matBits = r.ubits(8);
                int vidxBits = r.ubits(8);
                int uvBits = r.ubits(8);
                r.ubits(8);
                for (int i = 0; i < numPolyT3; i++) {
                    int mat = r.ubits(matBits);
                    byte bkt = encodeMatBucket(mat);
                    tBucketMask |= (1 << bkt);
                    int a = r.ubits(vidxBits), b = r.ubits(vidxBits), c = r.ubits(vidxBits);
                    int u0 = r.ubits(uvBits), v0 = r.ubits(uvBits);
                    int u1 = r.ubits(uvBits), v1 = r.ubits(uvBits);
                    int u2 = r.ubits(uvBits), v2 = r.ubits(uvBits);
                    if (a < nv && b < nv && c < nv) {
                        int o = tTriCount * 3;
                        int uo = tTriCount * 6;
                        tTriV[o] = a; tTriV[o + 1] = b; tTriV[o + 2] = c;
                        tUvPx[uo] = u0; tUvPx[uo + 1] = v0;
                        tUvPx[uo + 2] = u1; tUvPx[uo + 3] = v1;
                        tUvPx[uo + 4] = u2; tUvPx[uo + 5] = v2;
                        tTriPat[tTriCount] = polyTPat[i];
                        tTriTex[tTriCount] = polyTTex[i];
                        tTriBucket[tTriCount] = bkt;
                        tTriCount++;
                    }
                }
                for (int i = 0; i < numPolyT4; i++) {
                    int mat = r.ubits(matBits);
                    byte bkt = encodeMatBucket(mat);
                    tBucketMask |= (1 << bkt);
                    int a = r.ubits(vidxBits), b = r.ubits(vidxBits), c = r.ubits(vidxBits), d = r.ubits(vidxBits);
                    int u0 = r.ubits(uvBits), v0 = r.ubits(uvBits);
                    int u1 = r.ubits(uvBits), v1 = r.ubits(uvBits);
                    int u2 = r.ubits(uvBits), v2 = r.ubits(uvBits);
                    int u3 = r.ubits(uvBits), v3 = r.ubits(uvBits);
                    int pat = polyTPat[numPolyT3 + i];
                    int texIdx = polyTTex[numPolyT3 + i];
                    if (a < nv && b < nv && c < nv && d < nv) {
                        int o = tTriCount * 3;
                        int uo = tTriCount * 6;
                        tTriV[o] = a; tTriV[o + 1] = b; tTriV[o + 2] = c;
                        tUvPx[uo] = u0; tUvPx[uo + 1] = v0;
                        tUvPx[uo + 2] = u1; tUvPx[uo + 3] = v1;
                        tUvPx[uo + 4] = u2; tUvPx[uo + 5] = v2;
                        tTriPat[tTriCount] = pat; tTriTex[tTriCount] = texIdx; tTriBucket[tTriCount] = bkt;
                        tTriCount++;
                        /* MBAC quads use Z-strip order (a,b,c,d): second tri is (b,d,c) */
                        o = tTriCount * 3; uo = tTriCount * 6;
                        tTriV[o] = b; tTriV[o + 1] = d; tTriV[o + 2] = c;
                        tUvPx[uo] = u1; tUvPx[uo + 1] = v1;
                        tUvPx[uo + 2] = u3; tUvPx[uo + 3] = v3;
                        tUvPx[uo + 4] = u2; tUvPx[uo + 5] = v2;
                        tTriPat[tTriCount] = pat; tTriTex[tTriCount] = texIdx; tTriBucket[tTriCount] = bkt;
                        tTriCount++;
                    }
                }
            } else if (pfmt == 1) {
                for (int i = 0; i < numPolyT3; i++) {
                    int mat = r.u16();
                    byte bkt = encodeMatBucket(mat & 0x13);
                    tBucketMask |= (1 << bkt);
                    int a = r.u16(), b = r.u16(), c = r.u16();
                    int u0 = r.u8(), v0 = r.u8(), u1 = r.u8(), v1 = r.u8(), u2 = r.u8(), v2 = r.u8();
                    if (a < nv && b < nv && c < nv) {
                        int o = tTriCount * 3; int uo = tTriCount * 6;
                        tTriV[o] = a; tTriV[o + 1] = b; tTriV[o + 2] = c;
                        tUvPx[uo] = u0; tUvPx[uo + 1] = v0;
                        tUvPx[uo + 2] = u1; tUvPx[uo + 3] = v1;
                        tUvPx[uo + 4] = u2; tUvPx[uo + 5] = v2;
                        tTriBucket[tTriCount] = bkt;
                        tTriCount++;
                    }
                }
                for (int i = 0; i < numPolyT4; i++) {
                    int mat = r.u16();
                    byte bkt = encodeMatBucket(mat & 0x13);
                    tBucketMask |= (1 << bkt);
                    int a = r.u16(), b = r.u16(), c = r.u16(), d = r.u16();
                    int u0 = r.u8(), v0 = r.u8(), u1 = r.u8(), v1 = r.u8(), u2 = r.u8(), v2 = r.u8(), u3 = r.u8(), v3 = r.u8();
                    if (a < nv && b < nv && c < nv && d < nv) {
                        int o = tTriCount * 3; int uo = tTriCount * 6;
                        tTriV[o] = a; tTriV[o + 1] = b; tTriV[o + 2] = c;
                        tUvPx[uo] = u0; tUvPx[uo + 1] = v0;
                        tUvPx[uo + 2] = u1; tUvPx[uo + 3] = v1;
                        tUvPx[uo + 4] = u2; tUvPx[uo + 5] = v2;
                        tTriBucket[tTriCount] = bkt;
                        tTriCount++;
                        o = tTriCount * 3; uo = tTriCount * 6;
                        tTriV[o] = b; tTriV[o + 1] = d; tTriV[o + 2] = c;
                        tUvPx[uo] = u1; tUvPx[uo + 1] = v1;
                        tUvPx[uo + 2] = u3; tUvPx[uo + 3] = v3;
                        tUvPx[uo + 4] = u2; tUvPx[uo + 5] = v2;
                        tTriBucket[tTriCount] = bkt;
                        tTriCount++;
                    }
                }
            }
            tVertCount = tTriCount * 3;
            tPosQ16 = new int[tVertCount * 3];
            tNormsQ14 = (nx != null) ? new short[tVertCount * 3] : null;
            tIndicesU16 = new short[tVertCount];
        }
        r.clearCache();

        /* 5. Bones */
        wx = new int[nv]; wy = new int[nv]; wz = new int[nv];
        if (nx != null) { wnx = new short[nv]; wny = new short[nv]; wnz = new short[nv]; }

        if (nb > 0 && r.pos + nb * 28 <= data.length) {
            boneSegVerts = new int[nb];
            boneParent = new int[nb];
            bindBoneMats412 = new int[nb * 12];
            worldBoneMats412 = new int[nb * 12];
            for (int b = 0; b < nb; b++) {
                boneSegVerts[b] = r.u16();
                boneParent[b] = r.s16();
                int off = b * 12;
                for (int m = 0; m < 12; m++) bindBoneMats412[off + m] = r.s16();
            }
            applyBonePose(null);
        } else {
            this.numBones = 0;
            applyBonePose(null);
        }
    }

    private static final class BitReader {
        final byte[] data;
        int pos;
        int cache;
        int cached;

        BitReader(byte[] data) { this.data = data; }
        int u8() { return (pos < data.length) ? (data[pos++] & 0xFF) : 0; }
        int u16() { int lo = u8(); int hi = u8(); return lo | (hi << 8); }
        int s16() { return (short) u16(); }
        void clearCache() { cache = 0; cached = 0; }
        int ubits(int size) {
            if (size <= 0) return 0;
            while (size > cached) {
                cache |= (u8() << cached);
                cached += 8;
            }
            int mask = (size >= 32) ? -1 : ((1 << size) - 1);
            int res = cache & mask;
            cached -= size;
            cache >>>= size;
            return res;
        }
        int sbits(int size) {
            int lzb = 32 - size;
            return (ubits(size) << lzb) >> lzb;
        }
    }
}
