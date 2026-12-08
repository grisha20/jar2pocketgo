package jar2pocketgo;

import org.teavm.interop.Address;
import org.teavm.interop.Import;
import org.teavm.interop.Unmanaged;

public final class NativeBridge {
    private NativeBridge() {}

    public static byte[] toUtf8(String s) {
        if (s == null || s.length() == 0) return new byte[0];
        int len = s.length();
        byte[] tmp = new byte[len * 3];
        int pos = 0;
        for (int i = 0; i < len; i++) {
            char c = s.charAt(i);
            if (c < 0x80) {
                tmp[pos++] = (byte) c;
            } else if (c < 0x800) {
                tmp[pos++] = (byte) (0xC0 | (c >> 6));
                tmp[pos++] = (byte) (0x80 | (c & 0x3F));
            } else {
                tmp[pos++] = (byte) (0xE0 | (c >> 12));
                tmp[pos++] = (byte) (0x80 | ((c >> 6) & 0x3F));
                tmp[pos++] = (byte) (0x80 | (c & 0x3F));
            }
        }
        byte[] res = new byte[pos];
        System.arraycopy(tmp, 0, res, 0, pos);
        return res;
    }

    public static void logOnce(int code, String msg) {
        byte[] u = toUtf8(msg);
        cLogOnce(code, Address.ofData(u), u.length);
    }

    /* Core / Lifecycle */
    @Import(name = "midp_c_init") @Unmanaged
    public static native int cInit(Address titleUtf8, int titleLen, int vw, int vh,
                                   int scale, int softkeys, int audio, int midi, int debugHud);

    @Import(name = "midp_c_shutdown") @Unmanaged
    public static native void cShutdown();

    @Import(name = "midp_c_tick") @Unmanaged
    public static native int cTick();

    @Import(name = "midp_c_request_quit") @Unmanaged
    public static native void cRequestQuit();

    @Import(name = "midp_c_ticks_ms") @Unmanaged
    public static native int cTicksMs();

    @Import(name = "midp_c_sleep_ms") @Unmanaged
    public static native void cSleepMs(int ms);

    @Import(name = "midp_c_report_heap") @Unmanaged
    public static native void cReportHeap(int usedBytes, int maxBytes, int threads);

    @Import(name = "midp_c_log_once") @Unmanaged
    public static native void cLogOnce(int code, Address msgUtf8, int len);

    @Import(name = "midp_c_present") @Unmanaged
    public static native void cPresent();

    @Import(name = "midp_c_virt_width") @Unmanaged
    public static native int cVirtWidth();

    @Import(name = "midp_c_virt_height") @Unmanaged
    public static native int cVirtHeight();

    @Import(name = "midp_c_dump_bmp") @Unmanaged
    public static native int cDumpBmp(Address pathUtf8, int len);

    /* Images */
    @Import(name = "midp_c_img_create_mutable") @Unmanaged
    public static native int cImgCreateMutable(int w, int h);

    @Import(name = "midp_c_img_create_encoded") @Unmanaged
    public static native int cImgCreateEncoded(Address bytes, int len);

    @Import(name = "midp_c_img_create_rgb") @Unmanaged
    public static native int cImgCreateRgb(Address argb, int w, int h, int processAlpha);

    @Import(name = "midp_c_img_create_region") @Unmanaged
    public static native int cImgCreateRegion(int srcHandle, int x, int y, int w, int h, int transform);

    @Import(name = "midp_c_img_release") @Unmanaged
    public static native void cImgRelease(int handle);

    @Import(name = "midp_c_img_should_gc") @Unmanaged
    public static native int cImgShouldGc();

    @Import(name = "midp_c_img_width") @Unmanaged
    public static native int cImgWidth(int handle);

    @Import(name = "midp_c_img_height") @Unmanaged
    public static native int cImgHeight(int handle);

    @Import(name = "midp_c_img_is_mutable") @Unmanaged
    public static native int cImgIsMutable(int handle);

