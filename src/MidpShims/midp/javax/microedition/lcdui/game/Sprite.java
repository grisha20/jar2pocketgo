package javax.microedition.lcdui.game;

import javax.microedition.lcdui.Graphics;
import javax.microedition.lcdui.Image;

public class Sprite extends Layer {
    public static final int TRANS_NONE          = 0;
    public static final int TRANS_MIRROR_ROT180 = 1;
    public static final int TRANS_MIRROR        = 2;
    public static final int TRANS_ROT180        = 3;
    public static final int TRANS_MIRROR_ROT270 = 4;
    public static final int TRANS_ROT90         = 5;
    public static final int TRANS_ROT270        = 6;
    public static final int TRANS_MIRROR_ROT90  = 7;

    private Image sourceImage;
    private int frameWidth;
    private int frameHeight;
    private int rawFrameCount;
    private int[] frameCoordsX;
    private int[] frameCoordsY;
    private int[] sequence;
    private int sequenceIndex;
    private int transform = TRANS_NONE;
    private int refX;
    private int refY;
    private int collX;
    private int collY;
    private int collW;
    private int collH;

    public Sprite(Image image) {
        this(image, image.getWidth(), image.getHeight());
    }

    public Sprite(Image image, int frameWidth, int frameHeight) {
        super(frameWidth, frameHeight);
        initFrames(image, frameWidth, frameHeight);
        defineCollisionRectangle(0, 0, frameWidth, frameHeight);
    }

    public Sprite(Sprite s) {
        super(s.width, s.height);
        this.sourceImage = s.sourceImage;
        this.frameWidth = s.frameWidth;
        this.frameHeight = s.frameHeight;
        this.rawFrameCount = s.rawFrameCount;
        this.frameCoordsX = s.frameCoordsX;
        this.frameCoordsY = s.frameCoordsY;
        this.sequence = s.sequence != null ? s.sequence.clone() : null;
        this.sequenceIndex = s.sequenceIndex;
        this.transform = s.transform;
        this.refX = s.refX;
        this.refY = s.refY;
        this.collX = s.collX;
        this.collY = s.collY;
        this.collW = s.collW;
        this.collH = s.collH;
        this.x = s.x;
        this.y = s.y;
        this.visible = s.visible;
    }

