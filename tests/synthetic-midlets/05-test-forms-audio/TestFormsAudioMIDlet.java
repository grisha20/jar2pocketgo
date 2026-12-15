import javax.microedition.lcdui.*;
import javax.microedition.media.*;
import javax.microedition.midlet.MIDlet;
import java.io.InputStream;

public class TestFormsAudioMIDlet extends MIDlet implements CommandListener {
    private final Command cmdOk = new Command("Выбор", Command.OK, 1);
    private final Command cmdBack = new Command("Назад", Command.BACK, 2);

    @Override protected void startApp() {
        Form form = new Form("Настройки / Audio");
        form.append(new StringItem("Статус:", "WAV + MIDI + Формы"));
        form.append(new Gauge("Громкость", true, 100, 75));
        form.append(new TextField("Имя игрока", "Hero", 16, TextField.ANY));
        ChoiceGroup cg = new ChoiceGroup("Режим", Choice.EXCLUSIVE,
                                         new String[] { "Быстро", "Точно" }, null);
        form.append(cg);
        form.addCommand(cmdOk);
        form.addCommand(cmdBack);
        form.setCommandListener(this);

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
        } catch (Exception e) {
            throw new RuntimeException(e.getMessage());
        }

        Display.getDisplay(this).setCurrent(form);
    }

    @Override public void commandAction(Command c, Displayable d) {}
    @Override protected void pauseApp() {}
    @Override protected void destroyApp(boolean u) {}
}
