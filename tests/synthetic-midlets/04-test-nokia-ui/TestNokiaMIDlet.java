import com.nokia.mid.ui.*;
import com.nokia.mid.sound.Sound;
import com.samsung.util.Vibration;
import com.siemens.mp.game.Light;
import com.motorola.multimedia.Lighting;
import javax.microedition.lcdui.*;
import javax.microedition.midlet.MIDlet;

public class TestNokiaMIDlet extends MIDlet {
    private static final class NokiaCanvas extends FullCanvas {
        private final short[] argb4444 = new short[16 * 16];

        NokiaCanvas() {
            for (int y = 0; y < 16; y++) {
                for (int x = 0; x < 16; x++) {
                    boolean border = x == 0 || y == 0 || x == 15 || y == 15;
                    argb4444[y * 16 + x] = border ? (short) 0xFFFF : (short) (0xF000 | (x << 8) | (y << 4) | 0x4);
                }
            }
            DeviceControl.setLights(0, 100);
            Vibration.stop();
            Light.setLightOn();
            Lighting.backlightOn();
            new Sound(440, 20).release();
        }

        @Override protected void paint(Graphics g) {
            g.setColor(0x1C1810);
            g.fillRect(0, 0, getWidth(), getHeight());

            DirectGraphics dg = DirectUtils.getDirectGraphics(g);
            int[] xs = { 40, 120, 100, 60 };
            int[] ys = { 40, 50, 120, 110 };
            dg.fillPolygon(xs, 0, ys, 0, 4, 0xC0FF6020);
            dg.drawPolygon(xs, 0, ys, 0, 4, 0xFFFFFFFF);

            dg.drawPixels(argb4444, true, 0, 16, 150, 50, 16, 16, 0, DirectGraphics.TYPE_USHORT_4444_ARGB);
            dg.drawPixels(argb4444, true, 0, 16, 180, 50, 16, 16,
                          DirectGraphics.ROTATE_90 | DirectGraphics.FLIP_HORIZONTAL,
                          DirectGraphics.TYPE_USHORT_4444_ARGB);

            g.setColor(0xFFE080);
            g.drawString("NOKIA UI + VENDORS OK", 12, 160, Graphics.TOP | Graphics.LEFT);
        }
    }

    @Override protected void startApp() {
        Display.getDisplay(this).setCurrent(new NokiaCanvas());
    }
    @Override protected void pauseApp() {}
    @Override protected void destroyApp(boolean u) {}
}
