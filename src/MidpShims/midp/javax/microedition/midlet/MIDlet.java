package javax.microedition.midlet;

import jar2pocketgo.MidpRuntime;

public abstract class MIDlet {
    protected MIDlet() {}

    protected abstract void startApp() throws MIDletStateChangeException;
    protected abstract void pauseApp();
    protected abstract void destroyApp(boolean unconditional) throws MIDletStateChangeException;

    public final void internalStartApp() throws MIDletStateChangeException {
        startApp();
    }

    public final void internalPauseApp() {
        pauseApp();
    }

    public final void internalDestroyApp(boolean unconditional) throws MIDletStateChangeException {
        destroyApp(unconditional);
    }

    public final void notifyDestroyed() {
        MidpRuntime.notifyDestroyed();
    }

    public final void notifyPaused() {
        /* Safe no-op on single-app handheld */
    }

    public final void resumeRequest() {
    }

    public final String getAppProperty(String key) {
        return MidpRuntime.getAppProperty(key);
    }

    public final boolean platformRequest(String URL) {
        return false;
    }

    public final int checkPermission(String permission) {
        return 1;
    }
}
