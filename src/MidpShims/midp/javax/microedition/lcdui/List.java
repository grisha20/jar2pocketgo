package javax.microedition.lcdui;

import jar2pocketgo.MidpRuntime;
import java.util.Vector;

public class List extends Screen implements Choice {
    public static final Command SELECT_COMMAND = new Command("", Command.SCREEN, 0);

    private final int listType;
    private final Vector<String> strings = new Vector<String>();
    private final Vector<Image> images = new Vector<Image>();
    private final Vector<Boolean> selected = new Vector<Boolean>();
    private Command selectCommand = SELECT_COMMAND;
    private int fitPolicy = TEXT_WRAP_DEFAULT;
    private int cursor = 0;

    public List(String title, int listType) {
        this(title, listType, new String[0], null);
    }

    public List(String title, int listType, String[] stringElements, Image[] imageElements) {
        setTitle(title);
        this.listType = listType;
        if (stringElements != null) {
            for (int i = 0; i < stringElements.length; i++) {
                Image im = (imageElements != null && i < imageElements.length) ? imageElements[i] : null;
                append(stringElements[i], im);
            }
        }
    }

    public void setSelectCommand(Command command) {
        this.selectCommand = command != null ? command : SELECT_COMMAND;
    }

    @Override public int size() { return strings.size(); }
    @Override public String getString(int elementNum) { return strings.elementAt(elementNum); }
    @Override public Image getImage(int elementNum) { return images.elementAt(elementNum); }

    @Override
    public int append(String stringPart, Image imagePart) {
        strings.addElement(stringPart != null ? stringPart : "");
        images.addElement(imagePart);
        boolean sel = (strings.size() == 1 && (listType == IMPLICIT || listType == EXCLUSIVE));
        selected.addElement(sel ? Boolean.TRUE : Boolean.FALSE);
        MidpRuntime.requestRepaint();
        return strings.size() - 1;
    }

    @Override
    public void insert(int elementNum, String stringPart, Image imagePart) {
        strings.insertElementAt(stringPart != null ? stringPart : "", elementNum);
        images.insertElementAt(imagePart, elementNum);
        selected.insertElementAt(Boolean.FALSE, elementNum);
        MidpRuntime.requestRepaint();
    }

    @Override
    public void delete(int elementNum) {
        strings.removeElementAt(elementNum);
        images.removeElementAt(elementNum);
        selected.removeElementAt(elementNum);
        if (cursor >= strings.size() && cursor > 0) cursor--;
        MidpRuntime.requestRepaint();
    }

    @Override
    public void deleteAll() {
        strings.removeAllElements();
        images.removeAllElements();
        selected.removeAllElements();
        cursor = 0;
        MidpRuntime.requestRepaint();
    }

    @Override
    public void set(int elementNum, String stringPart, Image imagePart) {
        strings.setElementAt(stringPart != null ? stringPart : "", elementNum);
        images.setElementAt(imagePart, elementNum);
        MidpRuntime.requestRepaint();
    }

    @Override public boolean isSelected(int elementNum) {
        if (listType == IMPLICIT) return elementNum == cursor;
        return selected.elementAt(elementNum).booleanValue();
    }

    @Override
    public int getSelectedIndex() {
        if (listType == MULTIPLE) return -1;
        if (listType == IMPLICIT) return strings.isEmpty() ? -1 : cursor;
        for (int i = 0; i < selected.size(); i++) {
            if (selected.elementAt(i).booleanValue()) return i;
        }
        return strings.isEmpty() ? -1 : 0;
    }

    @Override
    public int getSelectedFlags(boolean[] arr) {
        int cnt = 0;
        for (int i = 0; i < selected.size(); i++) {
            boolean s = isSelected(i);
            if (arr != null && i < arr.length) arr[i] = s;
            if (s) cnt++;
        }
        return cnt;
    }

    @Override
    public void setSelectedIndex(int elementNum, boolean flag) {
        if (elementNum < 0 || elementNum >= strings.size()) return;
        if (listType == IMPLICIT) {
            if (flag) cursor = elementNum;
        } else if (listType == EXCLUSIVE) {
            if (!flag) return;
            for (int i = 0; i < selected.size(); i++) {
                selected.setElementAt(i == elementNum ? Boolean.TRUE : Boolean.FALSE, i);
            }
            cursor = elementNum;
        } else {
            selected.setElementAt(flag ? Boolean.TRUE : Boolean.FALSE, elementNum);
        }
        MidpRuntime.requestRepaint();
    }

    @Override
    public void setSelectedFlags(boolean[] arr) {
        if (arr == null) return;
        for (int i = 0; i < selected.size() && i < arr.length; i++) {
            selected.setElementAt(arr[i] ? Boolean.TRUE : Boolean.FALSE, i);
        }
        MidpRuntime.requestRepaint();
    }

    @Override public void setFitPolicy(int fitPolicy) { this.fitPolicy = fitPolicy; }
    @Override public int getFitPolicy() { return fitPolicy; }
    @Override public void setFont(int elementNum, Font font) {}
    @Override public Font getFont(int elementNum) { return Font.getDefaultFont(); }

    @Override
    protected void paintScreen(Graphics g, int x, int y, int w, int h) {
        if (strings.isEmpty()) return;
        Font f = Font.getDefaultFont();
        int rowH = f.getHeight() + 6;
        int visibleRows = Math.max(1, h / rowH);
        int start = Math.max(0, Math.min(cursor - visibleRows / 2, Math.max(0, strings.size() - visibleRows)));

        int cy = y;
        for (int i = start; i < strings.size() && cy + rowH <= y + h + 2; i++) {
            boolean cur = (i == cursor);
            if (cur) {
                g.setColor(0x2858A0);
                g.fillRect(x, cy, w, rowH - 1);
            }
            String prefix = "";
            if (listType == MULTIPLE) prefix = isSelected(i) ? "[x] " : "[ ] ";
            else if (listType == EXCLUSIVE) prefix = isSelected(i) ? "(*) " : "( ) ";
            g.setColor(cur ? 0xFFFFFF : 0xD0D8E0);
            int tx = x + 4;
            Image im = images.elementAt(i);
            if (im != null) {
                g.drawImage(im, tx, cy + (rowH - im.getHeight()) / 2, Graphics.TOP | Graphics.LEFT);
                tx += im.getWidth() + 4;
            }
            g.drawString(prefix + strings.elementAt(i), tx, cy + 3, Graphics.TOP | Graphics.LEFT);
            cy += rowH;
        }
    }

    @Override
    public void internalKeyEvent(int keyCode, boolean pressed) {
        if (!pressed) return;
        if (dispatchSoftkey(keyCode)) return;
        if (strings.isEmpty()) return;
        if (keyCode == -1 || keyCode == Canvas.KEY_NUM2) {
            cursor = (cursor + strings.size() - 1) % strings.size();
            MidpRuntime.requestRepaint();
        } else if (keyCode == -2 || keyCode == Canvas.KEY_NUM8) {
            cursor = (cursor + 1) % strings.size();
            MidpRuntime.requestRepaint();
        } else if (keyCode == -5 || keyCode == Canvas.KEY_NUM5) {
            if (listType == MULTIPLE) {
                setSelectedIndex(cursor, !isSelected(cursor));
            } else if (listType == EXCLUSIVE) {
                setSelectedIndex(cursor, true);
            } else if (listType == IMPLICIT && commandListener != null) {
                commandListener.commandAction(selectCommand, this);
            }
        }
    }
}
