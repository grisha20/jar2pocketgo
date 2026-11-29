package javax.microedition.lcdui;

import jar2pocketgo.NativeBridge;
import jar2pocketgo.PakResources;
import org.teavm.interop.Address;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;

public class Image {
    private int handle;
    private final int width;
    private final int height;
    private final boolean mutable;

    private Image(int handle, boolean mutable) {
        this.handle = handle;
        this.mutable = mutable;
        this.width = NativeBridge.cImgWidth(handle);
        this.height = NativeBridge.cImgHeight(handle);
    }

    public int internalHandle() { return handle; }

    public void dispose() {
        if (handle > 0) {
            NativeBridge.cImgRelease(handle);
            handle = -1;
        }
    }

    public static Image createImage(int width, int height) {
        if (width <= 0 || height <= 0) throw new IllegalArgumentException();
        int h = NativeBridge.cImgCreateMutable(width, height);
        if (h <= 0) throw new OutOfMemoryError();
        return new Image(h, true);
    }

    public static Image createImage(String name) throws IOException {
        if (name == null) throw new NullPointerException();
        byte[] data = PakResources.readAllBytes(name);
        if (data == null) throw new IOException("Resource not found: " + name);
        return createImage(data, 0, data.length);
    }

    public static Image createImage(InputStream stream) throws IOException {
        if (stream == null) throw new NullPointerException();
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[4096];
        int r;
        while ((r = stream.read(buf)) >= 0) {
            if (r > 0) out.write(buf, 0, r);
        }
        byte[] bytes = out.toByteArray();
        return createImage(bytes, 0, bytes.length);
    }

    public static Image createImage(byte[] imageData, int imageOffset, int imageLength) {
        if (imageData == null) throw new NullPointerException();
        if (imageOffset < 0 || imageLength <= 0 || imageOffset + imageLength > imageData.length) {
            throw new IllegalArgumentException();
        }
        Address addr = Address.ofData(imageData).add(imageOffset);
        int h = NativeBridge.cImgCreateEncoded(addr, imageLength);
        if (h <= 0) throw new IllegalArgumentException();
        return new Image(h, false);
    }

    public static Image createImage(Image source) {
        if (source == null) throw new NullPointerException();
        int h = NativeBridge.cImgCreateRegion(source.handle, 0, 0, source.width, source.height, 0);
        if (h <= 0) throw new IllegalArgumentException();
        return new Image(h, false);
    }

    public static Image createImage(Image image, int x, int y, int width, int height, int transform) {
        if (image == null) throw new NullPointerException();
        int h = NativeBridge.cImgCreateRegion(image.handle, x, y, width, height, transform);
        if (h <= 0) throw new IllegalArgumentException();
        return new Image(h, false);
    }

    public static Image createRGBImage(int[] rgb, int width, int height, boolean processAlpha) {
        if (rgb == null) throw new NullPointerException();
        if (width <= 0 || height <= 0) throw new IllegalArgumentException();
        int h = NativeBridge.cImgCreateRgb(Address.ofData(rgb), width, height, processAlpha ? 1 : 0);
        if (h <= 0) throw new IllegalArgumentException();
        return new Image(h, false);
    }

    public Graphics getGraphics() {
        if (!mutable) throw new IllegalStateException("Immutable image");
        return new Graphics(handle);
    }

    public int getWidth() { return width; }
    public int getHeight() { return height; }
    public boolean isMutable() { return mutable; }

    public void getRGB(int[] rgbData, int offset, int scanlength, int x, int y, int width, int height) {
        if (rgbData == null) throw new NullPointerException();
        NativeBridge.cImgGetRgb(handle, Address.ofData(rgbData), offset, scanlength, x, y, width, height);
    }
}
