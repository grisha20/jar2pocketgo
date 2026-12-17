import javax.microedition.lcdui.*;
import javax.microedition.lcdui.game.Sprite;
import javax.microedition.lcdui.game.TiledLayer;
import javax.microedition.midlet.MIDlet;

public class TestGfxMIDlet extends MIDlet {
    private static final String C1_CTRL_SAMPLE = "\u0010\u008aQOH\u0083\u009f";

    private static final class GfxCanvas extends Canvas {
        private Image spriteImg;
        private TiledLayer tiles;

        GfxCanvas() {
            int sum = 0;
            for (int i = 0; i < C1_CTRL_SAMPLE.length(); i++) {
                sum += C1_CTRL_SAMPLE.charAt(i);
            }
            int expectedSum = 0x0010 + 0x008a + 'Q' + 'O' + 'H' + 0x0083 + 0x009f;
            if (C1_CTRL_SAMPLE.length() != 7 || C1_CTRL_SAMPLE.charAt(1) != 0x008a || sum != expectedSum) {
                throw new RuntimeException("C1 control string mismatch: " + C1_CTRL_SAMPLE);
            }
            try {
                spriteImg = Image.createImage("/sprite.png");
                Image tileImg = Image.createImage("/tiles.png");
                tiles = new TiledLayer(6, 2, tileImg, 16, 16);
                tiles.fillCells(0, 0, 6, 1, 1);
                tiles.fillCells(0, 1, 6, 1, 2);
                tiles.setPosition(12, 240);
            } catch (Exception e) {
                throw new RuntimeException(e.getMessage());
            }
        }

        @Override
        protected void paint(Graphics g) {
            int w = getWidth();
            int h = getHeight();
            g.setColor(0x121824);
            g.fillRect(0, 0, w, h);

            g.setColor(0x304060);
            g.drawRect(2, 2, w - 5, h - 5);

            g.setColor(0xFF4060);
            g.fillTriangle(20, 44, 56, 20, 72, 62);
            g.setColor(0x40D080);
            g.fillRoundRect(84, 20, 56, 40, 14, 14);
            g.setColor(0xFFE040);
            g.fillArc(152, 20, 48, 44, 30, 300);

            g.setStrokeStyle(Graphics.DOTTED);
            g.setColor(0x80C0FF);
            g.drawLine(12, 74, w - 12, 74);
            g.setStrokeStyle(Graphics.SOLID);

            if (spriteImg != null) {
                g.drawImage(spriteImg, 36, 110, Graphics.HCENTER | Graphics.VCENTER);
                g.drawRegion(spriteImg, 0, 0, 32, 32, Sprite.TRANS_ROT90,
                             92, 110, Graphics.HCENTER | Graphics.VCENTER);
                g.drawRegion(spriteImg, 0, 0, 32, 32, Sprite.TRANS_MIRROR,
                             148, 110, Graphics.HCENTER | Graphics.VCENTER);
            }

            if (tiles != null) tiles.paint(g);

            g.setFont(Font.getFont(Font.FACE_SYSTEM, Font.STYLE_PLAIN, Font.SIZE_LARGE));
            g.setColor(0xFFFFFF);
            g.drawString("Привет PocketGo!", w / 2, 150, Graphics.TOP | Graphics.HCENTER);

            g.setFont(Font.getFont(Font.FACE_SYSTEM, Font.STYLE_PLAIN, Font.SIZE_MEDIUM));
            g.setColor(0x80F0A0);
            g.drawString("Графика + PNG + Кириллица", w / 2, 174, Graphics.TOP | Graphics.HCENTER);

            g.setFont(Font.getFont(Font.FACE_SYSTEM, Font.STYLE_PLAIN, Font.SIZE_SMALL));
            g.setColor(0xB0C8E0);
            g.drawString("Small 6x8: АБВГДЕЁЖЗ 01234", 12, 204, Graphics.TOP | Graphics.LEFT);
        }
    }

    @Override protected void startApp() {
        Display.getDisplay(this).setCurrent(new GfxCanvas());
    }
    @Override protected void pauseApp() {}
    @Override protected void destroyApp(boolean unconditional) {}
}
