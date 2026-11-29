package com.nokia.mid.ui;

import jar2pocketgo.NativeBridge;
import org.teavm.interop.Address;
import javax.microedition.lcdui.Graphics;
import javax.microedition.lcdui.Image;
import javax.microedition.lcdui.game.Sprite;

final class DirectGraphicsImpl implements DirectGraphics {
    private final Graphics g;
    private int argbColor = 0xFF000000;

    DirectGraphicsImpl(Graphics g) {
        this.g = g;
    }

    @Override
    public void setARGBColor(int argbColor) {
        this.argbColor = argbColor;
        g.setColor(argbColor);
    }

    @Override
    public int getAlphaComponent() {
        return (argbColor >>> 24) & 0xFF;
    }

    @Override
    public int getNativePixelFormat() {
        return TYPE_USHORT_565_RGB;
    }

    private static int toSpriteTransform(int manip) {
        int rot = manip & 0x0FFF;
        boolean fh = (manip & FLIP_HORIZONTAL) != 0;
        boolean fv = (manip & FLIP_VERTICAL) != 0;
        if (fh && fv) { rot = (rot + 180) % 360; fh = false; }
        else if (fv)  { rot = (rot + 180) % 360; fh = true; }
        if (!fh) {
            if (rot == 90)  return Sprite.TRANS_ROT270;
            if (rot == 180) return Sprite.TRANS_ROT180;
            if (rot == 270) return Sprite.TRANS_ROT90;
            return Sprite.TRANS_NONE;
        } else {
            if (rot == 90)  return Sprite.TRANS_MIRROR_ROT270;
            if (rot == 180) return Sprite.TRANS_MIRROR_ROT180;
            if (rot == 270) return Sprite.TRANS_MIRROR_ROT90;
            return Sprite.TRANS_MIRROR;
        }
    }

    @Override
    public void drawImage(Image img, int x, int y, int anchor, int manipulation) {
        g.drawRegion(img, 0, 0, img.getWidth(), img.getHeight(),
                     toSpriteTransform(manipulation), x, y, anchor);
    }

    @Override
    public void drawTriangle(int x1, int y1, int x2, int y2, int x3, int y3, int argbColor) {
        int prev = g.getColor();
        g.setColor(argbColor);
        g.drawLine(x1, y1, x2, y2);
        g.drawLine(x2, y2, x3, y3);
        g.drawLine(x3, y3, x1, y1);
        g.setColor(prev);
    }

    @Override
    public void fillTriangle(int x1, int y1, int x2, int y2, int x3, int y3, int argbColor) {
        int prev = g.getColor();
        g.setColor(argbColor);
        g.fillTriangle(x1, y1, x2, y2, x3, y3);
        g.setColor(prev);
    }

    @Override
    public void drawPolygon(int[] xPoints, int xOffset, int[] yPoints, int yOffset,
                            int nPoints, int argbColor) {
        NativeBridge.cNokiaDrawPolygon(Address.ofData(g.internalState()),
                                       Address.ofData(xPoints), xOffset,
                                       Address.ofData(yPoints), yOffset, nPoints, argbColor);
    }

    @Override
    public void fillPolygon(int[] xPoints, int xOffset, int[] yPoints, int yOffset,
                            int nPoints, int argbColor) {
        NativeBridge.cNokiaFillPolygon(Address.ofData(g.internalState()),
                                       Address.ofData(xPoints), xOffset,
                                       Address.ofData(yPoints), yOffset, nPoints, argbColor);
    }

    @Override
    public void drawPixels(short[] pixels, boolean transparency, int offset, int scanlength,
                           int x, int y, int width, int height, int manipulation, int format) {
        NativeBridge.cNokiaDrawPixelsU16(Address.ofData(g.internalState()),
                                         Address.ofData(pixels), transparency ? 1 : 0,
                                         offset, scanlength, x, y, width, height, manipulation, format);
    }

    @Override
    public void drawPixels(int[] pixels, boolean transparency, int offset, int scanlength,
                           int x, int y, int width, int height, int manipulation, int format) {
        if (pixels == null || width <= 0 || height <= 0) return;
        g.drawRGB(pixels, offset, scanlength, x, y, width, height, transparency);
    }

    @Override
    public void drawPixels(byte[] pixels, byte[] transparencyMask, int offset, int scanlength,
                           int x, int y, int width, int height, int manipulation, int format) {
        NativeBridge.logOnce(10, "DirectGraphics.drawPixels(byte[]) minimal stub");
    }

    @Override
    public void getPixels(short[] pixels, int offset, int scanlength, int x, int y,
                          int width, int height, int format) {
        if (pixels == null || width <= 0 || height <= 0) return;
        int handle = g.internalState()[0];
        int[] argb = new int[width * height];
        NativeBridge.cImgGetRgb(handle, Address.ofData(argb), 0, width, x, y, width, height);
        for (int r = 0; r < height; r++) {
            for (int c = 0; c < width; c++) {
                int p = argb[r * width + c];
                int a = (p >>> 24) & 0xFF;
                int cr = (p >> 16) & 0xFF;
                int cg = (p >> 8) & 0xFF;
                int cb = p & 0xFF;
                short val;
                if (format == TYPE_USHORT_4444_ARGB) {
                    val = (short)(((a >> 4) << 12) | ((cr >> 4) << 8) | ((cg >> 4) << 4) | (cb >> 4));
                } else {
                    val = (short)(((cr >> 3) << 11) | ((cg >> 2) << 5) | (cb >> 3));
                }
                pixels[offset + r * scanlength + c] = val;
            }
        }
    }

    @Override
    public void getPixels(byte[] pixels, byte[] transparencyMask, int offset, int scanlength,
                          int x, int y, int width, int height, int format) {
        NativeBridge.logOnce(11, "DirectGraphics.getPixels(byte[]) minimal stub");
    }

    @Override
    public void getPixels(int[] pixels, int offset, int scanlength, int x, int y,
                          int width, int height, int format) {
        if (pixels == null || width <= 0 || height <= 0) return;
        int handle = g.internalState()[0];
        NativeBridge.cImgGetRgb(handle, Address.ofData(pixels), offset, scanlength, x, y, width, height);
    }
}
