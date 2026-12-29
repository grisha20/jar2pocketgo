package javax.microedition.m3g;

public class Camera extends Node {
    public static final int GENERIC     = 48;
    public static final int PARALLEL    = 49;
    public static final int PERSPECTIVE = 50;

    private final Transform proj = new Transform();
    private final float[] tmpMat = new float[16];
    private int projType = PERSPECTIVE;
    private float pFovy = 60.0f;
    private float pAspect = 3.0f / 4.0f;
    private float pNear = 1.0f;
    private float pFar = 100.0f;

    public Camera() {
        setPerspective(60.0f, 3.0f / 4.0f, 1.0f, 100.0f);
    }

    public void setPerspective(float fovy, float aspectRatio, float near, float far) {
        if (fovy <= 0.0f || fovy >= 180.0f || aspectRatio <= 0.0f || near <= 0.0f || far <= 0.0f) {
            throw new IllegalArgumentException();
        }
        this.projType = PERSPECTIVE;
        this.pFovy = fovy;
        this.pAspect = aspectRatio;
        this.pNear = near;
        this.pFar = far;
        double f = 1.0 / Math.tan(Math.toRadians(fovy) * 0.5);
        for (int i = 0; i < 16; i++) tmpMat[i] = 0.0f;
        tmpMat[0]  = (float)(f / aspectRatio);
        tmpMat[5]  = (float)f;
        tmpMat[10] = (far + near) / (near - far);
        tmpMat[11] = (2.0f * far * near) / (near - far);
        tmpMat[14] = -1.0f;
        proj.set(tmpMat);
    }

    public void setParallel(float fovy, float aspectRatio, float near, float far) {
        if (fovy <= 0.0f || aspectRatio <= 0.0f) {
            throw new IllegalArgumentException();
        }
        this.projType = PARALLEL;
        this.pFovy = fovy;
        this.pAspect = aspectRatio;
        this.pNear = near;
        this.pFar = far;
        float h = fovy * 0.5f;
        float w = h * aspectRatio;
        for (int i = 0; i < 16; i++) tmpMat[i] = 0.0f;
        tmpMat[0]  = 1.0f / w;
        tmpMat[5]  = 1.0f / h;
        tmpMat[10] = -2.0f / (far - near);
        tmpMat[11] = -(far + near) / (far - near);
        tmpMat[15] = 1.0f;
        proj.set(tmpMat);
    }

    public void setGeneric(Transform transform) {
        if (transform == null) throw new NullPointerException();
        this.projType = GENERIC;
        proj.set(transform);
    }

    public int getProjection(Transform transform) {
        if (transform != null) transform.set(proj);
        return projType;
    }

    public int getProjection(float[] params) {
        if (params != null && projType != GENERIC) {
            if (params.length < 4) throw new IllegalArgumentException();
            params[0] = pFovy;
            params[1] = pAspect;
            params[2] = pNear;
            params[3] = pFar;
        }
        return projType;
    }

    int[] internalProjQ16() {
        return proj.toQ16();
    }
}
