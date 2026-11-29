package javax.microedition.lcdui;

import jar2pocketgo.NativeBridge;
import org.teavm.interop.Address;

public final class Font {
    public static final int STYLE_PLAIN      = 0;
    public static final int STYLE_BOLD       = 1;
    public static final int STYLE_ITALIC     = 2;
    public static final int STYLE_UNDERLINED = 4;

    public static final int SIZE_SMALL  = 8;
    public static final int SIZE_MEDIUM = 0;
    public static final int SIZE_LARGE  = 16;

    public static final int FACE_SYSTEM       = 0;
    public static final int FACE_MONOSPACE    = 32;
    public static final int FACE_PROPORTIONAL = 64;

    public static final int FONT_STATIC_TEXT = 0;
    public static final int FONT_INPUT_TEXT  = 1;

    private static final Font DEFAULT_FONT = new Font(FACE_SYSTEM, STYLE_PLAIN, SIZE_MEDIUM);

    private final int face;
    private final int style;
    private final int size;
    private final int nativeSizeId;

    private Font(int face, int style, int size) {
        this.face = face;
        this.style = style;
        this.size = size;
        if (size == SIZE_SMALL) this.nativeSizeId = 0;
        else if (size == SIZE_LARGE) this.nativeSizeId = 2;
        else this.nativeSizeId = 1;
    }

    public static Font getDefaultFont() { return DEFAULT_FONT; }

    public static Font getFont(int fontSpecifier) { return DEFAULT_FONT; }

    public static Font getFont(int face, int style, int size) {
        if (face == FACE_SYSTEM && style == STYLE_PLAIN && size == SIZE_MEDIUM) {
            return DEFAULT_FONT;
        }
        return new Font(face, style, size);
    }

    public int getFace() { return face; }
    public int getStyle() { return style; }
    public int getSize() { return size; }
    public int internalSizeId() { return nativeSizeId; }

    public boolean isPlain() { return style == STYLE_PLAIN; }
    public boolean isBold() { return (style & STYLE_BOLD) != 0; }
    public boolean isItalic() { return (style & STYLE_ITALIC) != 0; }
    public boolean isUnderlined() { return (style & STYLE_UNDERLINED) != 0; }

    public int getHeight() { return NativeBridge.cFontHeight(nativeSizeId); }
    public int getBaselinePosition() { return NativeBridge.cFontBaseline(nativeSizeId); }

    public int stringWidth(String str) {
        if (str == null || str.length() == 0) return 0;
        byte[] u = NativeBridge.toUtf8(str);
        return NativeBridge.cFontWidth(nativeSizeId, Address.ofData(u), u.length);
    }

    public int substringWidth(String str, int offset, int len) {
        if (str == null || offset < 0 || len <= 0 || offset + len > str.length()) return 0;
        return stringWidth(str.substring(offset, offset + len));
    }

    public int charWidth(char ch) {
        return stringWidth(String.valueOf(ch));
    }

    public int charsWidth(char[] ch, int offset, int length) {
        if (ch == null || offset < 0 || length <= 0 || offset + length > ch.length) return 0;
        return stringWidth(new String(ch, offset, length));
    }
}
