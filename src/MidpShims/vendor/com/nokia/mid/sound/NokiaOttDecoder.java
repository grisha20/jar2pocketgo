package com.nokia.mid.sound;

import java.io.ByteArrayOutputStream;

/**
 * Pure-integer Nokia Smart Messaging 3.0 OTT (FORMAT_TONE) -> SMF Type 0 MIDI converter.
 */
final class NokiaOttDecoder {
    private static final int[] BPM_TABLE = {
        25, 28, 31, 35, 40, 45, 50, 56, 63, 70, 80, 90, 100, 112, 125, 140,
        160, 180, 200, 225, 250, 285, 320, 355, 400, 450, 500, 565, 635, 715, 800, 900
    };

    /* Rounded Hz for MIDI notes 0..127 (A4=69 -> 440 Hz) */
    private static final int[] MIDI_HZ = {
        8, 9, 9, 10, 10, 11, 12, 12, 13, 14, 15, 15,
        16, 17, 18, 19, 21, 22, 23, 25, 26, 28, 29, 31,
        33, 35, 37, 39, 41, 44, 46, 49, 52, 55, 58, 62,
        65, 69, 73, 78, 82, 87, 92, 98, 104, 110, 117, 123,
        131, 139, 147, 156, 165, 175, 185, 196, 208, 220, 233, 247,
        262, 277, 294, 311, 330, 349, 370, 392, 415, 440, 466, 494,
        523, 554, 587, 622, 659, 698, 740, 784, 831, 880, 932, 988,
        1047, 1109, 1175, 1245, 1319, 1397, 1480, 1568, 1661, 1760, 1865, 1976,
        2093, 2217, 2349, 2489, 2637, 2794, 2960, 3136, 3322, 3520, 3729, 3951,
        4186, 4435, 4699, 4978, 5274, 5588, 5920, 6272, 6645, 7040, 7459, 7902,
        8372, 8870, 9397, 9956, 10548, 11175, 11840, 12544
    };

    private static final class BitReader {
        private final byte[] data;
        private int bitPos;

        BitReader(byte[] data) {
            this.data = data;
            this.bitPos = 0;
        }

        int read(int n) {
            int v = 0;
            for (int i = 0; i < n; i++) {
                int byteIdx = bitPos >> 3;
                if (byteIdx >= data.length) return -1;
                int bit = (data[byteIdx] >> (7 - (bitPos & 7))) & 1;
                v = (v << 1) | bit;
                bitPos++;
            }
            return v;
        }
    }

    private static final class Pattern {
        int[] instrs;
        int count;
    }

    private NokiaOttDecoder() {}

    static byte[] ottToMidi(byte[] data) {
        if (data == null || data.length < 4) return null;
        BitReader br = new BitReader(data);
        int cmdCount = br.read(8);
        if (cmdCount <= 0) return null;

        ByteArrayOutputStream trk = new ByteArrayOutputStream(256);
        /* Program Change ch0 -> square/lead synth, default tempo 63 BPM */
        trk.write(0x00); trk.write(0xC0); trk.write(0x50);
        writeTempo(trk, 0, 63);

        int scale = 1;      /* Scale-2 (A=880Hz, C5=72) is OTT default */
        int style = 0;      /* 0=natural, 1=continuous, 2=staccato */
        int velocity = 100;
        int pendingDelta = 0;
        int noteCount = 0;
        Pattern[] patterns = new Pattern[4];

        for (int c = 0; c < cmdCount; c++) {
            int cmdId = br.read(7);
            if (cmdId < 0) break;
            if (cmdId == 0x25) {
                /* Ringing Tone Programming command + 1 filler bit (byte 0x4A) */
                br.read(1);
                continue;
            }
            if (cmdId == 0x00) {
                break;
            }
            if (cmdId != 0x1D) {
                /* Unknown command; stop parsing gracefully */
                break;
            }

            int songType = br.read(3);
            if (songType == 1) {
                int titleLen = br.read(4);
                if (titleLen < 0) break;
                for (int t = 0; t < titleLen; t++) {
                    if (br.read(8) < 0) break;
                }
            } else if (songType != 2) {
                break;
            }

            int seqLen = br.read(8);
            if (seqLen < 0) break;

            for (int s = 0; s < seqLen; s++) {
                int patHdr = br.read(3);
                int patId = br.read(2);
                int loopCnt = br.read(4);
                int patSpec = br.read(8);
                if (patHdr < 0 || patId < 0 || loopCnt < 0 || patSpec < 0) break;

                Pattern pat;
                if (patSpec > 0) {
                    pat = new Pattern();
                    pat.instrs = new int[patSpec];
                    pat.count = 0;
                    for (int i = 0; i < patSpec; i++) {
                        int iid = br.read(3);
                        if (iid < 0) break;
                        int arg;
                        if (iid == 1) arg = br.read(9);
                        else if (iid == 2) arg = br.read(2);
                        else if (iid == 3) arg = br.read(2);
                        else if (iid == 4) arg = br.read(5);
                        else if (iid == 5) arg = br.read(4);
                        else break;
                        if (arg < 0) break;
                        pat.instrs[pat.count++] = (iid << 12) | arg;
                    }
                    patterns[patId] = pat;
                } else {
                    pat = patterns[patId];
                    if (pat == null) continue;
                }

                int repeats = (loopCnt == 15) ? 4 : (loopCnt + 1);
                for (int r = 0; r < repeats; r++) {
                    for (int i = 0; i < pat.count; i++) {
                        int packed = pat.instrs[i];
                        int iid = packed >> 12;
                        int arg = packed & 0xFFF;
                        if (iid == 1) {
                            int noteVal = (arg >> 5) & 0x0F;
                            int noteDur = (arg >> 2) & 0x07;
                            int durSpec = arg & 0x03;
                            int ticks = durationToTicks(noteDur, durSpec);
                            if (noteVal >= 1 && noteVal <= 12) {
                                int midiNote = 60 + scale * 12 + (noteVal - 1);
                                if (midiNote > 127) midiNote = 127;
                                int gate = ticks;
                                if (style == 0) gate = (ticks * 7) / 8;
                                else if (style == 2) gate = ticks / 2;
                                if (gate < 1) gate = 1;
                                int gap = ticks - gate;
                                writeVlq(trk, pendingDelta);
                                trk.write(0x90); trk.write(midiNote); trk.write(velocity);
                                writeVlq(trk, gate);
                                trk.write(0x80); trk.write(midiNote); trk.write(0x00);
                                pendingDelta = gap;
                                noteCount++;
                            } else {
                                pendingDelta += ticks;
                            }
                        } else if (iid == 2) {
                            scale = arg & 0x03;
                        } else if (iid == 3) {
                            style = arg & 0x03;
                        } else if (iid == 4) {
                            int bpm = BPM_TABLE[arg & 0x1F];
                            writeTempo(trk, pendingDelta, bpm);
                            pendingDelta = 0;
                        } else if (iid == 5) {
                            int v = arg & 0x0F;
                            velocity = (v == 0) ? 1 : ((v * 127) / 15);
                        }
                    }
                }
            }
        }

        if (noteCount == 0) return null;
        writeVlq(trk, pendingDelta);
        trk.write(0xFF); trk.write(0x2F); trk.write(0x00);
        return wrapSmf0(trk.toByteArray(), 96);
    }

