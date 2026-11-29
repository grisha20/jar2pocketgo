package pkg;

import javax.microedition.lcdui.*;
import javax.microedition.midlet.MIDlet;
import javax.microedition.rms.*;
import java.io.InputStream;

public class TestRmsPakMIDlet extends MIDlet {
    private boolean pakAbsOk = false;
    private boolean pakRelOk = false;
    private boolean rmsOk = false;

    private static final class StatusCanvas extends Canvas {
        final boolean a, b, c;
        StatusCanvas(boolean a, boolean b, boolean c) { this.a = a; this.b = b; this.c = c; }
        @Override protected void paint(Graphics g) {
            g.setColor(0x181428);
            g.fillRect(0, 0, getWidth(), getHeight());
            g.setColor(0xFFFFFF);
            g.drawString("PAK0 + RMS0 TEST", 12, 24, Graphics.TOP | Graphics.LEFT);
            g.setColor(a ? 0x40FF80 : 0xFF4040);
            g.drawString("PAK abs (/data.bin): " + (a ? "OK" : "FAIL"), 12, 56, Graphics.TOP | Graphics.LEFT);
            g.setColor(b ? 0x40FF80 : 0xFF4040);
            g.drawString("PAK rel (rel.txt): " + (b ? "OK" : "FAIL"), 12, 80, Graphics.TOP | Graphics.LEFT);
            g.setColor(c ? 0x40FF80 : 0xFF4040);
            g.drawString("RMS roundtrip: " + (c ? "OK" : "FAIL"), 12, 104, Graphics.TOP | Graphics.LEFT);
        }
    }

    @Override protected void startApp() {
        try {
            InputStream s1 = TestRmsPakMIDlet.class.getResourceAsStream("/data.bin");
            if (s1 != null) {
                byte[] buf = new byte[32];
                int n = s1.read(buf);
                pakAbsOk = (n == 22 && buf[0] == 'P' && buf[19] == '4' && (buf[21] & 0xFF) == 0xFF);
                s1.close();
            }
            InputStream s2 = getClass().getResourceAsStream("rel.txt");
            if (s2 != null) {
                byte[] buf = new byte[32];
                int n = s2.read(buf);
                String txt = new String(buf, 0, n, "UTF-8");
                pakRelOk = "Привет PAK!".equals(txt);
                s2.close();
            }

            RecordStore.deleteRecordStore("test_save");
            RecordStore rs = RecordStore.openRecordStore("test_save", true);
            byte[] payload = new byte[] { 10, 20, 30, 42 };
            int id1 = rs.addRecord(payload, 0, payload.length);
            byte[] payload2 = new byte[] { 99, 88 };
            rs.setRecord(id1, payload2, 0, payload2.length);
            rs.closeRecordStore();

            RecordStore rs2 = RecordStore.openRecordStore("test_save", false);
            byte[] loaded = rs2.getRecord(id1);
            rmsOk = (rs2.getNumRecords() == 1 && loaded.length == 2 && loaded[0] == 99 && loaded[1] == 88);
            rs2.closeRecordStore();
        } catch (Exception e) {
            e.printStackTrace();
        }

        if (!pakAbsOk || !pakRelOk || !rmsOk) {
            throw new RuntimeException("PAK/RMS assertion failed: abs=" + pakAbsOk + " rel=" + pakRelOk + " rms=" + rmsOk);
        }
        Display.getDisplay(this).setCurrent(new StatusCanvas(pakAbsOk, pakRelOk, rmsOk));
    }
    @Override protected void pauseApp() {}
    @Override protected void destroyApp(boolean u) {}
}
