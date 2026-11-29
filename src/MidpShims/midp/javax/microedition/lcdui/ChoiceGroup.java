package javax.microedition.lcdui;

import java.util.Vector;

public class ChoiceGroup extends Item implements Choice {
    private final int choiceType;
    private final Vector<String> strings = new Vector<String>();
    private final Vector<Image> images = new Vector<Image>();
    private final Vector<Boolean> selected = new Vector<Boolean>();
    private int fitPolicy = TEXT_WRAP_DEFAULT;
    private int cursor = 0;

    public ChoiceGroup(String label, int choiceType) {
        this(label, choiceType, new String[0], null);
    }

    public ChoiceGroup(String label, int choiceType, String[] stringElements, Image[] imageElements) {
        super(label);
        this.choiceType = choiceType;
        if (stringElements != null) {
            for (int i = 0; i < stringElements.length; i++) {
                Image im = (imageElements != null && i < imageElements.length) ? imageElements[i] : null;
                append(stringElements[i], im);
            }
        }
    }

    @Override public int size() { return strings.size(); }
    @Override public String getString(int elementNum) { return strings.elementAt(elementNum); }
    @Override public Image getImage(int elementNum) { return images.elementAt(elementNum); }

    @Override
    public int append(String stringPart, Image imagePart) {
        strings.addElement(stringPart != null ? stringPart : "");
        images.addElement(imagePart);
        boolean sel = (choiceType == EXCLUSIVE && strings.size() == 1);
        selected.addElement(sel ? Boolean.TRUE : Boolean.FALSE);
        invalidate();
        return strings.size() - 1;
    }

    @Override
    public void insert(int elementNum, String stringPart, Image imagePart) {
        strings.insertElementAt(stringPart != null ? stringPart : "", elementNum);
        images.insertElementAt(imagePart, elementNum);
        selected.insertElementAt(Boolean.FALSE, elementNum);
        invalidate();
    }

    @Override
    public void delete(int elementNum) {
        strings.removeElementAt(elementNum);
        images.removeElementAt(elementNum);
        selected.removeElementAt(elementNum);
        if (cursor >= strings.size() && cursor > 0) cursor--;
        invalidate();
    }

    @Override
    public void deleteAll() {
        strings.removeAllElements();
        images.removeAllElements();
        selected.removeAllElements();
        cursor = 0;
        invalidate();
    }

    @Override
    public void set(int elementNum, String stringPart, Image imagePart) {
        strings.setElementAt(stringPart != null ? stringPart : "", elementNum);
        images.setElementAt(imagePart, elementNum);
        invalidate();
    }

    @Override
    public boolean isSelected(int elementNum) {
        return selected.elementAt(elementNum).booleanValue();
    }

    @Override
    public int getSelectedIndex() {
        if (choiceType == MULTIPLE) return -1;
        for (int i = 0; i < selected.size(); i++) {
            if (selected.elementAt(i).booleanValue()) return i;
        }
        return strings.isEmpty() ? -1 : 0;
    }

    @Override
    public int getSelectedFlags(boolean[] arr) {
        int cnt = 0;
        for (int i = 0; i < selected.size(); i++) {
            boolean s = selected.elementAt(i).booleanValue();
            if (arr != null && i < arr.length) arr[i] = s;
            if (s) cnt++;
        }
        return cnt;
    }

    @Override
    public void setSelectedIndex(int elementNum, boolean flag) {
        if (elementNum < 0 || elementNum >= selected.size()) return;
        if (choiceType == EXCLUSIVE || choiceType == POPUP) {
            if (!flag) return;
            for (int i = 0; i < selected.size(); i++) {
                selected.setElementAt(i == elementNum ? Boolean.TRUE : Boolean.FALSE, i);
            }
        } else {
            selected.setElementAt(flag ? Boolean.TRUE : Boolean.FALSE, elementNum);
        }
        invalidate();
    }

    @Override
    public void setSelectedFlags(boolean[] arr) {
        if (arr == null) return;
        for (int i = 0; i < selected.size() && i < arr.length; i++) {
            selected.setElementAt(arr[i] ? Boolean.TRUE : Boolean.FALSE, i);
        }
        invalidate();
    }

    @Override public void setFitPolicy(int fitPolicy) { this.fitPolicy = fitPolicy; }
    @Override public int getFitPolicy() { return fitPolicy; }
    @Override public void setFont(int elementNum, Font font) {}
    @Override public Font getFont(int elementNum) { return Font.getDefaultFont(); }
    @Override boolean isInteractive() { return !strings.isEmpty(); }

    @Override
    int internalMeasureHeight(Font f, int width) {
        int h = Math.max(1, strings.size()) * (f.getHeight() + 2);
        if (getLabel() != null && getLabel().length() > 0) h += f.getHeight() + 2;
        return h;
    }

    @Override
    void internalPaint(Graphics g, int x, int y, int w, boolean focused) {
        Font f = Font.getDefaultFont();
        int cy = y;
        if (getLabel() != null && getLabel().length() > 0) {
            g.setFont(f);
            g.setColor(focused ? 0xFFE060 : 0x90B0D0);
            g.drawString(getLabel(), x, cy, Graphics.TOP | Graphics.LEFT);
            cy += f.getHeight() + 2;
        }
        for (int i = 0; i < strings.size(); i++) {
            boolean sel = isSelected(i);
            String mark = (choiceType == MULTIPLE) ? (sel ? "[x] " : "[ ] ") : (sel ? "(*) " : "( ) ");
            g.setColor(focused && cursor == i ? 0x2060B0 : 0x182028);
            g.fillRect(x, cy, w - 4, f.getHeight() + 2);
            g.setColor(0xF0F4F8);
            g.drawString(mark + strings.elementAt(i), x + 2, cy + 1, Graphics.TOP | Graphics.LEFT);
            cy += f.getHeight() + 2;
        }
    }

    @Override
    boolean internalKey(int keyCode) {
        if (strings.isEmpty()) return false;
        if (keyCode == -3) { cursor = (cursor + strings.size() - 1) % strings.size(); invalidate(); return true; }
        if (keyCode == -4) { cursor = (cursor + 1) % strings.size(); invalidate(); return true; }
        if (keyCode == -5 || keyCode == Canvas.KEY_NUM5) {
            setSelectedIndex(cursor, choiceType == MULTIPLE ? !isSelected(cursor) : true);
            notifyStateChanged();
            return true;
        }
        return false;
    }
}
