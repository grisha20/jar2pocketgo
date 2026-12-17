package javax.microedition.lcdui;

public abstract class Item {
    public static final int PLAIN  = 0;
    public static final int HYPERLINK = 1;
    public static final int BUTTON = 2;

    public static final int LAYOUT_DEFAULT       = 0;
    public static final int LAYOUT_LEFT          = 1;
    public static final int LAYOUT_RIGHT         = 2;
    public static final int LAYOUT_CENTER        = 3;
    public static final int LAYOUT_TOP           = 0x10;
    public static final int LAYOUT_BOTTOM        = 0x20;
    public static final int LAYOUT_VCENTER       = 0x30;
    public static final int LAYOUT_NEWLINE_BEFORE = 0x100;
    public static final int LAYOUT_NEWLINE_AFTER  = 0x200;
    public static final int LAYOUT_SHRINK        = 0x400;
    public static final int LAYOUT_EXPAND        = 0x800;
    public static final int LAYOUT_VSHRINK       = 0x1000;
    public static final int LAYOUT_VEXPAND       = 0x2000;
    public static final int LAYOUT_2             = 0x4000;

    private String label;
    private int layout = LAYOUT_DEFAULT;
    private Command defaultCommand;
    protected Form owner;

    protected Item(String label) { this.label = label; }

    public String getLabel() { return label; }
    public void setLabel(String label) {
        this.label = label;
        invalidate();
    }

    public int getLayout() { return layout; }
    public void setLayout(int layout) { this.layout = layout; }

    public void addCommand(Command cmd) {}
    public void removeCommand(Command cmd) {}
    public void setDefaultCommand(Command cmd) { this.defaultCommand = cmd; }
    public Command getDefaultCommand() { return defaultCommand; }
    public void setItemCommandListener(ItemCommandListener l) {}

    public int getPreferredWidth() { return 200; }
    public int getPreferredHeight() { return 24; }
    public void setPreferredSize(int width, int height) {}

    void internalSetOwner(Form form) { this.owner = form; }

    protected void invalidate() {
        if (owner != null) owner.internalInvalidate();
    }

    protected void notifyStateChanged() {
        if (owner != null) owner.internalNotifyItemChanged(this);
    }

    boolean isInteractive() { return false; }

    int internalMeasureHeight(Font f, int width) {
        int h = f.getHeight() + 4;
        if (label != null && label.length() > 0) h += f.getHeight() + 2;
        return h;
    }

    void internalPaint(Graphics g, int x, int y, int w, boolean focused) {}

    boolean internalKey(int keyCode) { return false; }

    void internalKeyRelease(int keyCode) {}

    void internalKeyRepeat(int keyCode) {}

    void internalShowNotify(boolean shown) {}
}
