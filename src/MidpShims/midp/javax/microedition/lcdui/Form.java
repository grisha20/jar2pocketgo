package javax.microedition.lcdui;

import jar2pocketgo.MidpRuntime;
import java.util.Vector;

public class Form extends Screen {
    private final Vector<Item> items = new Vector<Item>();
    private ItemStateListener itemStateListener;
    private int focusIndex = 0;

    public Form(String title) {
        setTitle(title);
    }

    public Form(String title, Item[] items) {
        setTitle(title);
        if (items != null) {
            for (Item it : items) append(it);
        }
    }

    public int append(Item item) {
        if (item == null) throw new NullPointerException();
        item.internalSetOwner(this);
        items.addElement(item);
        MidpRuntime.requestRepaint();
        return items.size() - 1;
    }

    public int append(String str) { return append(new StringItem(null, str)); }
    public int append(Image img) { return append(new ImageItem(null, img, Item.LAYOUT_DEFAULT, null)); }

    public void insert(int itemNum, Item item) {
        if (item == null) throw new NullPointerException();
        item.internalSetOwner(this);
        items.insertElementAt(item, itemNum);
        MidpRuntime.requestRepaint();
    }

    public void delete(int itemNum) {
        Item it = items.elementAt(itemNum);
        it.internalSetOwner(null);
        items.removeElementAt(itemNum);
        if (focusIndex >= items.size() && focusIndex > 0) focusIndex--;
        MidpRuntime.requestRepaint();
    }

    public void deleteAll() {
        for (int i = 0; i < items.size(); i++) items.elementAt(i).internalSetOwner(null);
        items.removeAllElements();
        focusIndex = 0;
        MidpRuntime.requestRepaint();
    }

    public void set(int itemNum, Item item) {
        items.elementAt(itemNum).internalSetOwner(null);
        item.internalSetOwner(this);
        items.setElementAt(item, itemNum);
        MidpRuntime.requestRepaint();
    }

    public Item get(int itemNum) { return items.elementAt(itemNum); }
    public int size() { return items.size(); }

    public void setItemStateListener(ItemStateListener iListener) {
        this.itemStateListener = iListener;
    }

    void internalInvalidate() {
        MidpRuntime.requestRepaint();
    }

    void internalNotifyItemChanged(Item item) {
        if (itemStateListener != null) {
            itemStateListener.itemStateChanged(item);
        }
    }

    @Override
    protected void paintScreen(Graphics g, int x, int y, int w, int h) {
        Font f = Font.getDefaultFont();
        int[] heights = new int[items.size()];
        int totalBeforeFocus = 0;
        for (int i = 0; i < items.size(); i++) {
            heights[i] = items.elementAt(i).internalMeasureHeight(f, w);
            if (i < focusIndex) totalBeforeFocus += heights[i] + 4;
        }
        int scrollY = Math.max(0, totalBeforeFocus - h / 2);
        int cy = y - scrollY;
        for (int i = 0; i < items.size(); i++) {
            Item it = items.elementAt(i);
            int ih = heights[i];
            if (cy + ih >= y && cy < y + h) {
                it.internalPaint(g, x, cy, w, i == focusIndex);
            }
            cy += ih + 4;
        }
    }

    @Override
    public void internalShowNotify(boolean s) {
        super.internalShowNotify(s);
        for (int i = 0; i < items.size(); i++) {
            items.elementAt(i).internalShowNotify(s);
        }
    }

    @Override
    public void internalKeyEvent(int keyCode, boolean pressed) {
        if (!pressed) {
            if (focusIndex >= 0 && focusIndex < items.size()) {
                items.elementAt(focusIndex).internalKeyRelease(keyCode);
            }
            return;
        }
        if (dispatchSoftkey(keyCode)) return;
        if (items.isEmpty()) return;
        if (focusIndex >= 0 && focusIndex < items.size()) {
            if (items.elementAt(focusIndex).internalKey(keyCode)) return;
        }
        if (keyCode == -1 || keyCode == Canvas.KEY_NUM2) {
            focusIndex = (focusIndex + items.size() - 1) % items.size();
            MidpRuntime.requestRepaint();
        } else if (keyCode == -2 || keyCode == Canvas.KEY_NUM8) {
            focusIndex = (focusIndex + 1) % items.size();
            MidpRuntime.requestRepaint();
        }
    }

    @Override
    public void internalKeyRepeated(int keyCode) {
        if (focusIndex >= 0 && focusIndex < items.size()) {
            items.elementAt(focusIndex).internalKeyRepeat(keyCode);
        }
    }
}
