package jar2pocketgo;

import java.util.Date;

public class MidpTimer {
    private volatile boolean cancelled;

    public MidpTimer() {}
    public MidpTimer(boolean isDaemon) {}
    public MidpTimer(String name) {}
    public MidpTimer(String name, boolean isDaemon) {}

    public void cancel() {
        cancelled = true;
    }

    public int purge() {
        return 0;
    }

    public void schedule(MidpTimerTask task, long delay) {
        scheduleInternal(task, delay, 0L);
    }

    public void schedule(MidpTimerTask task, Date time) {
        long delay = (time != null) ? (time.getTime() - System.currentTimeMillis()) : 0L;
        scheduleInternal(task, delay < 0L ? 0L : delay, 0L);
    }

    public void schedule(MidpTimerTask task, long delay, long period) {
        if (period <= 0L) throw new IllegalArgumentException();
        scheduleInternal(task, delay, period);
    }

    public void schedule(MidpTimerTask task, Date firstTime, long period) {
        if (period <= 0L) throw new IllegalArgumentException();
        long delay = (firstTime != null) ? (firstTime.getTime() - System.currentTimeMillis()) : 0L;
        scheduleInternal(task, delay < 0L ? 0L : delay, period);
    }

    public void scheduleAtFixedRate(MidpTimerTask task, long delay, long period) {
        if (period <= 0L) throw new IllegalArgumentException();
        scheduleInternal(task, delay, period);
    }

    public void scheduleAtFixedRate(MidpTimerTask task, Date firstTime, long period) {
        if (period <= 0L) throw new IllegalArgumentException();
        long delay = (firstTime != null) ? (firstTime.getTime() - System.currentTimeMillis()) : 0L;
        scheduleInternal(task, delay < 0L ? 0L : delay, period);
    }

    private void scheduleInternal(final MidpTimerTask task, final long delay, final long period) {
        if (task == null) throw new NullPointerException();
        if (delay < 0L) throw new IllegalArgumentException();
        if (cancelled) throw new IllegalStateException();
        Thread t = new Thread(new Runnable() {
            public void run() {
                try {
                    if (delay > 0L) Thread.sleep(delay);
                    while (!cancelled && !task.cancelled) {
                        task.scheduledTime = System.currentTimeMillis();
                        try {
                            task.run();
                        } catch (Throwable ignored) {}
                        if (period <= 0L) break;
                        Thread.sleep(period);
                    }
                } catch (InterruptedException ignored) {}
            }
        });
        t.start();
    }
}
