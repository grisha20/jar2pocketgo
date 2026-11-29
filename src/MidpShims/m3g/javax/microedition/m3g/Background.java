package javax.microedition.m3g;

public class Background extends Object3D {
    public static final int BORDER = 32;
    public static final int REPEAT = 33;

    private int color = 0xFF000000;
    private boolean colorClearEnable = true;
    private boolean depthClearEnable = true;

    public void setColor(int ARGB) { this.color = ARGB; }
    public int getColor() { return color; }
    public void setColorClearEnable(boolean enable) { this.colorClearEnable = enable; }
    public boolean isColorClearEnabled() { return colorClearEnable; }
    public void setDepthClearEnable(boolean enable) { this.depthClearEnable = enable; }
    public boolean isDepthClearEnabled() { return depthClearEnable; }
}
