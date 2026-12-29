import javax.microedition.lcdui.*;
import javax.microedition.m3g.*;
import javax.microedition.midlet.*;

public class TestM3gMIDlet extends MIDlet implements Runnable {
    private M3gCanvas canvas;
    private volatile boolean running;

    protected void startApp() {
        if (canvas == null) {
            canvas = new M3gCanvas();
            Display.getDisplay(this).setCurrent(canvas);
            running = true;
            new Thread(this).start();
        }
    }

    protected void pauseApp() { running = false; }
    protected void destroyApp(boolean u) { running = false; }

    public void run() {
        while (running) {
            canvas.step();
            canvas.repaint();
            try { Thread.sleep(16); } catch (InterruptedException ignored) {}
        }
    }

    static class M3gCanvas extends Canvas {
        private final Graphics3D g3d = Graphics3D.getInstance();
        private final World world = new World();
        private final Mesh cubeMesh;
        private final Mesh pyramidMesh;
        private int frame = 0;

        M3gCanvas() {
            setFullScreenMode(true);

            Background bg = new Background();
            bg.setColor(0xFF0E162B);
            world.setBackground(bg);

            Camera cam = new Camera();
            cam.setPerspective(55.0f, 240.0f / 320.0f, 0.5f, 40.0f);
            float[] projParams = new float[4];
            if (cam.getProjection(projParams) != Camera.PERSPECTIVE || projParams[0] != 55.0f || projParams[3] != 40.0f) {
                throw new RuntimeException("Camera.getProjection(float[]) mismatch");
            }
            cam.setTranslation(0.0f, 0.25f, 4.2f);
            world.addChild(cam);
            world.setActiveCamera(cam);

            Light amb = new Light();
            amb.setMode(Light.AMBIENT);
            amb.setColor(0x00505868);
            world.addChild(amb);

            Light dir = new Light();
            dir.setMode(Light.DIRECTIONAL);
            dir.setColor(0x00FFFFFF);
            dir.setOrientation(35.0f, -0.6f, 0.8f, 0.0f);
            world.addChild(dir);

            cubeMesh = buildTexturedCube();
            world.addChild(cubeMesh);

            pyramidMesh = buildColoredPyramid();
            pyramidMesh.setTranslation(0.85f, -0.35f, -0.45f);
            world.addChild(pyramidMesh);
        }

        void step() {
            frame++;
            float a = 25.0f + frame * 6.0f;
            cubeMesh.setOrientation(a, 0.45f, 1.0f, 0.2f);
            cubeMesh.setTranslation(-0.25f, 0.10f, 0.2f);
            pyramidMesh.setOrientation(-a * 1.3f, 0.2f, 1.0f, 0.1f);
        }

        protected void paint(Graphics g) {
            g3d.bindTarget(g, true, 0);
            g3d.render(world);
            g3d.releaseTarget();

            g.setColor(0xFFFFFF);
            g.setFont(Font.getFont(Font.FACE_SYSTEM, Font.STYLE_BOLD, Font.SIZE_MEDIUM));
            g.drawString("M3G 3D + Z-BUFFER", getWidth() / 2, 18, Graphics.HCENTER | Graphics.TOP);
            g.setColor(0x88DDFF);
            g.setFont(Font.getFont(Font.FACE_SYSTEM, Font.STYLE_PLAIN, Font.SIZE_SMALL));
            g.drawString("Frame: " + frame + " (Cube+Pyramid)", getWidth() / 2, getHeight() - 18, Graphics.HCENTER | Graphics.BOTTOM);
        }

