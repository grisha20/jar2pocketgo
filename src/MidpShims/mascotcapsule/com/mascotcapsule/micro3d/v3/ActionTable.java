package com.mascotcapsule.micro3d.v3;

import jar2pocketgo.PakResources;

public class ActionTable {
    private static final float TO_FLOAT = 1.0f / 4096.0f;
    private static final float TO_RADIANS = (float) (2.0 * Math.PI / 4096.0);

    private ActionData[] actions = new ActionData[0];
    private int numBones;
    private final float[] tmp3 = new float[3];

    public ActionTable(byte[] b) {
        if (b != null) parseMtra(b);
    }

    public ActionTable(String name) {
        if (name != null) {
            byte[] data = PakResources.readAllBytes(name);
            if (data == null && !name.startsWith("/")) data = PakResources.readAllBytes("/" + name);
            if (data != null) parseMtra(data);
        }
    }

    public int getNumActions() {
        return actions.length;
    }

    public int getNumFrames(int idx) {
        if (idx < 0 || idx >= actions.length) return 0;
        return actions[idx].keyframes << 16;
    }

    public int getNumFrame(int idx) {
        return getNumFrames(idx);
    }

    public int internalNumBones() {
        return numBones;
    }

    public void dispose() {}

    int getDynamicPattern(int actionIdx, int frameQ16) {
        if (actionIdx < 0 || actionIdx >= actions.length) return -1;
        ActionData act = actions[actionIdx];
        if (act.dynFrames == null || act.dynFrames.length == 0) return -1;
        int f = frameQ16 >> 16;
        int pat = -1;
        for (int i = 0; i < act.dynFrames.length; i++) {
            if (act.dynFrames[i] <= f) pat = act.dynPatterns[i];
            else break;
        }
        return pat;
    }

    boolean evaluateFrame(int actionIdx, int frameQ16, int[] outMats412) {
        if (actionIdx < 0 || actionIdx >= actions.length || outMats412 == null) return false;
        ActionData act = actions[actionIdx];
        int nb = Math.min(numBones, outMats412.length / 12);
        float kgf = frameQ16 * (1.0f / 65536.0f);
        for (int b = 0; b < nb; b++) {
            BoneAction ba = act.bones[b];
            int off = b * 12;
            if (ba == null || ba.type == 1) {
                setIdentity412(outMats412, off);
            } else if (ba.type == 0) {
                System.arraycopy(ba.staticMat, 0, outMats412, off, 12);
            } else {
                evalBoneAction(ba, kgf, outMats412, off);
            }
        }
        return true;
    }

    private static void setIdentity412(int[] m, int off) {
        m[off]      = 4096; m[off + 1]  = 0;    m[off + 2]  = 0;    m[off + 3]  = 0;
        m[off + 4]  = 0;    m[off + 5]  = 4096; m[off + 6]  = 0;    m[off + 7]  = 0;
        m[off + 8]  = 0;    m[off + 9]  = 0;    m[off + 10] = 4096; m[off + 11] = 0;
    }

