package jar2pocketgo;

public abstract class MidpTimerTask implements Runnable {
    volatile boolean cancelled;
    long scheduledTime;

    protected MidpTimerTask() {}

    public abstract void run();

    public boolean cancel() {
        boolean wasActive = !cancelled;
        cancelled = true;
        return wasActive;
    }

    public long scheduledExecutionTime() {
        return scheduledTime;
    }
}
