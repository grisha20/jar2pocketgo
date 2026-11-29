package com.nokia.mid.sound;

import jar2pocketgo.NativeBridge;
import org.teavm.interop.Address;

public class Sound {
    public static final int SOUND_PLAYING     = 0;
    public static final int SOUND_STOPPED     = 1;
    public static final int SOUND_UNINITIALIZED = 3;
    public static final int FORMAT_TONE       = 1;
    public static final int FORMAT_WAV        = 5;

    private int handle = -1;
    private int gain = 200;
    private SoundListener listener;

    public Sound(byte[] data, int type) {
        init(data, type);
    }

    public Sound(int freq, long duration) {
        init(freq, duration);
    }

    public void init(byte[] data, int type) {
        release();
        if (type == FORMAT_WAV && data != null) {
            byte[] m = NativeBridge.toUtf8("audio/x-wav");
            handle = NativeBridge.cAudioCreate(Address.ofData(data), data.length, Address.ofData(m), m.length);
            if (handle > 0) NativeBridge.cAudioPrefetch(handle);
        }
    }

    public void init(int freq, long duration) {
        release();
    }

    public void play(int loop) {
        if (handle > 0) {
            NativeBridge.cAudioSetLoop(handle, loop == 0 ? -1 : loop);
            NativeBridge.cAudioStart(handle);
        }
        if (listener != null) listener.soundStateChanged(this, SOUND_PLAYING);
    }

    public void stop() {
        if (handle > 0) NativeBridge.cAudioStop(handle);
        if (listener != null) listener.soundStateChanged(this, SOUND_STOPPED);
    }

    public void resume() { play(1); }
    public void release() {
        if (handle > 0) {
            NativeBridge.cAudioClose(handle);
            handle = -1;
        }
    }

    public int getState() { return SOUND_STOPPED; }
    public void setGain(int gain) {
        this.gain = gain;
        if (handle > 0) NativeBridge.cAudioSetVol(handle, (gain * 100) / 255);
    }
    public int getGain() { return gain; }
    public void setSoundListener(SoundListener listener) { this.listener = listener; }
    public static int getConcurrentSoundCount(int type) { return 4; }
    public static int[] getSupportedFormats() { return new int[] { FORMAT_TONE, FORMAT_WAV }; }
}
