package javax.microedition.m3g;

import java.util.Vector;

public class SkinnedMesh extends Mesh {
    private final Group skeleton;
    private final Vector<BoneSlot> boneSlots = new Vector<BoneSlot>();
    private final Vector<BoneBinding> bindings = new Vector<BoneBinding>();

    private final Node[] bonePathScratch = new Node[32];
    private final Transform scratchCur = new Transform();

    private boolean skinCompiled = false;
    private boolean hasSkin = false;
    private int compiledVCount = -1;
    private BoneSlot[] boneArray;
    private int[] vtxStart;
    private byte[] vtxLen;
    private short[] entryBone;
    private int[] entryWeightQ16;
    private int[] skinnedPosQ16;
    private short[] skinnedNormQ14;

    private static final class BoneSlot {
        final Node bone;
        final Transform restInv = new Transform();
        final int[] skinMatQ16 = new int[12];

        BoneSlot(Node bone) {
            this.bone = bone;
        }
    }

    private static final class BoneBinding {
        final int boneIdx;
        final Node bone;
        final int weight;
        final int firstVertex;
        final int numVertices;

        BoneBinding(int boneIdx, Node bone, int weight, int firstVertex, int numVertices) {
            this.boneIdx = boneIdx;
            this.bone = bone;
            this.weight = weight;
            this.firstVertex = firstVertex;
            this.numVertices = numVertices;
        }
    }

    public SkinnedMesh(VertexBuffer vertices, IndexBuffer submesh, Appearance appearance, Group skeleton) {
        super(vertices, submesh, appearance);
        if (skeleton == null) throw new NullPointerException();
        this.skeleton = skeleton;
        this.skeleton.setParent(this);
    }

    public SkinnedMesh(VertexBuffer vertices, IndexBuffer[] submeshes, Appearance[] appearances, Group skeleton) {
        super(vertices, submeshes, appearances);
        if (skeleton == null) throw new NullPointerException();
        this.skeleton = skeleton;
        this.skeleton.setParent(this);
    }

    public Group getSkeleton() {
        return skeleton;
    }

    private void computeBoneToMeshTransform(Node bone, Transform out) {
        int depth = 0;
        Node cur = bone;
        while (cur != null && cur != this && depth < bonePathScratch.length) {
            bonePathScratch[depth++] = cur;
            if (cur == skeleton) break;
            cur = cur.getParent();
        }
        out.setIdentity();
        for (int i = depth - 1; i >= 0; i--) {
            out.postMultiply(bonePathScratch[i].internalCompositeTransform());
        }
    }

    public void addTransform(Node bone, int weight, int firstVertex, int numVertices) {
        if (bone == null) throw new NullPointerException();
        if (weight <= 0 || numVertices <= 0 || firstVertex < 0) throw new IllegalArgumentException();
        int boneIdx = -1;
        for (int i = 0; i < boneSlots.size(); i++) {
            if (boneSlots.elementAt(i).bone == bone) {
                boneIdx = i;
                break;
            }
        }
        if (boneIdx < 0) {
            BoneSlot slot = new BoneSlot(bone);
            computeBoneToMeshTransform(bone, slot.restInv);
            slot.restInv.invert();
            boneIdx = boneSlots.size();
            boneSlots.addElement(slot);
        }
        bindings.addElement(new BoneBinding(boneIdx, bone, weight, firstVertex, numVertices));
        skinCompiled = false;
    }

    public void getBoneTransform(Node bone, Transform transform) {
        if (bone == null || transform == null) throw new NullPointerException();
        computeBoneToMeshTransform(bone, transform);
    }

    public int getBoneVertices(Node bone, int[] indices, float[] weights) {
        if (bone == null) throw new NullPointerException();
        int total = 0;
        for (int i = 0; i < bindings.size(); i++) {
            BoneBinding b = bindings.elementAt(i);
            if (b.bone == bone) {
                for (int v = 0; v < b.numVertices; v++) {
                    if (indices != null && total < indices.length) indices[total] = b.firstVertex + v;
                    if (weights != null && total < weights.length) weights[total] = (float) b.weight;
                    total++;
                }
            }
        }
        return total;
    }

    public int animate(int time) {
        super.animate(time);
        if (skeleton != null) skeleton.animate(time);
        return 0;
    }