    private void initFrames(Image image, int fw, int fh) {
        if (image == null) throw new NullPointerException();
        if (fw <= 0 || fh <= 0 || image.getWidth() % fw != 0 || image.getHeight() % fh != 0) {
            throw new IllegalArgumentException();
        }
        this.sourceImage = image;
        this.frameWidth = fw;
        this.frameHeight = fh;
        int cols = image.getWidth() / fw;
        int rows = image.getHeight() / fh;
        this.rawFrameCount = cols * rows;
        this.frameCoordsX = new int[rawFrameCount];
        this.frameCoordsY = new int[rawFrameCount];
        int idx = 0;
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < cols; c++) {
                frameCoordsX[idx] = c * fw;
                frameCoordsY[idx] = r * fh;
                idx++;
            }
        }
        this.sequence = new int[rawFrameCount];
        for (int i = 0; i < rawFrameCount; i++) sequence[i] = i;
        this.sequenceIndex = 0;
        updateDimensions();
    }

    private void updateDimensions() {
        if (transform >= 4) {
            this.width = frameHeight;
            this.height = frameWidth;
        } else {
            this.width = frameWidth;
            this.height = frameHeight;
        }
    }

    public void setImage(Image img, int frameWidth, int frameHeight) {
        initFrames(img, frameWidth, frameHeight);
        defineCollisionRectangle(0, 0, frameWidth, frameHeight);
    }

    public int getRawFrameCount() { return rawFrameCount; }
    public int getFrameSequenceLength() { return sequence.length; }
    public int getFrame() { return sequenceIndex; }

    public void setFrame(int sequenceIndex) {
        if (sequenceIndex < 0 || sequenceIndex >= sequence.length) throw new IndexOutOfBoundsException();
        this.sequenceIndex = sequenceIndex;
    }

    public void nextFrame() { sequenceIndex = (sequenceIndex + 1) % sequence.length; }
    public void prevFrame() { sequenceIndex = (sequenceIndex + sequence.length - 1) % sequence.length; }

    public void setFrameSequence(int[] sequence) {
        if (sequence == null) {
            this.sequence = new int[rawFrameCount];
            for (int i = 0; i < rawFrameCount; i++) this.sequence[i] = i;
        } else {
            if (sequence.length == 0) throw new IllegalArgumentException();
            for (int v : sequence) {
                if (v < 0 || v >= rawFrameCount) throw new ArrayIndexOutOfBoundsException();
            }
            this.sequence = sequence.clone();
        }
        this.sequenceIndex = 0;
    }

    public void setTransform(int transform) {
        if (transform < 0 || transform > 7) throw new IllegalArgumentException();
        int oldRefScreenX = this.x + transformedRefX();
        int oldRefScreenY = this.y + transformedRefY();
        this.transform = transform;
        updateDimensions();
        this.x = oldRefScreenX - transformedRefX();
        this.y = oldRefScreenY - transformedRefY();
    }

    public void defineReferencePixel(int x, int y) {
        this.refX = x;
        this.refY = y;
    }

    private int transformedRefX() {
        switch (transform) {
            case TRANS_MIRROR:
            case TRANS_ROT180:        return frameWidth - 1 - refX;
            case TRANS_MIRROR_ROT270:
            case TRANS_ROT90:         return frameHeight - 1 - refY;
            case TRANS_ROT270:
            case TRANS_MIRROR_ROT90:  return refY;
            default:                  return refX;
        }
    }

    private int transformedRefY() {
        switch (transform) {
            case TRANS_MIRROR_ROT180:
            case TRANS_ROT180:        return frameHeight - 1 - refY;
            case TRANS_MIRROR_ROT270:
            case TRANS_ROT270:        return refX;
            case TRANS_ROT90:
            case TRANS_MIRROR_ROT90:  return frameWidth - 1 - refX;
            default:                  return refY;
        }
    }

    public void setRefPixelPosition(int x, int y) {
        this.x = x - transformedRefX();
        this.y = y - transformedRefY();
    }

    public int getRefPixelX() { return this.x + transformedRefX(); }
    public int getRefPixelY() { return this.y + transformedRefY(); }

    public void defineCollisionRectangle(int x, int y, int width, int height) {
        if (width < 0 || height < 0) throw new IllegalArgumentException();
        this.collX = x;
        this.collY = y;
        this.collW = width;
        this.collH = height;
    }

    private void getTransformedCollRect(int[] out) {
        int cx = collX, cy = collY, cw = collW, ch = collH;
        switch (transform) {
            case TRANS_NONE:          out[0] = cx; out[1] = cy; out[2] = cw; out[3] = ch; break;
            case TRANS_MIRROR_ROT180: out[0] = cx; out[1] = frameHeight - cy - ch; out[2] = cw; out[3] = ch; break;
            case TRANS_MIRROR:        out[0] = frameWidth - cx - cw; out[1] = cy; out[2] = cw; out[3] = ch; break;
            case TRANS_ROT180:        out[0] = frameWidth - cx - cw; out[1] = frameHeight - cy - ch; out[2] = cw; out[3] = ch; break;
            case TRANS_MIRROR_ROT270: out[0] = cy; out[1] = cx; out[2] = ch; out[3] = cw; break;
            case TRANS_ROT90:         out[0] = frameHeight - cy - ch; out[1] = cx; out[2] = ch; out[3] = cw; break;
            case TRANS_ROT270:        out[0] = cy; out[1] = frameWidth - cx - cw; out[2] = ch; out[3] = cw; break;
            case TRANS_MIRROR_ROT90:  out[0] = frameHeight - cy - ch; out[1] = frameWidth - cx - cw; out[2] = ch; out[3] = cw; break;
        }
        out[0] += this.x;
        out[1] += this.y;
    }

    public boolean collidesWith(Sprite s, boolean pixelLevel) {
        if (!visible || s == null || !s.visible) return false;
        int[] a = new int[4];
        int[] b = new int[4];
        getTransformedCollRect(a);
        s.getTransformedCollRect(b);
        return rectsOverlap(a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
    }

    public boolean collidesWith(Image image, int x, int y, boolean pixelLevel) {
        if (!visible || image == null) return false;
        int[] a = new int[4];
        getTransformedCollRect(a);
        return rectsOverlap(a[0], a[1], a[2], a[3], x, y, image.getWidth(), image.getHeight());
    }

    public boolean collidesWith(TiledLayer t, boolean pixelLevel) {
        if (!visible || t == null || !t.visible) return false;
        int[] a = new int[4];
        getTransformedCollRect(a);
        int x0 = a[0], y0 = a[1], x1 = a[0] + a[2], y1 = a[1] + a[3];
        if (!rectsOverlap(x0, y0, a[2], a[3], t.x, t.y, t.width, t.height)) return false;
        int cw = t.getCellWidth();
        int ch = t.getCellHeight();
        int c0 = Math.max(0, (x0 - t.x) / cw);
        int c1 = Math.min(t.getColumns() - 1, (x1 - 1 - t.x) / cw);
        int r0 = Math.max(0, (y0 - t.y) / ch);
        int r1 = Math.min(t.getRows() - 1, (y1 - 1 - t.y) / ch);
        for (int r = r0; r <= r1; r++) {
            for (int c = c0; c <= c1; c++) {
                if (t.getCell(c, r) != 0) return true;
            }
        }
        return false;
    }

    private static boolean rectsOverlap(int ax, int ay, int aw, int ah,
                                        int bx, int by, int bw, int bh) {
        return aw > 0 && ah > 0 && bw > 0 && bh > 0 &&
               ax < bx + bw && ax + aw > bx && ay < by + bh && ay + ah > by;
    }

    @Override
    public void paint(Graphics g) {
        if (!visible) return;
        int raw = sequence[sequenceIndex];
        g.drawRegion(sourceImage, frameCoordsX[raw], frameCoordsY[raw],
                     frameWidth, frameHeight, transform, x, y,
                     Graphics.TOP | Graphics.LEFT);
    }
}
