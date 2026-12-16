import jar2pocketgo.NativeBridge;
import javax.microedition.lcdui.*;
import javax.microedition.lcdui.game.GameCanvas;
import javax.microedition.midlet.MIDlet;

public class TestThreadsMIDlet extends MIDlet {
    private static final class ThreadCanvas extends GameCanvas implements Runnable {
        private volatile int workerA = 0;
        private volatile int workerB = 0;
        private volatile int keySeen = 0;
        private volatile boolean busyKeyDelivered = false;
        private volatile boolean active = true;

        ThreadCanvas() {
            super(false);
        }

        @Override
        protected void keyPressed(int keyCode) {
            busyKeyDelivered = true;
        }

        void startWorkers() {
            Thread t1 = new Thread(new Runnable() {
                public void run() {
                    while (active) {
                        byte[] churn = new byte[4096];
                        churn[0] = (byte) workerA;
                        workerA++;
                        try { Thread.sleep(10); } catch (InterruptedException ignored) {}
                    }
                }
            });
            Thread t2 = new Thread(new Runnable() {
                public void run() {
                    while (active) {
                        String s = "GC_" + workerB + "_alloc";
                        if (s.length() > 0) workerB++;
                        try { Thread.sleep(12); } catch (InterruptedException ignored) {}
                    }
                }
            });
            t1.start();
            t2.start();
            new Thread(this).start();
        }

        public void run() {
            NativeBridge.cInputInjectPhys(4, 1); // Inject physical A press
            long deadline = System.currentTimeMillis() + 250L;
            while (!busyKeyDelivered && System.currentTimeMillis() < deadline) {
                /* Spin purely on System.currentTimeMillis() without sleep/yield */
            }
            if (!busyKeyDelivered) {
                throw new RuntimeException("Busy-wait System.currentTimeMillis() starved input pump!");
            }
            Graphics g = getGraphics();
            for (int f = 0; f < 30 && active; f++) {
                int ks = getKeyStates();
                if ((ks & FIRE_PRESSED) != 0) keySeen++;

                g.setColor(0x102018);
                g.fillRect(0, 0, getWidth(), getHeight());
                g.setColor(0x40FF90);
                g.drawString("THREADS + GC TEST", 12, 24, Graphics.TOP | Graphics.LEFT);
                g.setColor(0xFFFFFF);
                g.drawString("Worker A: " + workerA, 12, 56, Graphics.TOP | Graphics.LEFT);
                g.drawString("Worker B: " + workerB, 12, 80, Graphics.TOP | Graphics.LEFT);
                g.drawString("Key FIRE hits: " + keySeen, 12, 104, Graphics.TOP | Graphics.LEFT);
                g.setColor((workerA > 0 && workerB > 0 && keySeen > 0) ? 0x00FF80 : 0xFF8000);
                g.fillRect(12, 136, 180, 24);
                g.setColor(0x000000);
                g.drawString((workerA > 0 && workerB > 0 && keySeen > 0) ? "PASS: GC + INPUT" : "RUNNING...",
                             18, 142, Graphics.TOP | Graphics.LEFT);
                flushGraphics();
                try { Thread.sleep(16); } catch (InterruptedException ignored) {}
            }
        }
    }

    private ThreadCanvas canvas;

    @Override protected void startApp() {
        canvas = new ThreadCanvas();
        Display.getDisplay(this).setCurrent(canvas);
        canvas.startWorkers();
    }
    @Override protected void pauseApp() {}
    @Override protected void destroyApp(boolean u) { if (canvas != null) canvas.active = false; }
}