    static byte[] freqToMidi(int freqHz, long durationMs) {
        if (freqHz <= 0 || durationMs <= 0) return null;
        int midiNote = freqToMidiNote(freqHz);
        int durTicks = (durationMs > 60000L) ? 60000 : (int) durationMs;
        ByteArrayOutputStream trk = new ByteArrayOutputStream(32);
        /* 500000 us/quarter at ppqn=500 -> 1 tick = 1 ms */
        trk.write(0x00); trk.write(0xC0); trk.write(0x50);
        trk.write(0x00); trk.write(0x90); trk.write(midiNote); trk.write(110);
        writeVlq(trk, durTicks);
        trk.write(0x80); trk.write(midiNote); trk.write(0x00);
        trk.write(0x00); trk.write(0xFF); trk.write(0x2F); trk.write(0x00);
        return wrapSmf0(trk.toByteArray(), 500);
    }

    private static int freqToMidiNote(int hz) {
        int lo = 0, hi = MIDI_HZ.length - 1;
        while (lo < hi) {
            int mid = (lo + hi) >> 1;
            if (MIDI_HZ[mid] < hz) lo = mid + 1;
            else hi = mid;
        }
        if (lo > 0 && (hz - MIDI_HZ[lo - 1]) < (MIDI_HZ[lo] - hz)) return lo - 1;
        return lo;
    }

    private static int durationToTicks(int noteDur, int durSpec) {
        /* ppqn = 96 -> whole = 384, 1/2 = 192, 1/4 = 96, 1/8 = 48, 1/16 = 24, 1/32 = 12 */
        int shift = (noteDur >= 0 && noteDur <= 5) ? noteDur : 2;
        int ticks = 384 >> shift;
        if (durSpec == 1) ticks = (ticks * 3) / 2;
        else if (durSpec == 2) ticks = (ticks * 7) / 4;
        else if (durSpec == 3) ticks = (ticks * 2) / 3;
        return ticks > 0 ? ticks : 1;
    }

    private static void writeTempo(ByteArrayOutputStream trk, int delta, int bpm) {
        if (bpm < 1) bpm = 63;
        int usPerQuarter = 60000000 / bpm;
        writeVlq(trk, delta);
        trk.write(0xFF); trk.write(0x51); trk.write(0x03);
        trk.write((usPerQuarter >> 16) & 0xFF);
        trk.write((usPerQuarter >> 8) & 0xFF);
        trk.write(usPerQuarter & 0xFF);
    }

    private static void writeVlq(ByteArrayOutputStream out, int value) {
        if (value < 0) value = 0;
        int buf = value & 0x7F;
        while ((value >>= 7) > 0) {
            buf <<= 8;
            buf |= ((value & 0x7F) | 0x80);
        }
        while (true) {
            out.write(buf & 0xFF);
            if ((buf & 0x80) != 0) buf >>= 8;
            else break;
        }
    }

    private static byte[] wrapSmf0(byte[] trackData, int ppqn) {
        int len = trackData.length;
        byte[] smf = new byte[14 + 8 + len];
        /* MThd */
        smf[0] = 'M'; smf[1] = 'T'; smf[2] = 'h'; smf[3] = 'd';
        smf[7] = 6;
        smf[9] = 0; /* format 0 */
        smf[11] = 1; /* 1 track */
        smf[12] = (byte) ((ppqn >> 8) & 0xFF);
        smf[13] = (byte) (ppqn & 0xFF);
        /* MTrk */
        smf[14] = 'M'; smf[15] = 'T'; smf[16] = 'r'; smf[17] = 'k';
        smf[18] = (byte) ((len >> 24) & 0xFF);
        smf[19] = (byte) ((len >> 16) & 0xFF);
        smf[20] = (byte) ((len >> 8) & 0xFF);
        smf[21] = (byte) (len & 0xFF);
        System.arraycopy(trackData, 0, smf, 22, len);
        return smf;
    }
}
