package javax.microedition.m3g;

public abstract class Transformable extends Object3D {
    private float tx, ty, tz;
    private float sx = 1.0f, sy = 1.0f, sz = 1.0f;
    private float rotDeg, rx, ry, rz = 1.0f;
    private final Transform localTransform = new Transform();
    private boolean hasLocalTransform;

    public void setTranslation(float tx, float ty, float tz) {
        this.tx = tx; this.ty = ty; this.tz = tz;
    }

    public void translate(float tx, float ty, float tz) {
        this.tx += tx; this.ty += ty; this.tz += tz;
    }

    public void getTranslation(float[] xyz) {
        if (xyz == null || xyz.length < 3) throw new IllegalArgumentException();
        xyz[0] = tx; xyz[1] = ty; xyz[2] = tz;
    }

    public void setScale(float sx, float sy, float sz) {
        this.sx = sx; this.sy = sy; this.sz = sz;
    }

    public void scale(float sx, float sy, float sz) {
        this.sx *= sx; this.sy *= sy; this.sz *= sz;
    }

    public void getScale(float[] xyz) {
        if (xyz == null || xyz.length < 3) throw new IllegalArgumentException();
        xyz[0] = sx; xyz[1] = sy; xyz[2] = sz;
    }

    public void setOrientation(float angle, float ax, float ay, float az) {
        this.rotDeg = angle; this.rx = ax; this.ry = ay; this.rz = az;
    }

    public void getOrientation(float[] angleAxis) {
        if (angleAxis == null || angleAxis.length < 4) throw new IllegalArgumentException();
        angleAxis[0] = rotDeg; angleAxis[1] = rx; angleAxis[2] = ry; angleAxis[3] = rz;
    }

    public void postRotate(float angle, float ax, float ay, float az) {
        this.rotDeg += angle; this.rx = ax; this.ry = ay; this.rz = az;
    }

    public void preRotate(float angle, float ax, float ay, float az) {
        this.rotDeg += angle; this.rx = ax; this.ry = ay; this.rz = az;
    }

    public void setTransform(Transform transform) {
        if (transform != null) {
            localTransform.set(transform);
            hasLocalTransform = true;
        } else {
            localTransform.setIdentity();
            hasLocalTransform = false;
        }
    }

    public void getTransform(Transform transform) {
        if (transform == null) throw new NullPointerException();
        transform.set(localTransform);
    }

    public void getCompositeTransform(Transform transform) {
        transform.setIdentity();
        if (tx != 0.0f || ty != 0.0f || tz != 0.0f) transform.postTranslate(tx, ty, tz);
        if (rotDeg != 0.0f) transform.postRotate(rotDeg, rx, ry, rz);
        if (sx != 1.0f || sy != 1.0f || sz != 1.0f) transform.postScale(sx, sy, sz);
        if (hasLocalTransform) transform.postMultiply(localTransform);
    }

    protected void copyTransformableTo(Transformable dst) {
        dst.tx = tx; dst.ty = ty; dst.tz = tz;
        dst.sx = sx; dst.sy = sy; dst.sz = sz;
        dst.rotDeg = rotDeg; dst.rx = rx; dst.ry = ry; dst.rz = rz;
        dst.localTransform.set(localTransform);
        dst.hasLocalTransform = hasLocalTransform;
    }

    public int animate(int time) {
        int count = getAnimationTrackCount();
        if (count == 0) return 0;
        float[] val = new float[4];
        for (int i = 0; i < count; i++) {
            AnimationTrack tr = getAnimationTrack(i);
            KeyframeSequence ks = tr.getKeyframeSequence();
            if (ks == null) continue;
            if (!ks.sample(time, tr.getController(), val)) continue;
            int prop = tr.getTargetProperty();
            if (prop == AnimationTrack.TRANSLATION && ks.getComponentCount() >= 3) {
                tx = val[0]; ty = val[1]; tz = val[2];
            } else if (prop == AnimationTrack.SCALE) {
                if (ks.getComponentCount() >= 3) {
                    sx = val[0]; sy = val[1]; sz = val[2];
                } else {
                    sx = sy = sz = val[0];
                }
            } else if (prop == AnimationTrack.ORIENTATION && ks.getComponentCount() >= 4) {
                /* M3G orientation keyframes are unit quaternions (x, y, z, w) */
                float qx = val[0], qy = val[1], qz = val[2], qw = val[3];
                double norm = Math.sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
                if (norm > 1e-6) {
                    qx /= (float) norm; qy /= (float) norm; qz /= (float) norm; qw /= (float) norm;
                }
                if (qw > 1.0f) qw = 1.0f;
                if (qw < -1.0f) qw = -1.0f;
                double sinHalf = Math.sqrt(1.0 - qw * qw);
                if (sinHalf > 1e-5) {
                    rotDeg = (float) Math.toDegrees(2.0 * Math.acos(qw));
                    rx = (float) (qx / sinHalf);
                    ry = (float) (qy / sinHalf);
                    rz = (float) (qz / sinHalf);
                } else {
                    rotDeg = 0.0f;
                }
            }
        }
        return 0;
    }
}
