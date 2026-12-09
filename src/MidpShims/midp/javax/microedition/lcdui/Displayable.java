package javax.microedition.lcdui;

import jar2pocketgo.MidpRuntime;
import jar2pocketgo.NativeBridge;
import java.util.Vector;

public abstract class Displayable {
    private String title;
    private Ticker ticker;
    private boolean shown;
    protected final Vector<Command> commands = new Vector<Command>();
    protected CommandListener commandListener;

    public String getTitle() { return title; }
    public void setTitle(String s) {
        this.title = s;
        MidpRuntime.requestRepaint();
    }

    public Ticker getTicker() { return ticker; }
    public void setTicker(Ticker ticker) {
        this.ticker = ticker;
        MidpRuntime.requestRepaint();
    }

    public boolean isShown() { return shown; }

    public void addCommand(Command cmd) {
        if (cmd != null && !commands.contains(cmd)) {
            commands.addElement(cmd);
            MidpRuntime.requestRepaint();
        }
    }

    public void removeCommand(Command cmd) {
        if (cmd != null) {
            commands.removeElement(cmd);
            MidpRuntime.requestRepaint();
        }
    }

    public void setCommandListener(CommandListener l) {
        this.commandListener = l;
    }

    public int getWidth() {
        int w = NativeBridge.cVirtWidth();
        return w > 0 ? w : 240;
    }

    public int getHeight() {
        int h = NativeBridge.cVirtHeight();
        return h > 0 ? h : 320;
    }

    protected void sizeChanged(int w, int h) {}

    public void internalShowNotify(boolean s) {
        this.shown = s;
    }

    public void internalRender() {}

    public void internalKeyEvent(int keyCode, boolean pressed) {}

    public void internalKeyRepeated(int keyCode) {}

    protected Command findLeftCommand() {
        Command best = null;
        for (int i = 0; i < commands.size(); i++) {
            Command c = commands.elementAt(i);
            int t = c.getCommandType();
            if (t == Command.OK || t == Command.SCREEN || t == Command.ITEM) {
                if (best == null || c.getPriority() < best.getPriority()) best = c;
            }
        }
        if (best == null && !commands.isEmpty()) best = commands.elementAt(0);
        return best;
    }

    protected Command findRightCommand() {
        Command best = null;
        for (int i = 0; i < commands.size(); i++) {
            Command c = commands.elementAt(i);
            int t = c.getCommandType();
            if (t == Command.BACK || t == Command.CANCEL || t == Command.EXIT || t == Command.STOP) {
                if (best == null || c.getPriority() < best.getPriority()) best = c;
            }
        }
        if (best == null && commands.size() > 1) best = commands.elementAt(1);
        return best;
    }

    protected boolean dispatchSoftkey(int keyCode) {
        if (commandListener == null || commands.isEmpty()) return false;
        if (keyCode == -6 || keyCode == -21) {
            Command c = findLeftCommand();
            if (c != null) { commandListener.commandAction(c, this); return true; }
        } else if (keyCode == -7 || keyCode == -22) {
            Command c = findRightCommand();
            if (c != null) { commandListener.commandAction(c, this); return true; }
        }
        return false;
    }
}
