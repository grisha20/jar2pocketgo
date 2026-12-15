package javax.microedition.media;

import jar2pocketgo.NativeBridge;
import jar2pocketgo.PakResources;
import org.teavm.interop.Address;
import javax.microedition.media.control.ToneControl;
import javax.microedition.media.control.VolumeControl;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Vector;

public final class Manager {
    public static final String TONE_DEVICE_LOCATOR = "device://tone";
    public static final String MIDI_DEVICE_LOCATOR = "device://midi";

    private Manager() {}

    public static String[] getSupportedContentTypes(String protocol) {
        return new String[] { "audio/x-wav", "audio/wav", "audio/midi", "audio/amr", "audio/x-tone-seq" };
    }

    public static String[] getSupportedProtocols(String contentType) {
        return new String[] { "device" };
    }

    public static void playTone(int note, int duration, int volume) throws MediaException {
        NativeBridge.cAudioPlayTone(note, duration, volume);
    }

    public static Player createPlayer(String locator) throws IOException, MediaException {
        if (locator == null) throw new IllegalArgumentException();
        if (locator.startsWith("resource:")) {
            String path = locator.substring("resource:".length());
            byte[] data = PakResources.readAllBytes(path);
            if (data != null) return new NativePlayer(data, guessMime(path));
        }
        return new NativePlayer(new byte[0], "audio/x-tone-seq");
    }

    public static Player createPlayer(InputStream stream, String type) throws IOException, MediaException {
        if (stream == null) throw new IllegalArgumentException();
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] buf = new byte[4096];
        int r;
        while ((r = stream.read(buf)) >= 0) {
            if (r > 0) out.write(buf, 0, r);
        }
        return new NativePlayer(out.toByteArray(), type != null ? type : "application/octet-stream");
    }

    private static String guessMime(String path) {
        String lo = path.toLowerCase();
        if (lo.endsWith(".mid") || lo.endsWith(".midi")) return "audio/midi";
        if (lo.endsWith(".wav")) return "audio/x-wav";
        if (lo.endsWith(".amr")) return "audio/amr";
        return "application/octet-stream";
    }

    private static final class NativePlayer implements Player, VolumeControl, ToneControl {
        private int handle;
        private final String contentType;
        private int volume = 80;
        private boolean muted = false;
        private final Vector<PlayerListener> listeners = new Vector<PlayerListener>();

        NativePlayer(byte[] data, String mime) {
            this.contentType = mime != null ? mime : "application/octet-stream";
            byte[] m = NativeBridge.toUtf8(this.contentType);
            Address dptr = (data != null && data.length > 0) ? Address.ofData(data) : Address.fromInt(0);
            this.handle = NativeBridge.cAudioCreate(dptr, data != null ? data.length : 0,
                                                    Address.ofData(m), m.length);
        }

        @Override public void realize() { if (handle > 0) NativeBridge.cAudioRealize(handle); }
        @Override public void prefetch() { if (handle > 0) NativeBridge.cAudioPrefetch(handle); }

        @Override
        public void start() {
            if (handle <= 0 || getState() == STARTED) {
                return;
            }
            NativeBridge.cAudioStart(handle);
            notifyListeners(PlayerListener.STARTED, Long.valueOf(0L));
        }

        @Override
        public void stop() {
            if (handle <= 0 || getState() != STARTED) {
                return;
            }
            NativeBridge.cAudioStop(handle);
            notifyListeners(PlayerListener.STOPPED, Long.valueOf(0L));
        }

        @Override
        public void deallocate() {
            if (handle > 0 && getState() == STARTED) {
                stop();
            }
        }

        @Override
        public void close() {
            if (handle <= 0) {
                return;
            }
            int h = handle;
            handle = -1;
            NativeBridge.cAudioClose(h);
            notifyListeners(PlayerListener.CLOSED, null);
        }

        @Override public long setMediaTime(long now) { return 0L; }
        @Override public long getMediaTime() { return 0L; }
        @Override public int getState() {
            return handle > 0 ? NativeBridge.cAudioGetState(handle) : CLOSED;
        }
        @Override public long getDuration() { return TIME_UNKNOWN; }
        @Override public String getContentType() { return contentType; }
        @Override public void setLoopCount(int count) { if (handle > 0) NativeBridge.cAudioSetLoop(handle, count); }

        @Override
        public void addPlayerListener(PlayerListener l) {
            if (l == null) return;
            synchronized (listeners) {
                if (!listeners.contains(l)) listeners.addElement(l);
            }
        }

        @Override
        public void removePlayerListener(PlayerListener l) {
            if (l == null) return;
            synchronized (listeners) {
                listeners.removeElement(l);
            }
        }

        private void notifyListeners(String evt, Object data) {
            PlayerListener[] snap;
            synchronized (listeners) {
                int n = listeners.size();
                if (n == 0) return;
                snap = new PlayerListener[n];
                for (int i = 0; i < n; i++) {
                    snap[i] = listeners.elementAt(i);
                }
            }
            for (int i = 0; i < snap.length; i++) {
                PlayerListener l = snap[i];
                if (l != null) l.playerUpdate(this, evt, data);
            }
        }

        @Override public Control[] getControls() { return new Control[] { this }; }

        @Override
        public Control getControl(String controlType) {
            if (controlType != null && (controlType.contains("VolumeControl") || controlType.contains("ToneControl"))) {
                return this;
            }
            return null;
        }

        @Override
        public int setLevel(int level) {
            if (level < 0) level = 0;
            if (level > 100) level = 100;
            this.volume = level;
            if (handle > 0 && !muted) NativeBridge.cAudioSetVol(handle, level);
            return this.volume;
        }

        @Override public int getLevel() { return volume; }

        @Override
        public void setMute(boolean mute) {
            this.muted = mute;
            if (handle > 0) NativeBridge.cAudioSetVol(handle, mute ? 0 : volume);
        }

        @Override public boolean isMuted() { return muted; }
        @Override public void setSequence(byte[] sequence) {}
    }
}
