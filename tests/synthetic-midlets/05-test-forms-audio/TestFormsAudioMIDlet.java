import com.nokia.mid.sound.Sound;
import com.nokia.mid.sound.SoundListener;
import javax.microedition.io.ContentConnection;
import javax.microedition.io.HttpConnection;
import javax.microedition.lcdui.*;
import javax.microedition.media.*;
import javax.microedition.midlet.MIDlet;
import java.io.InputStream;

public class TestFormsAudioMIDlet extends MIDlet implements CommandListener {
    private final Command cmdOk = new Command("Выбор", Command.OK, 1);
    private final Command cmdBack = new Command("Назад", Command.BACK, 2);

    private static final class BenchBarItem extends CustomItem {
        BenchBarItem() {
            super("Custom");
        }
        @Override protected int getMinContentWidth() { return 64; }
        @Override protected int getMinContentHeight() { return 14; }
        @Override protected int getPrefContentWidth(int height) { return 120; }
        @Override protected int getPrefContentHeight(int width) { return 14; }
        @Override protected void paint(Graphics g, int w, int h) {
            g.setColor(0x3060A0);
            g.fillRect(0, 0, w, h);
            g.setColor(0xFFE080);
            g.drawRect(0, 0, w - 1, h - 1);
        }
    }

    @Override protected void startApp() {
        ContentConnection cc = (HttpConnection) null;
        if (cc != null) {
            cc.getLength();
        }
        HttpConnection hc = null;
        if (hc != null) {
            try {
                hc.getHeaderField(0);
                hc.getHeaderFieldKey(0);
                hc.getResponseMessage();
            } catch (Exception ignored) {}
        }
        Form form = new Form("Настройки / Audio");
        form.append(new StringItem("Статус:", "WAV + MIDI\nФормы OK"));
        form.append(new Gauge("Громкость", true, 100, 75));
        form.append(new TextField("Имя игрока", "Hero", 16, TextField.ANY));
        ChoiceGroup cg = new ChoiceGroup("Режим", Choice.EXCLUSIVE,
                                         new String[] { "Быстро", "Точно" }, null);
        form.append(cg);
        BenchBarItem custom = new BenchBarItem();
        custom.setItemCommandListener(new ItemCommandListener() {
            @Override public void commandAction(Command c, Item item) {}
        });
        form.append(custom);
        form.addCommand(cmdOk);
        form.addCommand(cmdBack);
        form.setCommandListener(this);

        /* Verify integer/long divide-by-zero throws catchable ArithmeticException inside try/catch */
        int zeroDiv = form.size() - form.size();
        boolean caughtDivZero = false;
        try {
            int r = (1000 / zeroDiv);
            if (r == -1) System.out.println("never");
        } catch (ArithmeticException ae) {
            caughtDivZero = true;
        }
        if (!caughtDivZero) {
            throw new RuntimeException("Expected ArithmeticException on int / 0");
        }
        boolean caughtLdivZero = false;
        long lzero = (long) (form.size() - form.size());
        try {
            long rl = (10000L / lzero);
            if (rl == -1L) System.out.println("never");
        } catch (ArithmeticException ae) {
            caughtLdivZero = true;
        }
        if (!caughtLdivZero) {
            throw new RuntimeException("Expected ArithmeticException on long / 0");
        }

        try {
            Manager.playTone(69, 40, 60);
            InputStream wav = getClass().getResourceAsStream("/beep.wav");
            if (wav != null) {
                final int[] counts = new int[2];
                Player pw = Manager.createPlayer(wav, "audio/x-wav");
                pw.addPlayerListener(new PlayerListener() {
                    @Override
                    public void playerUpdate(Player p, String event, Object eventData) {
                        if (PlayerListener.STARTED.equals(event)) {
                            counts[0]++;
                        } else if (PlayerListener.STOPPED.equals(event)) {
                            counts[1]++;
                            try {
                                p.stop();
                            } catch (Exception ignored) {}
                        } else if (PlayerListener.CLOSED.equals(event)) {
                            p.removePlayerListener(this);
                        }
                    }
                });
                pw.realize();
                pw.prefetch();
                pw.start();
                pw.start();
                pw.stop();
                pw.stop();
                pw.deallocate();
                pw.close();
                if (counts[0] != 1 || counts[1] != 1) {
                    throw new RuntimeException("Unexpected PlayerListener counts: started=" + counts[0] + ", stopped=" + counts[1]);
                }
            }
            InputStream mid = getClass().getResourceAsStream("/tune.mid");
            if (mid != null) {
                Player pm = Manager.createPlayer(mid, "audio/midi");
                pm.realize();
                pm.prefetch();
                pm.start();
                pm.stop();
                pm.close();
            }
            /* Nokia OTT FORMAT_TONE + freq Sound test */
            byte[] ottSample = new byte[] {
                0x02, 0x4A, 0x3A, 0x40, 0x04, 0x00, 0x15, 0x24,
                (byte) 0xC4, 0x11, (byte) 0xA2, (byte) 0x89, (byte) 0xD1, 0x25, (byte) 0xA8, (byte) 0x83, 0x54, 0x00
            };
            final int[] nokiaEvents = new int[2];
            Sound ns = new Sound(ottSample, Sound.FORMAT_TONE);
            ns.setSoundListener(new SoundListener() {
                @Override
                public void soundStateChanged(Sound s, int event) {
                    if (event == Sound.SOUND_PLAYING) nokiaEvents[0]++;
                    else if (event == Sound.SOUND_STOPPED) nokiaEvents[1]++;
                }
            });
            if (ns.getState() != Sound.SOUND_STOPPED) {
                throw new RuntimeException("Expected Nokia OTT Sound_STOPPED, got " + ns.getState());
            }
            ns.play(1);
            if (ns.getState() != Sound.SOUND_PLAYING) {
                throw new RuntimeException("Expected Nokia OTT Sound_PLAYING, got " + ns.getState());
            }
            ns.stop();
            ns.release();
            if (nokiaEvents[0] != 1 || nokiaEvents[1] != 1) {
                throw new RuntimeException("Unexpected Nokia Sound events: " + nokiaEvents[0] + "/" + nokiaEvents[1]);
            }
            Sound freqTone = new Sound(440, 120);
            if (freqTone.getState() != Sound.SOUND_STOPPED) {
                throw new RuntimeException("Expected freq Sound_STOPPED, got " + freqTone.getState());
            }
            freqTone.play(1);
            freqTone.stop();
            freqTone.release();
        } catch (Exception e) {
            throw new RuntimeException(e.getMessage());
        }

        Display.getDisplay(this).setCurrent(form);
    }

    @Override public void commandAction(Command c, Displayable d) {}
    @Override protected void pauseApp() {}
    @Override protected void destroyApp(boolean u) {}
}