    @Import(name = "midp_c_img_get_rgb") @Unmanaged
    public static native void cImgGetRgb(int handle, Address dstArgb, int offset, int scanlength,
                                         int x, int y, int w, int h);

    @Import(name = "midp_c_img_set_m3g_bytes") @Unmanaged
    public static native int cImgSetM3gBytes(int handle, int x, int y, int w, int h,
                                             int m3gFormat, Address bytes, int len);

    @Import(name = "midp_c_zlib_inflate") @Unmanaged
    public static native int cZlibInflate(Address src, int srcLen, Address dst, int dstCap);

    /* Graphics */
    @Import(name = "midp_c_draw_line") @Unmanaged
    public static native void cDrawLine(Address gs, int x1, int y1, int x2, int y2);

    @Import(name = "midp_c_draw_rect") @Unmanaged
    public static native void cDrawRect(Address gs, int x, int y, int w, int h);

    @Import(name = "midp_c_fill_rect") @Unmanaged
    public static native void cFillRect(Address gs, int x, int y, int w, int h);

    @Import(name = "midp_c_fill_triangle") @Unmanaged
    public static native void cFillTriangle(Address gs, int x1, int y1, int x2, int y2, int x3, int y3);

    @Import(name = "midp_c_draw_round_rect") @Unmanaged
    public static native void cDrawRoundRect(Address gs, int x, int y, int w, int h, int aw, int ah);

    @Import(name = "midp_c_fill_round_rect") @Unmanaged
    public static native void cFillRoundRect(Address gs, int x, int y, int w, int h, int aw, int ah);

    @Import(name = "midp_c_draw_arc") @Unmanaged
    public static native void cDrawArc(Address gs, int x, int y, int w, int h, int sa, int aa);

    @Import(name = "midp_c_fill_arc") @Unmanaged
    public static native void cFillArc(Address gs, int x, int y, int w, int h, int sa, int aa);

    @Import(name = "midp_c_draw_image") @Unmanaged
    public static native void cDrawImage(Address gs, int imgHandle, int x, int y, int anchor);

    @Import(name = "midp_c_draw_region") @Unmanaged
    public static native void cDrawRegion(Address gs, int imgHandle, int xs, int ys, int w, int h,
                                          int tr, int xd, int yd, int anchor);

    @Import(name = "midp_c_draw_rgb") @Unmanaged
    public static native void cDrawRgb(Address gs, Address rgb, int off, int scan,
                                       int x, int y, int w, int h, int pa);

    @Import(name = "midp_c_copy_area") @Unmanaged
    public static native void cCopyArea(Address gs, int xs, int ys, int w, int h,
                                        int xd, int yd, int anchor);

    @Import(name = "midp_c_font_height") @Unmanaged
    public static native int cFontHeight(int size);

    @Import(name = "midp_c_font_baseline") @Unmanaged
    public static native int cFontBaseline(int size);

    @Import(name = "midp_c_font_width") @Unmanaged
    public static native int cFontWidth(int size, Address utf8, int len);

    @Import(name = "midp_c_draw_utf8") @Unmanaged
    public static native void cDrawUtf8(Address gs, Address utf8, int len, int x, int y, int anchor);

    /* Nokia DirectGraphics */
    @Import(name = "midp_c_nokia_draw_pixels_u16") @Unmanaged
    public static native void cNokiaDrawPixelsU16(Address gs, Address pixels, int transp,
                                                  int off, int scan, int x, int y,
                                                  int w, int h, int manip, int fmt);

    @Import(name = "midp_c_nokia_draw_polygon") @Unmanaged
    public static native void cNokiaDrawPolygon(Address gs, Address xs, int xOff,
                                                Address ys, int yOff, int n, int argb);

    @Import(name = "midp_c_nokia_fill_polygon") @Unmanaged
    public static native void cNokiaFillPolygon(Address gs, Address xs, int xOff,
                                                Address ys, int yOff, int n, int argb);

