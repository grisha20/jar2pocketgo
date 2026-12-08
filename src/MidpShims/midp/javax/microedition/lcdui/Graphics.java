package javax.microedition.lcdui;

import jar2pocketgo.NativeBridge;
import org.teavm.interop.Address;

public class Graphics {
    public static final int HCENTER  = 1;
    public static final int VCENTER  = 2;
    public static final int LEFT     = 4;
    public static final int RIGHT    = 8;
    public static final int TOP      = 16;
    public static final int BOTTOM   = 32;
    public static final int BASELINE = 64;

    public static final int SOLID  = 0;
    public static final int DOTTED = 1;

    /* Native state array: [handle, tx, ty, clipX, clipY, clipW, clipH, argb, stroke, fontId] */
    private final int[] state = new int[10];
    private final Image owner;
    private Font font = Font.getDefaultFont();

    public Graphics(int imageHandle) {
        this(imageHandle, null);
    }

    Graphics(Image owner) {
        this(owner.internalHandle(), owner);
    }

    private Graphics(int imageHandle, Image owner) {
        this.owner = owner;
        state[0] = imageHandle;
        int w = imageHandle == 0 ? NativeBridge.cVirtWidth() : NativeBridge.cImgWidth(imageHandle);
        int h = imageHandle == 0 ? NativeBridge.cVirtHeight() : NativeBridge.cImgHeight(imageHandle);
        reset(w > 0 ? w : 240, h > 0 ? h : 320);
    }

    public void reset(int w, int h) {
        state[1] = 0;
        state[2] = 0;
        state[3] = 0;
        state[4] = 0;
        state[5] = w;
        state[6] = h;
        state[7] = 0xFF000000;
        state[8] = SOLID;
        font = Font.getDefaultFont();
        state[9] = font.internalSizeId();
    }

    public int[] internalState() { return state; }

    public void translate(int x, int y) {
        state[1] += x;
        state[2] += y;
    }

    public int getTranslateX() { return state[1]; }
    public int getTranslateY() { return state[2]; }

    public int getColor() { return state[7] & 0x00FFFFFF; }
    public int getRedComponent() { return (state[7] >> 16) & 0xFF; }
    public int getGreenComponent() { return (state[7] >> 8) & 0xFF; }
    public int getBlueComponent() { return state[7] & 0xFF; }

    public int getGrayScale() {
        return (getRedComponent() * 77 + getGreenComponent() * 150 + getBlueComponent() * 29) >> 8;
    }

    public void setColor(int RGB) {
        state[7] = 0xFF000000 | (RGB & 0x00FFFFFF);
    }

    public void setColor(int red, int green, int blue) {
        state[7] = 0xFF000000 | ((red & 0xFF) << 16) | ((green & 0xFF) << 8) | (blue & 0xFF);
    }

    public void setGrayScale(int value) {
        int v = value & 0xFF;
        setColor(v, v, v);
    }

    public int getDisplayColor(int color) { return color & 0x00FFFFFF; }

    public Font getFont() { return font; }

    public void setFont(Font f) {
        this.font = (f != null) ? f : Font.getDefaultFont();
        state[9] = this.font.internalSizeId();
    }

    public int getStrokeStyle() { return state[8]; }
    public void setStrokeStyle(int style) { state[8] = (style == DOTTED) ? DOTTED : SOLID; }

    public int getClipX() { return state[3] - state[1]; }
    public int getClipY() { return state[4] - state[2]; }
    public int getClipWidth() { return state[5]; }
    public int getClipHeight() { return state[6]; }

    public void setClip(int x, int y, int width, int height) {
        state[3] = x + state[1];
        state[4] = y + state[2];
        state[5] = width > 0 ? width : 0;
        state[6] = height > 0 ? height : 0;
    }

