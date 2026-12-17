package com.nokia.mid.sound;

import jar2pocketgo.NativeBridge;
import org.teavm.interop.Address;

public class Sound {
    public static final int SOUND_PLAYING       = 0;
    public static final int SOUND_STOPPED       = 1;
    public static final int SOUND_UNINITIALIZED = 3;
    public static final int FORMAT_TONE         = 1;
    public static final int FORMAT_WAV          = 5;

    private int handle = -1;
    private int gain = 200;
    private boolean wasPlaying = false;
    private SoundListener listener;

    public Sound(byte[] data, int type) {
        init(data, type);
    }

    public Sound(int freq, long duration) {
        init(freq, duration);
    }

    public void init(byte[] data, int type) {
        release();
        if (data == null || data.length == 0) return;
        if (type == FORMAT_WAV) {
            createNative(data, "audio/x-wav");
        } else if (type == FORMAT_TONE) {
            byte[] midi = NokiaOttDecoder.ottToMidi(data);
            if (midi != null) {
                createNative(midi, "audio/midi");
            }
        }
    }

    public void init(int freq, long duration) {
        release();
        byte[] midi = NokiaOttDecoder.freqToMidi(freq, duration);
        if (midi != null) {
            createNative(midi, "audio/midi");
        }
    }

    private void createNative(byte[] payload, String mime) {
        byte[] m = NativeBridge.toUtf8(mime);
        handle = NativeBridge.cAudioCreate(Address.ofData(payload), payload.length, Address.ofData(m), m.length);
        if (handle > 0) {
            NativeBridge.cAudioPrefetch(handle);
            NativeBridge.cAudioSetVol(handle, (gain * 100) / 255);
        }
    }

    public void play(int loop) {
        if (handle <= 0) return;
        NativeBridge.cAudioSetLoop(handle, loop == 0 ? -1 : loop);
        NativeBridge.cAudioStart(handle);
        wasPlaying = true;
        SoundListener l = listener;
        if (l != null) l.soundStateChanged(this, SOUND_PLAYING);
    }

    public void stop() {
        boolean notify = wasPlaying;
        wasPlaying = false;
        if (handle > 0) {
            if (NativeBridge.cAudioGetState(handle) == 400) notify = true;
            NativeBridge.cAudioStop(handle);
        }
        if (notify) {
            SoundListener l = listener;
            if (l != null) l.soundStateChanged(this, SOUND_STOPPED);
        }
    }

    public void resume() { play(1); }

    public void release() {
        boolean hadHandle = handle > 0;
        wasPlaying = false;
        if (hadHandle) {
            NativeBridge.cAudioClose(handle);
            handle = -1;
            SoundListener l = listener;
            if (l != null) l.soundStateChanged(this, SOUND_UNINITIALIZED);
        }
    }

    public int getState() {
        if (handle <= 0) return SOUND_UNINITIALIZED;
        int st = NativeBridge.cAudioGetState(handle);
        if (st == 400) {
            wasPlaying = true;
            return SOUND_PLAYING;
        }
        if (wasPlaying) {
            wasPlaying = false;
            SoundListener l = listener;
            if (l != null) l.soundStateChanged(this, SOUND_STOPPED);
        }
        return (st == 200 || st == 300) ? SOUND_STOPPED : SOUND_UNINITIALIZED;
    }

    public void setGain(int gain) {
        if (gain < 0) gain = 0;
        if (gain > 255) gain = 255;
        this.gain = gain;
        if (handle > 0) NativeBridge.cAudioSetVol(handle, (gain * 100) / 255);
    }

    public int getGain() { return gain; }
    public void setSoundListener(SoundListener listener) { this.listener = listener; }
    public static int getConcurrentSoundCount(int type) { return 4; }
    public static int[] getSupportedFormats() { return new int[] { FORMAT_TONE, FORMAT_WAV }; }
}