    private void compileSkin(int vCount, int[] restPosQ16) {
        skinCompiled = true;
        compiledVCount = vCount;
        int nb = bindings.size();
        if (nb == 0 || vCount <= 0 || restPosQ16 == null) {
            hasSkin = false;
            skinnedPosQ16 = restPosQ16;
            return;
        }

        int[] counts = new int[vCount];
        long[] sumW = new long[vCount];
        int totalEntries = 0;
        for (int i = 0; i < nb; i++) {
            BoneBinding b = bindings.elementAt(i);
            int start = b.firstVertex;
            int end = start + b.numVertices;
            if (end > vCount) end = vCount;
            for (int v = start; v < end; v++) {
                counts[v]++;
                sumW[v] += b.weight;
                totalEntries++;
            }
        }
        if (totalEntries == 0) {
            hasSkin = false;
            skinnedPosQ16 = restPosQ16;
            return;
        }

        hasSkin = true;
        int slotCount = boneSlots.size();
        boneArray = new BoneSlot[slotCount];
        for (int i = 0; i < slotCount; i++) boneArray[i] = boneSlots.elementAt(i);

        vtxStart = new int[vCount];
        vtxLen = new byte[vCount];
        int[] vtxFill = new int[vCount];
        int off = 0;
        for (int v = 0; v < vCount; v++) {
            vtxStart[v] = off;
            vtxFill[v] = off;
            int c = counts[v];
            vtxLen[v] = (byte) (c > 127 ? 127 : c);
            off += c;
        }

        entryBone = new short[totalEntries];
        entryWeightQ16 = new int[totalEntries];
        int[] rawWeights = new int[totalEntries];
        for (int i = 0; i < nb; i++) {
            BoneBinding b = bindings.elementAt(i);
            int start = b.firstVertex;
            int end = start + b.numVertices;
            if (end > vCount) end = vCount;
            for (int v = start; v < end; v++) {
                int pos = vtxFill[v]++;
                entryBone[pos] = (short) b.boneIdx;
                rawWeights[pos] = b.weight;
            }
        }

        for (int v = 0; v < vCount; v++) {
            int c = counts[v];
            if (c <= 0) continue;
            int st = vtxStart[v];
            if (c == 1) {
                entryWeightQ16[st] = 65536;
            } else {
                long total = sumW[v];
                int acc = 0;
                for (int k = 0; k < c - 1; k++) {
                    int wq = (total > 0) ? (int) (((long) rawWeights[st + k] << 16) / total) : (65536 / c);
                    entryWeightQ16[st + k] = wq;
                    acc += wq;
                }
                entryWeightQ16[st + c - 1] = 65536 - acc;
            }
        }

        skinnedPosQ16 = new int[vCount * 3];
        System.arraycopy(restPosQ16, 0, skinnedPosQ16, 0, Math.min(restPosQ16.length, skinnedPosQ16.length));
    }

