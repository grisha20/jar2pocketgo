package javax.microedition.lcdui.game;

import javax.microedition.lcdui.Graphics;
import java.util.Vector;

public class LayerManager {
    private final Vector<Layer> layers = new Vector<Layer>();
    private int viewX;
    private int viewY;
    private int viewW = Integer.MAX_VALUE;
    private int viewH = Integer.MAX_VALUE;

    public LayerManager() {}

    public void append(Layer l) {
        if (l == null) throw new NullPointerException();
        layers.removeElement(l);
        layers.addElement(l);
    }

    public void insert(Layer l, int index) {
        if (l == null) throw new NullPointerException();
        layers.removeElement(l);
        layers.insertElementAt(l, index);
    }

    public Layer getLayerAt(int index) { return layers.elementAt(index); }
    public int getSize() { return layers.size(); }

    public void remove(Layer l) {
        if (l != null) layers.removeElement(l);
    }

    public void setViewWindow(int x, int y, int width, int height) {
        if (width < 0 || height < 0) throw new IllegalArgumentException();
        viewX = x;
        viewY = y;
        viewW = width;
        viewH = height;
    }

    public void paint(Graphics g, int x, int y) {
        int cx = g.getClipX();
        int cy = g.getClipY();
        int cw = g.getClipWidth();
        int ch = g.getClipHeight();

        g.translate(x - viewX, y - viewY);
        g.clipRect(viewX, viewY, viewW, viewH);

        for (int i = layers.size() - 1; i >= 0; i--) {
            Layer l = layers.elementAt(i);
            if (l.isVisible()) {
                l.paint(g);
            }
        }

        g.translate(viewX - x, viewY - y);
        g.setClip(cx, cy, cw, ch);
    }
}
