package javax.microedition.lcdui;

import jar2pocketgo.MidpRuntime;
import jar2pocketgo.NativeBridge;

public class Alert extends Screen {
    public static final int FOREVER = -2;
    public static final Command DISMISS_COMMAND = new Command("", Command.OK, 0);

    private String text;
    private Image image;
    private AlertType type;
    private Gauge indicator;
    private int timeout = 2000;
    private Display ownerDisplay;
    private Displayable nextDisplayable;
    private int shownAtMs;

    public Alert(String title) {
        this(title, null, null, null);
    }

    public Alert(String title, String alertText, Image alertImage, AlertType alertType) {
        setTitle(title);
        this.text = alertText;
        this.image = alertImage;
        this.type = alertType;
        addCommand(DISMISS_COMMAND);
    }

    public int getDefaultTimeout() { return 2000; }
    public int getTimeout() { return timeout; }
    public void setTimeout(int time) { this.timeout = time; }
    public AlertType getType() { return type; }
    public void setType(AlertType type) { this.type = type; }
    public String getString() { return text; }
    public void setString(String str) { this.text = str; MidpRuntime.requestRepaint(); }
    public Image getImage() { return image; }
    public void setImage(Image img) { this.image = img; MidpRuntime.requestRepaint(); }
    public void setIndicator(Gauge indicator) { this.indicator = indicator; MidpRuntime.requestRepaint(); }
    public Gauge getIndicator() { return indicator; }

    void internalSetNext(Display d, Displayable next) {
        this.ownerDisplay = d;
        this.nextDisplayable = next;
        this.shownAtMs = NativeBridge.cTicksMs();
    }

    private void dismiss() {
        if (commandListener != null) {
            commandListener.commandAction(DISMISS_COMMAND, this);
        } else if (ownerDisplay != null && nextDisplayable != null) {
            ownerDisplay.setCurrent(nextDisplayable);
        }
    }

    @Override
    protected void paintScreen(Graphics g, int x, int y, int w, int h) {
        if (timeout != FOREVER && ownerDisplay != null && nextDisplayable != null) {
            if (NativeBridge.cTicksMs() - shownAtMs >= timeout) {
                ownerDisplay.setCurrent(nextDisplayable);
                return;
            }
        }
        int cy = y + 4;
        if (image != null) {
            g.drawImage(image, x + w / 2, cy, Graphics.TOP | Graphics.HCENTER);
            cy += image.getHeight() + 6;
        }
        if (text != null) {
            g.setColor(0xF0F4F8);
            g.drawString(text, x + 4, cy, Graphics.TOP | Graphics.LEFT);
            cy += Font.getDefaultFont().getHeight() + 6;
        }
        if (indicator != null) {
            indicator.internalPaint(g, x + 4, cy, w - 8, false);
        }
    }

    @Override
    public void internalKeyEvent(int keyCode, boolean pressed) {
        if (!pressed) return;
        if (dispatchSoftkey(keyCode)) return;
        if (keyCode == -5 || keyCode == Canvas.KEY_NUM5 || keyCode == -6 || keyCode == -7) {
            dismiss();
        }
    }
}