    /* Input */
    @Import(name = "midp_c_input_poll") @Unmanaged
    public static native int cInputPoll(Address outPair);

    @Import(name = "midp_c_input_gc_states") @Unmanaged
    public static native int cInputGcStates();

    @Import(name = "midp_c_input_game_action") @Unmanaged
    public static native int cInputGameAction(int keyCode);

    @Import(name = "midp_c_input_key_code") @Unmanaged
    public static native int cInputKeyCode(int gameAction);

    @Import(name = "midp_c_input_inject_phys") @Unmanaged
    public static native void cInputInjectPhys(int btn, int pressed);

    /* Storage */
    @Import(name = "midp_c_pak_exists") @Unmanaged
    public static native int cPakExists(Address pathUtf8, int pathLen);

    @Import(name = "midp_c_pak_read") @Unmanaged
    public static native Address cPakRead(Address pathUtf8, int pathLen, Address outSizeI32);

    @Import(name = "midp_c_pak_free") @Unmanaged
    public static native void cPakFree(Address ptr);

    @Import(name = "midp_c_rms_open") @Unmanaged
    public static native int cRmsOpen(Address nameUtf8, int nameLen, int createIfMissing);

    @Import(name = "midp_c_rms_close") @Unmanaged
    public static native void cRmsClose(int handle);

    @Import(name = "midp_c_rms_delete_store") @Unmanaged
    public static native int cRmsDeleteStore(Address nameUtf8, int nameLen);

    @Import(name = "midp_c_rms_num_records") @Unmanaged
    public static native int cRmsNumRecords(int handle);

    @Import(name = "midp_c_rms_next_id") @Unmanaged
    public static native int cRmsNextId(int handle);

    @Import(name = "midp_c_rms_get_size") @Unmanaged
    public static native int cRmsGetSize(int handle, int recId);

    @Import(name = "midp_c_rms_get_record") @Unmanaged
    public static native int cRmsGetRecord(int handle, int recId, Address buf, int maxLen);

    @Import(name = "midp_c_rms_add_record") @Unmanaged
    public static native int cRmsAddRecord(int handle, Address buf, int len);

    @Import(name = "midp_c_rms_set_record") @Unmanaged
    public static native int cRmsSetRecord(int handle, int recId, Address buf, int len);

    @Import(name = "midp_c_rms_delete_record") @Unmanaged
    public static native int cRmsDeleteRecord(int handle, int recId);

    @Import(name = "midp_c_rms_list_ids") @Unmanaged
    public static native int cRmsListIds(int handle, Address outIds, int maxIds);

    @Import(name = "midp_c_rms_list_stores") @Unmanaged
    public static native int cRmsListStores(Address outUtf8, int cap, Address outBytes);

    /* Audio */
    @Import(name = "midp_c_audio_play_tone") @Unmanaged
    public static native int cAudioPlayTone(int note, int durMs, int vol);

    @Import(name = "midp_c_audio_create") @Unmanaged
    public static native int cAudioCreate(Address data, int len, Address mimeUtf8, int mimeLen);

    @Import(name = "midp_c_audio_realize") @Unmanaged
    public static native void cAudioRealize(int handle);

    @Import(name = "midp_c_audio_prefetch") @Unmanaged
    public static native void cAudioPrefetch(int handle);

    @Import(name = "midp_c_audio_start") @Unmanaged
    public static native void cAudioStart(int handle);

    @Import(name = "midp_c_audio_stop") @Unmanaged
    public static native void cAudioStop(int handle);

    @Import(name = "midp_c_audio_close") @Unmanaged
    public static native void cAudioClose(int handle);

    @Import(name = "midp_c_audio_set_loop") @Unmanaged
    public static native void cAudioSetLoop(int handle, int count);

    @Import(name = "midp_c_audio_set_vol") @Unmanaged
    public static native void cAudioSetVol(int handle, int level);

    @Import(name = "midp_c_audio_get_state") @Unmanaged
    public static native int cAudioGetState(int handle);
}
