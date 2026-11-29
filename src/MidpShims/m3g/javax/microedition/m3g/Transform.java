package javax.microedition.m3g;

public class Transform {
    /* Column-major 4x4 float matrix (M3G convention) */
    private final float[] m = new float[16];
    private final int[] q16 = new int[16];
    private boolean q16Dirty = true;

    private static final float[] TMP_MUL = new float[16];

    public Transform() { setIdentity(); }
    public Transform(Transform transform) { set(transform); }

    public void setIdentity() {
        for (int i = 0; i < 16; i++) m[i] = 0.0f;
        m[0] = m[5] = m[10] = m[15] = 1.0f;
        q16Dirty = true;
    }

    public void set(Transform transform) {
        System.arraycopy(transform.m, 0, this.m, 0, 16);
        if (!transform.q16Dirty) {
            System.arraycopy(transform.q16, 0, this.q16, 0, 16);
            this.q16Dirty = false;
        } else {
            this.q16Dirty = true;
        }
    }

    public void set(float[] matrix) {
        if (matrix == null || matrix.length < 16) throw new IllegalArgumentException();
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                m[c * 4 + r] = matrix[r * 4 + c];
            }
        }
        q16Dirty = true;
    }

    public void get(float[] matrix) {
        if (matrix == null || matrix.length < 16) throw new IllegalArgumentException();
        for (int r = 0; r < 4; r++) {
            for (int c = 0; c < 4; c++) {
                matrix[r * 4 + c] = m[c * 4 + r];
            }
        }
    }

    public void postTranslate(float tx, float ty, float tz) {
        if (tx == 0.0f && ty == 0.0f && tz == 0.0f) return;
        m[12] += m[0] * tx + m[4] * ty + m[8]  * tz;
        m[13] += m[1] * tx + m[5] * ty + m[9]  * tz;
        m[14] += m[2] * tx + m[6] * ty + m[10] * tz;
        m[15] += m[3] * tx + m[7] * ty + m[11] * tz;
        q16Dirty = true;
    }

    public void postScale(float sx, float sy, float sz) {
        if (sx == 1.0f && sy == 1.0f && sz == 1.0f) return;
        m[0] *= sx; m[1] *= sx; m[2]  *= sx; m[3]  *= sx;
        m[4] *= sy; m[5] *= sy; m[6]  *= sy; m[7]  *= sy;
        m[8] *= sz; m[9] *= sz; m[10] *= sz; m[11] *= sz;
        q16Dirty = true;
    }

    public void postRotate(float angleDeg, float ax, float ay, float az) {
        if (angleDeg == 0.0f) return;
        double len = Math.sqrt(ax * ax + ay * ay + az * az);
        if (len < 1e-6) return;
        double x = ax / len, y = ay / len, z = az / len;
        double rad = Math.toRadians(angleDeg);
        double c = Math.cos(rad), s = Math.sin(rad), ic = 1.0 - c;
        float r00 = (float)(x * x * ic + c),     r01 = (float)(x * y * ic - z * s), r02 = (float)(x * z * ic + y * s);
        float r10 = (float)(y * x * ic + z * s), r11 = (float)(y * y * ic + c),     r12 = (float)(y * z * ic - x * s);
        float r20 = (float)(z * x * ic - y * s), r21 = (float)(z * y * ic + x * s), r22 = (float)(z * z * ic + c);

        for (int row = 0; row < 4; row++) {
            float a0 = m[row];
            float a1 = m[4 + row];
            float a2 = m[8 + row];
            TMP_MUL[row]     = a0 * r00 + a1 * r10 + a2 * r20;
            TMP_MUL[4 + row] = a0 * r01 + a1 * r11 + a2 * r21;
            TMP_MUL[8 + row] = a0 * r02 + a1 * r12 + a2 * r22;
        }
        System.arraycopy(TMP_MUL, 0, m, 0, 12);
        q16Dirty = true;
    }

    public void postMultiply(Transform transform) {
        float[] tm = transform.m;
        for (int col = 0; col < 4; col++) {
            int c4 = col << 2;
            float b0 = tm[c4];
            float b1 = tm[c4 + 1];
            float b2 = tm[c4 + 2];
            float b3 = tm[c4 + 3];
            TMP_MUL[c4]     = m[0] * b0 + m[4] * b1 + m[8]  * b2 + m[12] * b3;
            TMP_MUL[c4 + 1] = m[1] * b0 + m[5] * b1 + m[9]  * b2 + m[13] * b3;
            TMP_MUL[c4 + 2] = m[2] * b0 + m[6] * b1 + m[10] * b2 + m[14] * b3;
            TMP_MUL[c4 + 3] = m[3] * b0 + m[7] * b1 + m[11] * b2 + m[15] * b3;
        }
        System.arraycopy(TMP_MUL, 0, m, 0, 16);
        q16Dirty = true;
    }

    public void invert() {
        /* Orthogonal/affine inverse fallback */
        float tx = m[12], ty = m[13], tz = m[14];
        float m00 = m[0], m01 = m[1], m02 = m[2];
        float m10 = m[4], m11 = m[5], m12 = m[6];
        float m20 = m[8], m21 = m[9], m22 = m[10];
        m[0] = m00; m[4] = m01; m[8]  = m02;
        m[1] = m10; m[5] = m11; m[9]  = m12;
        m[2] = m20; m[6] = m21; m[10] = m22;
        m[12] = -(m[0] * tx + m[4] * ty + m[8] * tz);
        m[13] = -(m[1] * tx + m[5] * ty + m[9] * tz);
        m[14] = -(m[2] * tx + m[6] * ty + m[10] * tz);
        q16Dirty = true;
    }

    public int[] toQ16() {
        if (q16Dirty) {
            for (int i = 0; i < 16; i++) {
                q16[i] = (int)(m[i] * 65536.0f);
            }
            q16Dirty = false;
        }
        return q16;
    }

    public void markQ16Dirty() { q16Dirty = true; }

    public boolean isIdentity() {
        return m[0] == 1.0f && m[5] == 1.0f && m[10] == 1.0f && m[15] == 1.0f
            && m[12] == 0.0f && m[13] == 0.0f && m[14] == 0.0f
            && m[1] == 0.0f && m[2] == 0.0f && m[3] == 0.0f
            && m[4] == 0.0f && m[6] == 0.0f && m[7] == 0.0f
            && m[8] == 0.0f && m[9] == 0.0f && m[11] == 0.0f;
    }

    public float[] internalRaw() { return m; }
}