    private void evalBoneAction(BoneAction ba, float kgf, int[] out, int off) {
        float tx = 0.0f, ty = 0.0f, tz = 0.0f;
        if (ba.trans != null) {
            ba.trans.sample(kgf, tmp3);
            tx = tmp3[0]; ty = tmp3[1]; tz = tmp3[2];
        }

        float m00 = 1.0f, m01 = 0.0f, m02 = 0.0f;
        float m10 = 0.0f, m11 = 1.0f, m12 = 0.0f;
        float m20 = 0.0f, m21 = 0.0f, m22 = 1.0f;

        if (ba.rot != null) {
            ba.rot.sample(kgf, tmp3);
            float x = tmp3[0], y = tmp3[1], z = tmp3[2];
            double len = Math.sqrt(x * x + y * y + z * z);
            if (len > 1e-6) {
                float inv = (float) (1.0 / len);
                x *= inv; y *= inv; z *= inv;
                float xx = x * x, yy = y * y;
                if (xx > 0.0f || yy > 0.0f) {
                    float a = (1.0f - z) / (xx + yy);
                    float b = -a * x * y;
                    m00 = z + yy * a; m01 = b;          m02 = x;
                    m10 = b;          m11 = z + xx * a; m12 = y;
                    m20 = -x;         m21 = -y;         m22 = z;
                } else {
                    m00 = 1.0f; m01 = 0.0f; m02 = 0.0f;
                    m10 = 0.0f; m11 = z;    m12 = 0.0f;
                    m20 = 0.0f; m21 = 0.0f; m22 = z;
                }
            }
        }

        if (ba.roll != null) {
            float angle = ba.roll.sample(kgf);
            if (angle != 0.0f) {
                float s = (float) Math.sin(angle);
                float c = (float) Math.cos(angle);
                float n00 = m00 * c + m01 * s, n01 = m01 * c - m00 * s;
                float n10 = m10 * c + m11 * s, n11 = m11 * c - m10 * s;
                float n20 = m20 * c + m21 * s, n21 = m21 * c - m20 * s;
                m00 = n00; m01 = n01;
                m10 = n10; m11 = n11;
                m20 = n20; m21 = n21;
            }
        }

        if (ba.scale != null) {
            ba.scale.sample(kgf, tmp3);
            float sx = tmp3[0], sy = tmp3[1], sz = tmp3[2];
            m00 *= sx; m01 *= sy; m02 *= sz;
            m10 *= sx; m11 *= sy; m12 *= sz;
            m20 *= sx; m21 *= sy; m22 *= sz;
        }

        out[off]      = (int) (m00 * 4096.0f);
        out[off + 1]  = (int) (m01 * 4096.0f);
        out[off + 2]  = (int) (m02 * 4096.0f);
        out[off + 3]  = (int) tx;
        out[off + 4]  = (int) (m10 * 4096.0f);
        out[off + 5]  = (int) (m11 * 4096.0f);
        out[off + 6]  = (int) (m12 * 4096.0f);
        out[off + 7]  = (int) ty;
        out[off + 8]  = (int) (m20 * 4096.0f);
        out[off + 9]  = (int) (m21 * 4096.0f);
        out[off + 10] = (int) (m22 * 4096.0f);
        out[off + 11] = (int) tz;
    }

    private void parseMtra(byte[] d) {
        if (d.length < 28 || d[0] != 'M' || d[1] != 'T') return;
        int ver = d[2] & 0xFF;
        if (d[3] != 0 || ver < 2 || ver > 5) return;
        MtraReader r = new MtraReader(d);
        r.pos = 4;
        int nAct = r.u16();
        int nBones = r.u16();
        if (nAct <= 0 || nAct > 1024 || nBones <= 0 || nBones > 1024) return;
        this.numBones = nBones;
        for (int i = 0; i < 8; i++) r.u16(); /* transTypeCounts */
        r.s32(); /* dataSize */

        ActionData[] list = new ActionData[nAct];
        for (int a = 0; a < nAct; a++) {
            int kfs = r.u16();
            ActionData ad = new ActionData(kfs, nBones);
            for (int b = 0; b < nBones; b++) {
                ad.bones[b] = readBoneAction(r);
            }
            if (ver >= 5) {
                int dc = r.u16();
                if (dc > 0) {
                    ad.dynFrames = new int[dc];
                    ad.dynPatterns = new int[dc];
                    for (int j = 0; j < dc; j++) {
                        ad.dynFrames[j] = r.u16();
                        ad.dynPatterns[j] = r.s32();
                    }
                }
            }
            list[a] = ad;
        }
        this.actions = list;
    }

    private static BoneAction readBoneAction(MtraReader r) {
        int type = r.u8();
        BoneAction ba = new BoneAction(type);
        switch (type) {
            case 0:
                ba.staticMat = new int[12];
                for (int i = 0; i < 12; i++) ba.staticMat[i] = r.s16();
                break;
            case 1:
                break;
            case 2:
                ba.trans = readVec3Track(r, 1.0f);
                ba.scale = readVec3Track(r, TO_FLOAT);
                ba.rot = readVec3Track(r, 1.0f);
                ba.roll = readRollTrack(r);
                break;
            case 3: {
                Vec3Track t = new Vec3Track(1);
                t.set(0, 0, r.s16(), r.s16(), r.s16());
                ba.trans = t;
                ba.rot = readVec3Track(r, 1.0f);
                RollTrack rl = new RollTrack(1);
                rl.set(0, 0, r.s16() * TO_RADIANS);
                ba.roll = rl;
                break;
            }
            case 4:
                ba.rot = readVec3Track(r, 1.0f);
                ba.roll = readRollTrack(r);
                break;
            case 5:
                ba.rot = readVec3Track(r, 1.0f);
                break;
            case 6:
                ba.trans = readVec3Track(r, 1.0f);
                ba.rot = readVec3Track(r, 1.0f);
                ba.roll = readRollTrack(r);
                break;
            default:
                break;
        }
        return ba;
    }

