import com.mascotcapsule.micro3d.v3.*;
import javax.microedition.lcdui.*;
import javax.microedition.midlet.*;

public class TestMascotMIDlet extends MIDlet {
    protected void startApp() {
        Display.getDisplay(this).setCurrent(new MascotCanvas());
    }
    protected void pauseApp() {}
    protected void destroyApp(boolean u) {}

    static class MascotCanvas extends Canvas {
        private final Graphics3D g3d = new Graphics3D();
        private final FigureLayout layout = new FigureLayout();
        private final AffineTrans view = new AffineTrans();
        private final AffineTrans rotY = new AffineTrans();
        private final Effect3D effect = new Effect3D();
        private int tick = 0;

        MascotCanvas() {
            setFullScreenMode(true);
            layout.setPerspective(1, 200, 650);
            effect.setLight(new Light(new Vector3D(1200, 2400, 3200), 3600, 1400));
        }

        protected void paint(Graphics g) {
            tick++;
            g.setColor(0x18122B);
            g.fillRect(0, 0, getWidth(), getHeight());

            view.setViewTrans(
                new Vector3D(0, 6, 32),
                new Vector3D(0, 0, 0),
                new Vector3D(0, 4096, 0)
            );
            rotY.setRotationY(tick * 80);
            view.mul(rotY);
            layout.setAffineTrans(view);

            int[] verts = {
                 0,  10,   0,  -9, -7,  9,   9, -7,  9,
                 0,  10,   0,   9, -7,  9,   9, -7, -9,
                 0,  10,   0,   9, -7, -9,  -9, -7, -9,
                 0,  10,   0,  -9, -7, -9,  -9, -7,  9
            };
            int[] cols = {
                0xFF5533, 0x33DD77, 0x3399FF, 0xFFEE44
            };

            g3d.bind(g);
            g3d.renderPrimitives(
                null, 0, 0, layout, effect,
                Graphics3D.PRIMITIVE_TRIANGLES | Graphics3D.PDATA_COLOR_PER_FACE,
                4, verts, null, null, cols
            );
            g3d.flush();
            g3d.release(g);

            g.setColor(0xFFFFFF);
            g.drawString("MASCOT CAPSULE v3", getWidth() / 2, 18, Graphics.HCENTER | Graphics.TOP);
            g.setColor(0xAADDFF);
            g.drawString("renderPrimitives: OK", getWidth() / 2, getHeight() - 18, Graphics.HCENTER | Graphics.BOTTOM);
            repaint();
        }
    }
}