    public void clipRect(int x, int y, int width, int height) {
        int nx0 = x + state[1];
        int ny0 = y + state[2];
        int nx1 = nx0 + (width > 0 ? width : 0);
        int ny1 = ny0 + (height > 0 ? height : 0);
        int ox0 = state[3];
        int oy0 = state[4];
        int ox1 = ox0 + state[5];
        int oy1 = oy0 + state[6];
        if (nx0 > ox0) ox0 = nx0;
        if (ny0 > oy0) oy0 = ny0;
        if (nx1 < ox1) ox1 = nx1;
        if (ny1 < oy1) oy1 = ny1;
        state[3] = ox0;
        state[4] = oy0;
        state[5] = ox1 > ox0 ? ox1 - ox0 : 0;
        state[6] = oy1 > oy0 ? oy1 - oy0 : 0;
    }

    public void drawLine(int x1, int y1, int x2, int y2) {
        NativeBridge.cDrawLine(Address.ofData(state), x1, y1, x2, y2);
    }

    public void drawRect(int x, int y, int width, int height) {
        NativeBridge.cDrawRect(Address.ofData(state), x, y, width, height);
    }

    public void fillRect(int x, int y, int width, int height) {
        NativeBridge.cFillRect(Address.ofData(state), x, y, width, height);
    }

    public void drawRoundRect(int x, int y, int width, int height, int arcWidth, int arcHeight) {
        NativeBridge.cDrawRoundRect(Address.ofData(state), x, y, width, height, arcWidth, arcHeight);
    }

    public void fillRoundRect(int x, int y, int width, int height, int arcWidth, int arcHeight) {
        NativeBridge.cFillRoundRect(Address.ofData(state), x, y, width, height, arcWidth, arcHeight);
    }

    public void drawArc(int x, int y, int width, int height, int startAngle, int arcAngle) {
        NativeBridge.cDrawArc(Address.ofData(state), x, y, width, height, startAngle, arcAngle);
    }

    public void fillArc(int x, int y, int width, int height, int startAngle, int arcAngle) {
        NativeBridge.cFillArc(Address.ofData(state), x, y, width, height, startAngle, arcAngle);
    }

    public void fillTriangle(int x1, int y1, int x2, int y2, int x3, int y3) {
        NativeBridge.cFillTriangle(Address.ofData(state), x1, y1, x2, y2, x3, y3);
    }

    public void drawString(String str, int x, int y, int anchor) {
        if (str == null || str.length() == 0) return;
        byte[] u = NativeBridge.toUtf8(str);
        NativeBridge.cDrawUtf8(Address.ofData(state), Address.ofData(u), u.length, x, y, anchor);
    }

    public void drawSubstring(String str, int offset, int len, int x, int y, int anchor) {
        if (str == null || offset < 0 || len <= 0 || offset + len > str.length()) return;
        drawString(str.substring(offset, offset + len), x, y, anchor);
    }

    public void drawChar(char character, int x, int y, int anchor) {
        drawString(String.valueOf(character), x, y, anchor);
    }

    public void drawChars(char[] data, int offset, int length, int x, int y, int anchor) {
        if (data == null || offset < 0 || length <= 0 || offset + length > data.length) return;
        drawString(new String(data, offset, length), x, y, anchor);
    }

    public void drawImage(Image img, int x, int y, int anchor) {
        if (img == null) throw new NullPointerException();
        NativeBridge.cDrawImage(Address.ofData(state), img.internalHandle(), x, y, anchor);
    }

    public void drawRegion(Image src, int x_src, int y_src, int width, int height,
                           int transform, int x_dst, int y_dst, int anchor) {
        if (src == null) throw new NullPointerException();
        NativeBridge.cDrawRegion(Address.ofData(state), src.internalHandle(),
                                 x_src, y_src, width, height, transform, x_dst, y_dst, anchor);
    }

    public void drawRGB(int[] rgbData, int offset, int scanlength, int x, int y,
                        int width, int height, boolean processAlpha) {
        if (rgbData == null) throw new NullPointerException();
        NativeBridge.cDrawRgb(Address.ofData(state), Address.ofData(rgbData),
                              offset, scanlength, x, y, width, height, processAlpha ? 1 : 0);
    }

    public void copyArea(int x_src, int y_src, int width, int height,
                         int x_dst, int y_dst, int anchor) {
        NativeBridge.cCopyArea(Address.ofData(state), x_src, y_src, width, height, x_dst, y_dst, anchor);
    }
}