    private static Vec3Track readVec3Track(MtraReader r, float scale) {
        int count = r.u16();
        Vec3Track tr = new Vec3Track(count);
        for (int i = 0; i < count; i++) {
            int kf = r.u16();
            float x = r.s16() * scale;
            float y = r.s16() * scale;
            float z = r.s16() * scale;
            tr.set(i, kf, x, y, z);
        }
        return tr;
    }

    private static RollTrack readRollTrack(MtraReader r) {
        int count = r.u16();
        RollTrack tr = new RollTrack(count);
        for (int i = 0; i < count; i++) {
            int kf = r.u16();
            float v = r.s16() * TO_RADIANS;
            tr.set(i, kf, v);
        }
        return tr;
    }

    private static final class MtraReader {
        final byte[] d;
        int pos;
        MtraReader(byte[] d) { this.d = d; }
        int u8() { return (pos < d.length) ? (d[pos++] & 0xFF) : 0; }
        int u16() { int lo = u8(); int hi = u8(); return lo | (hi << 8); }
        int s16() { return (short) u16(); }
        int s32() { int b0 = u8(), b1 = u8(), b2 = u8(), b3 = u8(); return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24); }
    }

    private static final class ActionData {
        final int keyframes;
        final BoneAction[] bones;
        int[] dynFrames;
        int[] dynPatterns;
        ActionData(int keyframes, int numBones) {
            this.keyframes = keyframes;
            this.bones = new BoneAction[numBones];
        }
    }

    private static final class BoneAction {
        final int type;
        int[] staticMat;
        Vec3Track trans;
        Vec3Track scale;
        Vec3Track rot;
        RollTrack roll;
        BoneAction(int type) { this.type = type; }
    }

    private static final class Vec3Track {
        final int[] keys;
        final float[] vals;
        Vec3Track(int n) {
            keys = new int[n];
            vals = new float[n * 3];
        }
        void set(int i, int kf, float x, float y, float z) {
            keys[i] = kf;
            vals[i * 3] = x; vals[i * 3 + 1] = y; vals[i * 3 + 2] = z;
        }
        void sample(float kgf, float[] out) {
            int n = keys.length;
            if (n <= 0) { out[0] = out[1] = out[2] = 0.0f; return; }
            int last = n - 1;
            if (kgf >= keys[last] || n == 1) {
                out[0] = vals[last * 3]; out[1] = vals[last * 3 + 1]; out[2] = vals[last * 3 + 2];
                return;
            }
            if (kgf <= keys[0]) {
                out[0] = vals[0]; out[1] = vals[1]; out[2] = vals[2];
                return;
            }
            for (int i = last - 1; i >= 0; i--) {
                int k0 = keys[i];
                if (k0 > kgf) continue;
                int b0 = i * 3;
                if (k0 == kgf) {
                    out[0] = vals[b0]; out[1] = vals[b0 + 1]; out[2] = vals[b0 + 2];
                    return;
                }
                int k1 = keys[i + 1];
                int b1 = (i + 1) * 3;
                float t = (kgf - k0) / (float) (k1 - k0);
                out[0] = vals[b0]     + (vals[b1]     - vals[b0])     * t;
                out[1] = vals[b0 + 1] + (vals[b1 + 1] - vals[b0 + 1]) * t;
                out[2] = vals[b0 + 2] + (vals[b1 + 2] - vals[b0 + 2]) * t;
                return;
            }
        }
    }

    private static final class RollTrack {
        final int[] keys;
        final float[] vals;
        RollTrack(int n) {
            keys = new int[n];
            vals = new float[n];
        }
        void set(int i, int kf, float v) { keys[i] = kf; vals[i] = v; }
        float sample(float kgf) {
            int n = keys.length;
            if (n <= 0) return 0.0f;
            int last = n - 1;
            if (kgf >= keys[last] || n == 1) return vals[last];
            if (kgf <= keys[0]) return vals[0];
            for (int i = last - 1; i >= 0; i--) {
                int k0 = keys[i];
                if (k0 > kgf) continue;
                if (k0 == kgf) return vals[i];
                int k1 = keys[i + 1];
                return vals[i] + (vals[i + 1] - vals[i]) * ((kgf - k0) / (float) (k1 - k0));
            }
            return 0.0f;
        }
    }
}