        private static Mesh buildTexturedCube() {
            final short S = 100; /* * 0.01f = +/-1.0f */
            short[] pos = {
                -S,  S,  S,  -S, -S,  S,   S,  S,  S,   S, -S,  S, /* +Z front */
                 S,  S, -S,   S, -S, -S,  -S,  S, -S,  -S, -S, -S, /* -Z back */
                 S,  S,  S,   S, -S,  S,   S,  S, -S,   S, -S, -S, /* +X right */
                -S,  S, -S,  -S, -S, -S,  -S,  S,  S,  -S, -S,  S, /* -X left */
                -S,  S, -S,  -S,  S,  S,   S,  S, -S,   S,  S,  S, /* +Y top */
                -S, -S,  S,  -S, -S, -S,   S, -S,  S,   S, -S, -S  /* -Y bottom */
            };
            byte[] nrm = {
                 0,    0,  127,   0,    0,  127,   0,    0,  127,   0,    0,  127,
                 0,    0, -127,   0,    0, -127,   0,    0, -127,   0,    0, -127,
                 127,  0,    0,   127,  0,    0,   127,  0,    0,   127,  0,    0,
                -127,  0,    0,  -127,  0,    0,  -127,  0,    0,  -127,  0,    0,
                 0,  127,    0,   0,  127,    0,   0,  127,    0,   0,  127,    0,
                 0, -127,    0,   0, -127,    0,   0, -127,    0,   0, -127,    0
            };
            byte[] uv = {
                0, 0,  0, 1,  1, 0,  1, 1,
                0, 0,  0, 1,  1, 0,  1, 1,
                0, 0,  0, 1,  1, 0,  1, 1,
                0, 0,  0, 1,  1, 0,  1, 1,
                0, 0,  0, 1,  1, 0,  1, 1,
                0, 0,  0, 1,  1, 0,  1, 1
            };

            VertexArray vaPos = new VertexArray(24, 3, 2);
            vaPos.set(0, 24, pos);
            VertexArray vaNrm = new VertexArray(24, 3, 1);
            vaNrm.set(0, 24, nrm);
            VertexArray vaUv = new VertexArray(24, 2, 1);
            vaUv.set(0, 24, uv);

            VertexBuffer vb = new VertexBuffer();
            vb.setPositions(vaPos, 0.0085f, null);
            vb.setNormals(vaNrm);
            vb.setTexCoords(0, vaUv, 1.0f, null);

            TriangleStripArray tsa = new TriangleStripArray(0, new int[] { 4, 4, 4, 4, 4, 4 });

            /* 32x32 procedural checkerboard + gold trim texture */
            byte[] pix = new byte[32 * 32 * 3];
            for (int y = 0; y < 32; y++) {
                for (int x = 0; x < 32; x++) {
                    int i = (y * 32 + x) * 3;
                    boolean border = (x < 2 || x >= 30 || y < 2 || y >= 30);
                    boolean check = (((x >> 2) ^ (y >> 2)) & 1) == 0;
                    if (border) {
                        pix[i] = (byte) 245; pix[i + 1] = (byte) 190; pix[i + 2] = (byte) 45;
                    } else if (check) {
                        pix[i] = (byte) 55;  pix[i + 1] = (byte) 180; pix[i + 2] = (byte) 255;
                    } else {
                        pix[i] = (byte) 30;  pix[i + 1] = (byte) 75;  pix[i + 2] = (byte) 150;
                    }
                }
            }
            Texture2D tex = new Texture2D(new Image2D(Image2D.RGB, 32, 32, pix));
            tex.setBlending(Texture2D.FUNC_MODULATE);

            Appearance app = new Appearance();
            app.setTexture(0, tex);
            app.setMaterial(new Material());
            app.setPolygonMode(new PolygonMode());
            return new Mesh(vb, tsa, app);
        }

        private static Mesh buildColoredPyramid() {
            short[] pos = {
                  0,  90,   0,  /* 0: apex */
                -70, -60,  70,  /* 1: front-left */
                 70, -60,  70,  /* 2: front-right */
                 70, -60, -70,  /* 3: back-right */
                -70, -60, -70   /* 4: back-left */
            };
            byte[] col = {
                (byte) 255, (byte) 245, (byte)  90, /* apex yellow */
                (byte) 255, (byte)  60, (byte)  80, /* FL red */
                (byte)  70, (byte) 255, (byte) 120, /* FR green */
                (byte)  70, (byte) 140, (byte) 255, /* BR blue */
                (byte) 230, (byte)  80, (byte) 255  /* BL magenta */
            };
            VertexArray vaPos = new VertexArray(5, 3, 2);
            vaPos.set(0, 5, pos);
            VertexArray vaCol = new VertexArray(5, 3, 1);
            vaCol.set(0, 5, col);

            VertexBuffer vb = new VertexBuffer();
            vb.setPositions(vaPos, 0.01f, null);
            vb.setColors(vaCol);

            int[] idx = {
                0, 1, 2,
                0, 2, 3,
                0, 3, 4,
                0, 4, 1,
                1, 4, 2, 3
            };
            TriangleStripArray tsa = new TriangleStripArray(idx, new int[] { 3, 3, 3, 3, 4 });
            Appearance app = new Appearance();
            PolygonMode pm = new PolygonMode();
            pm.setCulling(PolygonMode.CULL_BACK);
            app.setPolygonMode(pm);
            return new Mesh(vb, tsa, app);
        }
    }
}
