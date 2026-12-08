#include "midp_platform.h"
#include "platform_host.h"
#include "../input/midp_input.h"

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static HWND g_hwnd = NULL;
static HDC g_memdc = NULL;
static HBITMAP g_dib = NULL;
static uint32_t *g_dib_pixels = NULL;
static int32_t g_hw_w = 320;
static int32_t g_hw_h = 240;
static bool g_headless = false;
static volatile bool g_closed = false;
static bool g_rotate90 = false;

static LARGE_INTEGER g_qpc_freq;
static LARGE_INTEGER g_qpc_start;

/* WaveOut audio state */
static HWAVEOUT g_waveout = NULL;
static WAVEHDR g_whdr[2];
static int16_t *g_abuf[2] = { NULL, NULL };
static int32_t g_abuf_samples = 0;
static MidpAudioCallback g_audio_cb = NULL;
static volatile bool g_audio_running = false;
static HANDLE g_audio_thread = NULL;
static CRITICAL_SECTION g_audio_cs;
static bool g_audio_cs_init = false;

static bool map_vk_to_btn(WPARAM vk, MidpPhysicalButton *out_btn) {
    switch (vk) {
        case VK_UP:     *out_btn = MIDP_BTN_UP;     return true;
        case VK_DOWN:   *out_btn = MIDP_BTN_DOWN;   return true;
        case VK_LEFT:   *out_btn = MIDP_BTN_LEFT;   return true;
        case VK_RIGHT:  *out_btn = MIDP_BTN_RIGHT;  return true;
        case VK_RETURN: *out_btn = MIDP_BTN_START;  return true;
        case VK_ESCAPE: *out_btn = MIDP_BTN_SELECT; return true;
        case MIDP_HOST_KEY_A:  *out_btn = MIDP_BTN_A;  return true;
        case MIDP_HOST_KEY_B:  *out_btn = MIDP_BTN_B;  return true;
        case MIDP_HOST_KEY_X:  *out_btn = MIDP_BTN_X;  return true;
        case MIDP_HOST_KEY_Y:  *out_btn = MIDP_BTN_Y;  return true;
        case MIDP_HOST_KEY_L1: *out_btn = MIDP_BTN_L1; return true;
        case MIDP_HOST_KEY_R1: *out_btn = MIDP_BTN_R1; return true;
        case MIDP_HOST_KEY_L2: *out_btn = MIDP_BTN_L2; return true;
        case MIDP_HOST_KEY_R2: *out_btn = MIDP_BTN_R2; return true;
        default: return false;
    }
}

static LRESULT CALLBACK host_wndproc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CLOSE:
        case WM_DESTROY:
            g_closed = true;
            PostQuitMessage(0);
            return 0;
        case WM_KEYDOWN: {
            if ((lParam & (1 << 30)) == 0) {
                MidpPhysicalButton btn;
                if (map_vk_to_btn(wParam, &btn)) {
                    midp_input_on_physical_button(btn, true, g_rotate90);
                }
            }
            return 0;
        }
        case WM_KEYUP: {
            MidpPhysicalButton btn;
            if (map_vk_to_btn(wParam, &btn)) {
                midp_input_on_physical_button(btn, false, g_rotate90);
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            if (g_memdc && g_dib_pixels) {
                RECT rc;
                GetClientRect(hwnd, &rc);
                SetStretchBltMode(hdc, COLORONCOLOR);
                StretchBlt(hdc, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                           g_memdc, 0, 0, g_hw_w, g_hw_h, SRCCOPY);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        default:
            return DefWindowProcA(hwnd, msg, wParam, lParam);
    }
}

bool midp_plat_init(const char *window_title, int32_t hw_w, int32_t hw_h, bool headless) {
    g_hw_w = hw_w > 0 ? hw_w : 320;
    g_hw_h = hw_h > 0 ? hw_h : 240;
    g_headless = headless;
    g_closed = false;

    QueryPerformanceFrequency(&g_qpc_freq);
    QueryPerformanceCounter(&g_qpc_start);

    if (headless) return true;

    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = host_wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "Jar2PocketGoHostWnd";
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    RegisterClassA(&wc);

    RECT rc = { 0, 0, g_hw_w * MIDP_HOST_WINDOW_SCALE, g_hw_h * MIDP_HOST_WINDOW_SCALE };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);

    g_hwnd = CreateWindowExA(
        0, wc.lpszClassName, window_title ? window_title : "jar2pocketgo [host]",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
        NULL, NULL, wc.hInstance, NULL);
    if (!g_hwnd) return false;

    HDC wdc = GetDC(g_hwnd);
    g_memdc = CreateCompatibleDC(wdc);
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = g_hw_w;
    bmi.bmiHeader.biHeight = -g_hw_h; /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    g_dib = CreateDIBSection(wdc, &bmi, DIB_RGB_COLORS, (void **)&g_dib_pixels, NULL, 0);
    SelectObject(g_memdc, g_dib);
    ReleaseDC(g_hwnd, wdc);
    return g_dib != NULL;
}