    public void updateSkin(boolean needNormals) {
        VertexBuffer vb = getVertexBuffer();
        if (vb == null) {
            skinnedPosQ16 = null;
            skinnedNormQ14 = null;
            return;
        }
        int[] restPosQ16 = vb.flattenPositionsQ16();
        int vCount = vb.getVertexCount();
        if (!skinCompiled || compiledVCount != vCount) {
            compileSkin(vCount, restPosQ16);
        }
        if (!hasSkin || restPosQ16 == null) {
            skinnedPosQ16 = restPosQ16;
            skinnedNormQ14 = needNormals ? vb.flattenNormalsQ14() : null;
            return;
        }

        for (int i = 0; i < boneArray.length; i++) {
            BoneSlot bs = boneArray[i];
            computeBoneToMeshTransform(bs.bone, scratchCur);
            scratchCur.postMultiply(bs.restInv);
            float[] sm = scratchCur.internalRaw();
            int[] q = bs.skinMatQ16;
            q[0]  = (int) (sm[0]  * 65536.0f);
            q[1]  = (int) (sm[4]  * 65536.0f);
            q[2]  = (int) (sm[8]  * 65536.0f);
            q[3]  = (int) (sm[12] * 65536.0f);
            q[4]  = (int) (sm[1]  * 65536.0f);
            q[5]  = (int) (sm[5]  * 65536.0f);
            q[6]  = (int) (sm[9]  * 65536.0f);
            q[7]  = (int) (sm[13] * 65536.0f);
            q[8]  = (int) (sm[2]  * 65536.0f);
            q[9]  = (int) (sm[6]  * 65536.0f);
            q[10] = (int) (sm[10] * 65536.0f);
            q[11] = (int) (sm[14] * 65536.0f);
        }

        for (int v = 0; v < vCount; v++) {
            int cnt = vtxLen[v] & 0xFF;
            if (cnt == 0) continue;
            int pIdx = v * 3;
            int px = restPosQ16[pIdx];
            int py = restPosQ16[pIdx + 1];
            int pz = restPosQ16[pIdx + 2];
            int off = vtxStart[v];
            if (cnt == 1) {
                int[] q = boneArray[entryBone[off]].skinMatQ16;
                skinnedPosQ16[pIdx]     = (int) (((long) q[0] * px + (long) q[1] * py + (long) q[2]  * pz) >> 16) + q[3];
                skinnedPosQ16[pIdx + 1] = (int) (((long) q[4] * px + (long) q[5] * py + (long) q[6]  * pz) >> 16) + q[7];
                skinnedPosQ16[pIdx + 2] = (int) (((long) q[8] * px + (long) q[9] * py + (long) q[10] * pz) >> 16) + q[11];
            } else {
                long ax = 0, ay = 0, az = 0;
                for (int k = 0; k < cnt; k++) {
                    int idx = off + k;
                    int[] q = boneArray[entryBone[idx]].skinMatQ16;
                    long tx = (((long) q[0] * px + (long) q[1] * py + (long) q[2]  * pz) >> 16) + q[3];
                    long ty = (((long) q[4] * px + (long) q[5] * py + (long) q[6]  * pz) >> 16) + q[7];
                    long tz = (((long) q[8] * px + (long) q[9] * py + (long) q[10] * pz) >> 16) + q[11];
                    int wq = entryWeightQ16[idx];
                    ax += tx * wq;
                    ay += ty * wq;
                    az += tz * wq;
                }
                skinnedPosQ16[pIdx]     = (int) (ax >> 16);
                skinnedPosQ16[pIdx + 1] = (int) (ay >> 16);
                skinnedPosQ16[pIdx + 2] = (int) (az >> 16);
            }
        }

        if (needNormals) {
            short[] restNorm = vb.flattenNormalsQ14();
            if (restNorm != null) {
                if (skinnedNormQ14 == null || skinnedNormQ14.length < restNorm.length) {
                    skinnedNormQ14 = new short[restNorm.length];
                    System.arraycopy(restNorm, 0, skinnedNormQ14, 0, restNorm.length);
                }
                for (int v = 0; v < vCount; v++) {
                    int cnt = vtxLen[v] & 0xFF;
                    if (cnt == 0) continue;
                    int pIdx = v * 3;
                    int nx = restNorm[pIdx];
                    int ny = restNorm[pIdx + 1];
                    int nz = restNorm[pIdx + 2];
                    int off = vtxStart[v];
                    int outX, outY, outZ;
                    if (cnt == 1) {
                        int[] q = boneArray[entryBone[off]].skinMatQ16;
                        outX = (int) (((long) q[0] * nx + (long) q[1] * ny + (long) q[2]  * nz) >> 16);
                        outY = (int) (((long) q[4] * nx + (long) q[5] * ny + (long) q[6]  * nz) >> 16);
                        outZ = (int) (((long) q[8] * nx + (long) q[9] * ny + (long) q[10] * nz) >> 16);
                    } else {
                        long ax = 0, ay = 0, az = 0;
                        for (int k = 0; k < cnt; k++) {
                            int idx = off + k;
                            int[] q = boneArray[entryBone[idx]].skinMatQ16;
                            long tx = ((long) q[0] * nx + (long) q[1] * ny + (long) q[2]  * nz) >> 16;
                            long ty = ((long) q[4] * nx + (long) q[5] * ny + (long) q[6]  * nz) >> 16;
                            long tz = ((long) q[8] * nx + (long) q[9] * ny + (long) q[10] * nz) >> 16;
                            int wq = entryWeightQ16[idx];
                            ax += tx * wq;
                            ay += ty * wq;
                            az += tz * wq;
                        }
                        outX = (int) (ax >> 16);
                        outY = (int) (ay >> 16);
                        outZ = (int) (az >> 16);
                    }
                    if (outX > 16384) outX = 16384; else if (outX < -16384) outX = -16384;
                    if (outY > 16384) outY = 16384; else if (outY < -16384) outY = -16384;
                    if (outZ > 16384) outZ = 16384; else if (outZ < -16384) outZ = -16384;
                    skinnedNormQ14[pIdx]     = (short) outX;
                    skinnedNormQ14[pIdx + 1] = (short) outY;
                    skinnedNormQ14[pIdx + 2] = (short) outZ;
                }
            } else {
                skinnedNormQ14 = null;
            }
        }
    }

    public int[] skinnedPositionsQ16() {
        return skinnedPosQ16;
    }

    public short[] skinnedNormalsQ14() {
        return skinnedNormQ14;
    }
}