void midp_plat_shutdown(void) {
    midp_plat_audio_stop();
    if (g_dib) { DeleteObject(g_dib); g_dib = NULL; }
    if (g_memdc) { DeleteDC(g_memdc); g_memdc = NULL; }
    if (g_hwnd) { DestroyWindow(g_hwnd); g_hwnd = NULL; }
    g_dib_pixels = NULL;
}

void midp_plat_blit_rgb565(const uint16_t *pixels, int32_t width, int32_t height) {
    if (g_headless || !g_hwnd || !g_dib_pixels || !pixels) return;
    int32_t n = (width * height < g_hw_w * g_hw_h) ? (width * height) : (g_hw_w * g_hw_h);
    for (int32_t i = 0; i < n; i++) {
        uint16_t p = pixels[i];
        uint32_t r = ((p >> 11) & 0x1Fu) * 255u / 31u;
        uint32_t g = ((p >> 5) & 0x3Fu) * 255u / 63u;
        uint32_t b = (p & 0x1Fu) * 255u / 31u;
        g_dib_pixels[i] = (r << 16) | (g << 8) | b;
    }
    InvalidateRect(g_hwnd, NULL, FALSE);
    UpdateWindow(g_hwnd);
}

uint16_t *midp_plat_lock_fb(int32_t *out_pitch_pixels) {
    (void)out_pitch_pixels;
    return NULL;
}

void midp_plat_unlock_and_flip(void) {
}

bool midp_plat_poll_events(bool rotate90_active) {
    g_rotate90 = rotate90_active;
    if (g_headless) return !g_closed;
    MSG msg;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) g_closed = true;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return !g_closed;
}

uint32_t midp_plat_ticks_ms(void) {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (uint32_t)(((now.QuadPart - g_qpc_start.QuadPart) * 1000LL) / g_qpc_freq.QuadPart);
}

void midp_plat_sleep_ms(uint32_t ms) {
    Sleep(ms);
}

static DWORD WINAPI host_audio_proc(LPVOID param) {
    (void)param;
    while (g_audio_running) {
        bool did_work = false;
        for (int i = 0; i < 2; i++) {
            if (g_whdr[i].dwFlags & WHDR_DONE) {
                EnterCriticalSection(&g_audio_cs);
                g_audio_cb(g_abuf[i], g_abuf_samples);
                LeaveCriticalSection(&g_audio_cs);
                waveOutWrite(g_waveout, &g_whdr[i], sizeof(WAVEHDR));
                did_work = true;
            }
        }
        if (!did_work) Sleep(5);
    }
    return 0;
}

bool midp_plat_audio_start(int32_t sample_rate, int32_t buffer_samples, MidpAudioCallback cb) {
    if (g_headless || !cb) return true;
    g_audio_cb = cb;
    g_abuf_samples = buffer_samples;

    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = (DWORD)sample_rate;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 2;
    wfx.nAvgBytesPerSec = (DWORD)sample_rate * 2u;

    if (waveOutOpen(&g_waveout, WAVE_MAPPER, &wfx, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        return false;
    }

    if (!g_audio_cs_init) {
        InitializeCriticalSection(&g_audio_cs);
        g_audio_cs_init = true;
    }

    for (int i = 0; i < 2; i++) {
        g_abuf[i] = (int16_t *)calloc((size_t)buffer_samples, sizeof(int16_t));
        memset(&g_whdr[i], 0, sizeof(WAVEHDR));
        g_whdr[i].lpData = (LPSTR)g_abuf[i];
        g_whdr[i].dwBufferLength = (DWORD)buffer_samples * 2u;
        waveOutPrepareHeader(g_waveout, &g_whdr[i], sizeof(WAVEHDR));
        waveOutWrite(g_waveout, &g_whdr[i], sizeof(WAVEHDR));
    }
    g_audio_running = true;
    g_audio_thread = CreateThread(NULL, 0, host_audio_proc, NULL, 0, NULL);
    return true;
}

void midp_plat_audio_stop(void) {
    if (!g_waveout) return;
    g_audio_running = false;
    if (g_audio_thread) {
        WaitForSingleObject(g_audio_thread, 500);
        CloseHandle(g_audio_thread);
        g_audio_thread = NULL;
    }
    waveOutReset(g_waveout);
    for (int i = 0; i < 2; i++) {
        waveOutUnprepareHeader(g_waveout, &g_whdr[i], sizeof(WAVEHDR));
        free(g_abuf[i]);
        g_abuf[i] = NULL;
    }
    waveOutClose(g_waveout);
    g_waveout = NULL;
    if (g_audio_cs_init) {
        DeleteCriticalSection(&g_audio_cs);
        g_audio_cs_init = false;
    }
}

void midp_plat_audio_lock(void) {
    if (g_audio_cs_init) EnterCriticalSection(&g_audio_cs);
}

void midp_plat_audio_unlock(void) {
    if (g_audio_cs_init) LeaveCriticalSection(&g_audio_cs);
}

int midp_plat_fsync_fd(int fd) {
    return _commit(fd);
}

#endif /* _WIN32 */
