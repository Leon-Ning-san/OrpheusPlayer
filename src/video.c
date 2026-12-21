#include "video.h"
#include "decode.h"
#include "draw.h"
#include "onyx_ui.h"
#include "plat.h"
#include "stb_image.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(__SWITCH__)

#define VID_MAX_W 960
#define VID_MAX_H 540

typedef enum {
    VBACK_NONE = 0,
    VBACK_MF   = 1,
    VBACK_FF   = 2
} VideoBackend;

/* ============================================================================
 * Platform Video Readers (Win32 Media Foundation + Cross-Platform FFmpeg Pipe)
 * ============================================================================ */
#if defined(_WIN32)
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

typedef HRESULT (WINAPI *PFN_V_MFStartup)(ULONG, DWORD);
typedef HRESULT (WINAPI *PFN_V_MFCreateAttributes)(IMFAttributes**, UINT32);
typedef HRESULT (WINAPI *PFN_V_MFCreateMediaType)(IMFMediaType**);
typedef HRESULT (WINAPI *PFN_V_MFCreateSourceReaderFromURL)(LPCWSTR, IMFAttributes*, IMFSourceReader**);

static const GUID kV_GUID_NULL = {0,0,0,{0,0,0,0,0,0,0,0}};
static const GUID kV_MFMediaType_Video = {0x73646976, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kV_MFVideoFormat_RGB32 = {0x00000016, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const GUID kV_MF_MT_MAJOR_TYPE = {0x48eba18e, 0xf8c9, 0x4687, {0xbf, 0x11, 0x0a, 0x74, 0xc9, 0xf9, 0x6a, 0x8f}};
static const GUID kV_MF_MT_SUBTYPE = {0xf7e34c9a, 0x42e8, 0x4714, {0xb7, 0x4b, 0xcb, 0x29, 0xd7, 0x2c, 0x35, 0xe5}};
static const GUID kV_MF_MT_FRAME_SIZE = {0x1652c33d, 0xd6b2, 0x4012, {0xb8, 0x34, 0x72, 0x03, 0x08, 0x49, 0xa3, 0x7d}};
static const GUID kV_MF_MT_FRAME_RATE = {0xc459a2e8, 0x3d2c, 0x4e44, {0xb1, 0x32, 0xfe, 0xe5, 0x15, 0x6c, 0x7b, 0xb0}};
static const GUID kV_MF_MT_DEFAULT_STRIDE = {0x644b4e48, 0x1e02, 0x4516, {0xb0, 0xeb, 0xc0, 0x1c, 0xa9, 0xd4, 0x9a, 0xc6}};
static const GUID kV_MF_PD_DURATION = {0x6c990d33, 0xbb8e, 0x477a, {0x85, 0x98, 0x0d, 0x5d, 0x96, 0xfc, 0xd8, 0x8a}};
static const GUID kV_MF_SR_ENABLE_VP = {0xfb394f3d, 0xccf1, 0x42ee, {0xbb, 0xb3, 0xf9, 0xb8, 0x45, 0xd5, 0x68, 0x1d}};
static const GUID kV_IID_IMF2DBuffer = {0x7dc9d5f9, 0x9ed9, 0x44ec, {0x9b, 0xbf, 0x06, 0x00, 0xbb, 0x58, 0x9f, 0xbb}};
static const GUID kV_MF_MT_MIN_APERTURE = {0xd7388766, 0x18fe, 0x48c6, {0xa1, 0x77, 0xee, 0x89, 0x48, 0x67, 0xc8, 0xc4}};
static const GUID kV_MF_MT_GEO_APERTURE = {0x66758743, 0x7e5f, 0x400d, {0x98, 0x0a, 0xaa, 0x85, 0x96, 0xc8, 0x56, 0x96}};

static PFN_V_MFStartup g_pV_MFStartup = NULL;
static PFN_V_MFCreateAttributes g_pV_MFCreateAttributes = NULL;
static PFN_V_MFCreateMediaType g_pV_MFCreateMediaType = NULL;
static PFN_V_MFCreateSourceReaderFromURL g_pV_MFCreateSourceReaderFromURL = NULL;

static int v_mf_init(void) {
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (g_pV_MFStartup && g_pV_MFCreateAttributes && g_pV_MFCreateMediaType && g_pV_MFCreateSourceReaderFromURL)
        return 1;
    HMODULE mfp = LoadLibraryW(L"mfplat.dll");
    HMODULE mfr = LoadLibraryW(L"mfreadwrite.dll");
    if (!mfp || !mfr) return 0;
    g_pV_MFStartup = (PFN_V_MFStartup)(void*)GetProcAddress(mfp, "MFStartup");
    g_pV_MFCreateAttributes = (PFN_V_MFCreateAttributes)(void*)GetProcAddress(mfp, "MFCreateAttributes");
    g_pV_MFCreateMediaType = (PFN_V_MFCreateMediaType)(void*)GetProcAddress(mfp, "MFCreateMediaType");
    g_pV_MFCreateSourceReaderFromURL = (PFN_V_MFCreateSourceReaderFromURL)(void*)GetProcAddress(mfr, "MFCreateSourceReaderFromURL");
    if (!g_pV_MFStartup || !g_pV_MFCreateAttributes || !g_pV_MFCreateMediaType || !g_pV_MFCreateSourceReaderFromURL)
        return 0;
    if (FAILED(g_pV_MFStartup(MF_VERSION, MFSTARTUP_LITE))) return 0;
    return 1;
}

typedef struct {
    IMFSourceReader* reader;
    int buf_w, buf_h;     /* full decoded surface dimensions (may include H.264 mod-16 padding) */
    int crop_x, crop_y;   /* active display aperture origin */
    int src_w, src_h;     /* visible cropped video dimensions */
    int def_stride;
    float fps;
    double dur;
} MFVidReader;

static void mf_read_aperture(IMFMediaType* mt, MFVidReader* r, int bw, int bh) {
    r->buf_w = bw;
    r->buf_h = bh;
    r->crop_x = 0;
    r->crop_y = 0;
    r->src_w = bw;
    r->src_h = bh;
    MFVideoArea area;
    UINT32 cb = 0;
    memset(&area, 0, sizeof(area));
    if (SUCCEEDED(IMFMediaType_GetBlob(mt, &kV_MF_MT_MIN_APERTURE, (UINT8*)&area, sizeof(area), &cb)) &&
        cb == sizeof(area) && area.Area.cx > 0 && area.Area.cy > 0) {
        int ox = (int)area.OffsetX.value;
        int oy = (int)area.OffsetY.value;
        int aw = (int)area.Area.cx;
        int ah = (int)area.Area.cy;
        if (ox >= 0 && oy >= 0 && ox + aw <= bw && oy + ah <= bh) {
            r->crop_x = ox; r->crop_y = oy; r->src_w = aw; r->src_h = ah;
            return;
        }
    }
    cb = 0;
    memset(&area, 0, sizeof(area));
    if (SUCCEEDED(IMFMediaType_GetBlob(mt, &kV_MF_MT_GEO_APERTURE, (UINT8*)&area, sizeof(area), &cb)) &&
        cb == sizeof(area) && area.Area.cx > 0 && area.Area.cy > 0) {
        int ox = (int)area.OffsetX.value;
        int oy = (int)area.OffsetY.value;
        int aw = (int)area.Area.cx;
        int ah = (int)area.Area.cy;
        if (ox >= 0 && oy >= 0 && ox + aw <= bw && oy + ah <= bh) {
            r->crop_x = ox; r->crop_y = oy; r->src_w = aw; r->src_h = ah;
        }
    }
}

static void mf_vid_close(MFVidReader* r) {
    if (r->reader) { IMFSourceReader_Release(r->reader); r->reader = NULL; }
    memset(r, 0, sizeof(*r));
}

static int mf_vid_open(MFVidReader* r, const char* path) {
    memset(r, 0, sizeof(*r));
    if (!v_mf_init()) return -1;
    wchar_t wpath[1024];
    if (!plat_utf8_to_wide(path, wpath, 1024)) return -1;

    IMFAttributes* attrs = NULL;
    if (SUCCEEDED(g_pV_MFCreateAttributes(&attrs, 1)) && attrs) {
        IMFAttributes_SetUINT32(attrs, &kV_MF_SR_ENABLE_VP, TRUE);
    }

    IMFSourceReader* reader = NULL;
    HRESULT hr = g_pV_MFCreateSourceReaderFromURL(wpath, attrs, &reader);
    if (attrs) IMFAttributes_Release(attrs);
    if (FAILED(hr) || !reader) return -1;

    IMFSourceReader_SetStreamSelection(reader, MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (FAILED(IMFSourceReader_SetStreamSelection(reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE))) {
        IMFSourceReader_Release(reader);
        return -1;
    }

    IMFMediaType* pType = NULL;
    if (FAILED(g_pV_MFCreateMediaType(&pType)) || !pType) {
        IMFSourceReader_Release(reader);
        return -1;
    }
    IMFMediaType_SetGUID(pType, &kV_MF_MT_MAJOR_TYPE, &kV_MFMediaType_Video);
    IMFMediaType_SetGUID(pType, &kV_MF_MT_SUBTYPE, &kV_MFVideoFormat_RGB32);
    hr = IMFSourceReader_SetCurrentMediaType(reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, NULL, pType);
    IMFMediaType_Release(pType);
    if (FAILED(hr)) {
        IMFSourceReader_Release(reader);
        return -1;
    }

    IMFMediaType* cur = NULL;
    if (FAILED(IMFSourceReader_GetCurrentMediaType(reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur)) || !cur) {
        IMFSourceReader_Release(reader);
        return -1;
    }
    UINT64 fsz = 0, frate = 0;
    UINT32 stride_u = 0;
    IMFMediaType_GetUINT64(cur, &kV_MF_MT_FRAME_SIZE, &fsz);
    IMFMediaType_GetUINT64(cur, &kV_MF_MT_FRAME_RATE, &frate);
    HRESULT s_hr = IMFMediaType_GetUINT32(cur, &kV_MF_MT_DEFAULT_STRIDE, &stride_u);

    int w = (int)(fsz >> 32);
    int h = (int)(fsz & 0xFFFFFFFFu);
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) {
        IMFMediaType_Release(cur);
        IMFSourceReader_Release(reader);
        return -1;
    }
    mf_read_aperture(cur, r, w, h);
    IMFMediaType_Release(cur);
    int stride = SUCCEEDED(s_hr) ? (int)(int32_t)stride_u : (w * 4);
    if (stride == 0) stride = w * 4;

    uint32_t fnum = (uint32_t)(frate >> 32);
    uint32_t fden = (uint32_t)(frate & 0xFFFFFFFFu);
    float fps = (fnum > 0 && fden > 0) ? ((float)fnum / (float)fden) : 30.0f;
    if (fps < 5.0f || fps > 120.0f) fps = 30.0f;

    PROPVARIANT var;
    memset(&var, 0, sizeof(var));
    double dur = 0.0;
    if (SUCCEEDED(IMFSourceReader_GetPresentationAttribute(reader, MF_SOURCE_READER_MEDIASOURCE, &kV_MF_PD_DURATION, &var))) {
        if (var.vt == VT_UI8 || var.vt == VT_I8) {
            dur = (double)var.uhVal.QuadPart / 10000000.0;
        }
    }

    r->reader = reader;
    r->def_stride = stride;
    r->fps = fps;
    r->dur = dur;
    return 0;
}

static int mf_vid_seek(MFVidReader* r, double sec) {
    if (!r->reader) return -1;
    if (sec < 0.0) sec = 0.0;
    IMFSourceReader_Flush(r->reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    PROPVARIANT var;
    memset(&var, 0, sizeof(var));
    var.vt = VT_I8;
    var.hVal.QuadPart = (LONGLONG)(sec * 10000000.0);
    return SUCCEEDED(IMFSourceReader_SetCurrentPosition(r->reader, &kV_GUID_NULL, &var)) ? 0 : -1;
}

static void convert_bgra_scale_rgba(const uint8_t* src_base, int stride,
                                    int buf_h, int crop_x, int crop_y, int sw, int sh,
                                    uint32_t* dst, int dw, int dh) {
    int flip_y = (stride < 0);
    int abs_stride = flip_y ? -stride : stride;
    const uint8_t* top_row = flip_y ? (src_base + (size_t)(buf_h - 1) * (size_t)abs_stride) : src_base;

    for (int y = 0; y < dh; ++y) {
        int sy = crop_y + (int)(((int64_t)y * sh) / dh);
        if (sy >= buf_h) sy = buf_h - 1;
        const uint8_t* srow = flip_y ? (top_row - (size_t)sy * (size_t)abs_stride)
                                     : (src_base + (size_t)sy * (size_t)abs_stride);
        uint32_t* drow = dst + (size_t)y * dw;
        for (int x = 0; x < dw; ++x) {
            int sx = crop_x + (int)(((int64_t)x * sw) / dw);
            const uint8_t* p = srow + (size_t)sx * 4;
            /* MF RGB32 memory layout is B, G, R, X -> Canvas RGBA8888 is R, G, B, 255 */
            drow[x] = COL(p[2], p[1], p[0], 255);
        }
    }
}

/* Returns: 1 = decoded frame, 0 = skipped/empty, -1 = EOF/error */
static int mf_vid_read_frame(MFVidReader* r, uint32_t* dst, int dw, int dh,
                             double* out_pts, int skip_decode) {
    if (!r->reader) return -1;
    DWORD flags = 0;
    LONGLONG ts = 0;
    IMFSample* sample = NULL;
    HRESULT hr = IMFSourceReader_ReadSample(r->reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, NULL, &flags, &ts, &sample);
    if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
        if (sample) IMFSample_Release(sample);
        return -1;
    }
    if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
        IMFMediaType* cur = NULL;
        if (SUCCEEDED(IMFSourceReader_GetCurrentMediaType(r->reader, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur)) && cur) {
            UINT64 fsz = 0;
            UINT32 su = 0;
            int prev_vw = r->src_w, prev_vh = r->src_h;
            if (SUCCEEDED(IMFMediaType_GetUINT64(cur, &kV_MF_MT_FRAME_SIZE, &fsz))) {
                int nw = (int)(fsz >> 32), nh = (int)(fsz & 0xFFFFFFFFu);
                if (nw > 0 && nh > 0 && nw <= 8192 && nh <= 8192) {
                    mf_read_aperture(cur, r, nw, nh);
                    /* If MF expanded frame_size to mod-16 padding without updating aperture, preserve container visible height */
                    if (r->src_w == nw && r->src_h == nh && prev_vw > 0 && prev_vh > 0 &&
                        prev_vw <= nw && prev_vh < nh && (nh - prev_vh) <= 16) {
                        r->src_w = prev_vw;
                        r->src_h = prev_vh;
                    }
                }
            }
            if (SUCCEEDED(IMFMediaType_GetUINT32(cur, &kV_MF_MT_DEFAULT_STRIDE, &su)) && su != 0) {
                r->def_stride = (int)(int32_t)su;
            }
            IMFMediaType_Release(cur);
        }
    }
    if (!sample) return 0;
    if (out_pts) *out_pts = (double)ts / 10000000.0;
    if (skip_decode || !dst) {
        IMFSample_Release(sample);
        return 1;
    }

    int got = 0;
    IMFMediaBuffer* mbuf = NULL;
    if (SUCCEEDED(IMFSample_ConvertToContiguousBuffer(sample, &mbuf)) && mbuf) {
        IMF2DBuffer* buf2d = NULL;
        if (SUCCEEDED(IMFMediaBuffer_QueryInterface(mbuf, &kV_IID_IMF2DBuffer, (void**)&buf2d)) && buf2d) {
            BYTE* scan0 = NULL;
            LONG pitch = 0;
            if (SUCCEEDED(IMF2DBuffer_Lock2D(buf2d, &scan0, &pitch)) && scan0) {
                if (pitch < 0) {
                    /* Lock2D scan0 points to top row even when pitch is negative! */
                    for (int y = 0; y < dh; ++y) {
                        int sy = r->crop_y + (int)(((int64_t)y * r->src_h) / dh);
                        if (sy >= r->buf_h) sy = r->buf_h - 1;
                        const uint8_t* srow = scan0 + (ptrdiff_t)sy * (ptrdiff_t)pitch;
                        uint32_t* drow = dst + (size_t)y * dw;
                        for (int x = 0; x < dw; ++x) {
                            int sx = r->crop_x + (int)(((int64_t)x * r->src_w) / dw);
                            if (sx >= r->buf_w) sx = r->buf_w - 1;
                            const uint8_t* p = srow + (size_t)sx * 4;
                            drow[x] = COL(p[2], p[1], p[0], 255);
                        }
                    }
                } else {
                    convert_bgra_scale_rgba(scan0, (int)pitch, r->buf_h, r->crop_x, r->crop_y, r->src_w, r->src_h, dst, dw, dh);
                }
                IMF2DBuffer_Unlock2D(buf2d);
                got = 1;
            }
            IMF2DBuffer_Release(buf2d);
        } else {
            BYTE* ptr = NULL;
            DWORD blen = 0;
            if (SUCCEEDED(IMFMediaBuffer_Lock(mbuf, &ptr, NULL, &blen)) && ptr) {
                int abs_s = r->def_stride < 0 ? -r->def_stride : r->def_stride;
                if (abs_s < r->buf_w * 4) abs_s = r->buf_w * 4;
                if ((size_t)blen >= (size_t)abs_s * (size_t)r->buf_h) {
                    convert_bgra_scale_rgba(ptr, r->def_stride, r->buf_h, r->crop_x, r->crop_y, r->src_w, r->src_h, dst, dw, dh);
                    got = 1;
                }
                IMFMediaBuffer_Unlock(mbuf);
            }
        }
        IMFMediaBuffer_Release(mbuf);
    }
    IMFSample_Release(sample);
    return got;
}
#endif

/* ---- Cross-Platform FFmpeg Video Pipe Reader ---- */
typedef struct {
    char ffmpeg[600];
    char path[600];
    int src_w, src_h;
    int out_w, out_h;
    float fps;
    double dur;
    double start_sec;
    uint64_t frame_idx;
    int use_mjpeg;
    uint8_t* jbuf;
    size_t jlen;
    size_t jcap;
#if defined(_WIN32)
    HANDLE hRead;
    HANDLE hProc;
#else
    int fd;
    int pid;
#endif
} FFVidReader;

static int g_ff_rawvideo_ok = -1;

static int ff_has_rawvideo_muxer(const char* ffmpeg) {
    if (g_ff_rawvideo_ok >= 0) return g_ff_rawvideo_ok;
    g_ff_rawvideo_ok = 0;
#if defined(_WIN32)
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "\"%s\" -hide_banner -muxers", ffmpeg);
    wchar_t wcmd[1024];
    if (!plat_utf8_to_wide(cmd, wcmd, 1024)) return 0;
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRd = NULL, hWr = NULL;
    if (!CreatePipe(&hRd, &hWr, &sa, 0)) return 0;
    SetHandleInformation(hRd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWr;
    si.hStdError  = hWr;
    BOOL ok = CreateProcessW(NULL, wcmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(hWr);
    if (!ok) { CloseHandle(hRd); return 0; }
    char buf[16384];
    size_t got = 0;
    DWORD nr = 0;
    while (got + 1 < sizeof(buf) && ReadFile(hRd, buf + got, (DWORD)(sizeof(buf) - 1 - got), &nr, NULL) && nr > 0) {
        got += (size_t)nr;
    }
    buf[got] = 0;
    CloseHandle(hRd);
    WaitForSingleObject(pi.hProcess, 2000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (strstr(buf, " rawvideo")) g_ff_rawvideo_ok = 1;
#else
    (void)ffmpeg;
    g_ff_rawvideo_ok = 1;
#endif
    return g_ff_rawvideo_ok;
}

static void calc_scaled_dims(int sw, int sh, int* ow, int* oh) {
    if (sw <= 0 || sh <= 0) { *ow = 640; *oh = 360; return; }
    float sc = 1.0f;
    if (sw > VID_MAX_W) sc = (float)VID_MAX_W / (float)sw;
    if ((float)sh * sc > (float)VID_MAX_H) sc = (float)VID_MAX_H / (float)sh;
    int w = (int)(sw * sc + 0.5f) & ~1;
    int h = (int)(sh * sc + 0.5f) & ~1;
    if (w < 64) w = 64;
    if (h < 36) h = 36;
    *ow = w;
    *oh = h;
}

static void parse_ffmpeg_video_info(const char* txt, int* sw, int* sh, float* fps, double* dur, int* has_v) {
    *sw = 0; *sh = 0; *fps = 30.0f; *dur = 0.0; *has_v = 0;
    if (!txt) return;
    const char* dp = strstr(txt, "Duration: ");
    if (dp) {
        int hh = 0, mm = 0;
        double ss = 0.0;
        if (sscanf(dp + 10, "%d:%d:%lf", &hh, &mm, &ss) == 3) {
            *dur = (double)hh * 3600.0 + (double)mm * 60.0 + ss;
        }
    }
    const char* vp = strstr(txt, "Video:");
    if (!vp) return;
    const char* lend = strpbrk(vp, "\r\n");
    size_t llen = lend ? (size_t)(lend - vp) : strlen(vp);
    if (llen > 1020) llen = 1020;
    char line[1024];
    memcpy(line, vp, llen);
    line[llen] = 0;
    *has_v = 1;

    /* Find WxH token like ", 1920x1080" */
    for (const char* p = line; *p; ++p) {
        if ((p == line || p[-1] == ' ' || p[-1] == ',') && p[0] >= '1' && p[0] <= '9') {
            int w = 0, h = 0;
            char tail = 0;
            if (sscanf(p, "%dx%d%c", &w, &h, &tail) >= 2 &&
                w >= 64 && w <= 7680 && h >= 64 && h <= 4320 &&
                (tail == 0 || tail == ',' || tail == ' ' || tail == '[')) {
                *sw = w;
                *sh = h;
                break;
            }
        }
    }
    const char* fp = strstr(line, " fps");
    if (fp) {
        const char* q = fp;
        while (q > line && (q[-1] == ' ' || (q[-1] >= '0' && q[-1] <= '9') || q[-1] == '.')) --q;
        double fv = atof(q);
        if (fv >= 5.0 && fv <= 120.0) *fps = (float)fv;
    }
}

#if defined(_WIN32)
static int ff_vid_probe(const char* ffmpeg, const char* path, int* sw, int* sh, float* fps, double* dur, int* has_v) {
    char cmd[1536];
    snprintf(cmd, sizeof(cmd), "\"%s\" -hide_banner -nostdin -i \"%s\"", ffmpeg, path);
    wchar_t wcmd[1536];
    if (!plat_utf8_to_wide(cmd, wcmd, 1536)) return -1;

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRd = NULL, hWr = NULL;
    if (!CreatePipe(&hRd, &hWr, &sa, 0)) return -1;
    SetHandleInformation(hRd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWr;
    si.hStdError  = hWr;

    BOOL ok = CreateProcessW(NULL, wcmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(hWr);
    if (!ok) { CloseHandle(hRd); return -1; }

    char buf[8192];
    size_t got = 0;
    DWORD nr = 0;
    while (got + 1 < sizeof(buf) && ReadFile(hRd, buf + got, (DWORD)(sizeof(buf) - 1 - got), &nr, NULL) && nr > 0) {
        got += (size_t)nr;
    }
    buf[got] = 0;
    CloseHandle(hRd);
    WaitForSingleObject(pi.hProcess, 2500);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    parse_ffmpeg_video_info(buf, sw, sh, fps, dur, has_v);
    return (*has_v && *sw > 0 && *sh > 0) ? 0 : -1;
}

static void ff_vid_stop_proc(FFVidReader* r) {
    if (r->hRead) { CloseHandle(r->hRead); r->hRead = NULL; }
    if (r->hProc) {
        TerminateProcess(r->hProc, 0);
        WaitForSingleObject(r->hProc, 500);
        CloseHandle(r->hProc);
        r->hProc = NULL;
    }
    r->jlen = 0;
}

static int ff_vid_spawn(FFVidReader* r, double start_sec) {
    ff_vid_stop_proc(r);
    if (start_sec < 0.0) start_sec = 0.0;
    float target_fps = r->fps > 30.0f ? 30.0f : r->fps;
    if (target_fps < 10.0f) target_fps = 24.0f;
    r->fps = target_fps;

    char cmd[2048];
    if (r->use_mjpeg) {
        snprintf(cmd, sizeof(cmd),
                 "\"%s\" -v error -nostdin -ss %.3f -i \"%s\" -an -sn -dn -vf \"scale=%d:%d:flags=fast_bilinear\" -r %.3f -f image2pipe -vcodec mjpeg -q:v 3 pipe:1",
                 r->ffmpeg, start_sec, r->path, r->out_w, r->out_h, (double)target_fps);
    } else {
        snprintf(cmd, sizeof(cmd),
                 "\"%s\" -v error -nostdin -ss %.3f -i \"%s\" -an -sn -dn -vf \"scale=%d:%d:flags=fast_bilinear\" -r %.3f -pix_fmt rgba -f rawvideo pipe:1",
                 r->ffmpeg, start_sec, r->path, r->out_w, r->out_h, (double)target_fps);
    }
    wchar_t wcmd[2048];
    if (!plat_utf8_to_wide(cmd, wcmd, 2048)) return -1;

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRd = NULL, hWr = NULL;
    if (!CreatePipe(&hRd, &hWr, &sa, 1024 * 1024)) return -1;
    SetHandleInformation(hRd, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWr;
    si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);

    BOOL ok = CreateProcessW(NULL, wcmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(hWr);
    if (!ok) { CloseHandle(hRd); return -1; }
    CloseHandle(pi.hThread);
    r->hRead = hRd;
    r->hProc = pi.hProcess;
    r->start_sec = start_sec;
    r->frame_idx = 0;
    return 0;
}

static int ff_vid_read_some(FFVidReader* r, uint8_t* dst, size_t max_bytes) {
    if (!r->hRead) return -1;
    DWORD nr = 0;
    if (!ReadFile(r->hRead, dst, (DWORD)max_bytes, &nr, NULL) || nr == 0) return -1;
    return (int)nr;
}

static int ff_vid_read_exact(FFVidReader* r, uint8_t* dst, size_t nbytes) {
    if (!r->hRead) return -1;
    size_t got = 0;
    while (got < nbytes) {
        DWORD nr = 0;
        if (!ReadFile(r->hRead, dst + got, (DWORD)(nbytes - got), &nr, NULL) || nr == 0) return -1;
        got += (size_t)nr;
    }
    return 0;
}
#else
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>

static int ff_vid_probe(const char* ffmpeg, const char* path, int* sw, int* sh, float* fps, double* dur, int* has_v) {
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        dup2(pfd[1], STDERR_FILENO);
        close(pfd[1]);
        char* argv[] = { (char*)ffmpeg, "-hide_banner", "-nostdin", "-i", (char*)path, NULL };
        execvp(ffmpeg, argv);
        _exit(127);
    }
    close(pfd[1]);
    if (pid < 0) { close(pfd[0]); return -1; }
    char buf[8192];
    size_t got = 0;
    while (got + 1 < sizeof(buf)) {
        ssize_t r = read(pfd[0], buf + got, sizeof(buf) - 1 - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    buf[got] = 0;
    close(pfd[0]);
    waitpid(pid, NULL, 0);
    parse_ffmpeg_video_info(buf, sw, sh, fps, dur, has_v);
    return (*has_v && *sw > 0 && *sh > 0) ? 0 : -1;
}

static void ff_vid_stop_proc(FFVidReader* r) {
    if (r->fd >= 0) { close(r->fd); r->fd = -1; }
    if (r->pid > 0) { kill((pid_t)r->pid, SIGTERM); waitpid((pid_t)r->pid, NULL, 0); r->pid = -1; }
}

static int ff_vid_spawn(FFVidReader* r, double start_sec) {
    ff_vid_stop_proc(r);
    if (start_sec < 0.0) start_sec = 0.0;
    float target_fps = r->fps > 30.0f ? 30.0f : r->fps;
    if (target_fps < 10.0f) target_fps = 24.0f;
    r->fps = target_fps;

    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        char ss_buf[32], vf_buf[128];
        snprintf(ss_buf, sizeof(ss_buf), "%.3f", start_sec);
        snprintf(vf_buf, sizeof(vf_buf), "scale=%d:%d:flags=fast_bilinear,fps=%.3f", r->out_w, r->out_h, (double)target_fps);
        char* argv[] = {
            r->ffmpeg, "-v", "error", "-nostdin",
            "-ss", ss_buf, "-i", r->path,
            "-an", "-sn", "-dn", "-vf", vf_buf,
            "-pix_fmt", "rgba", "-f", "rawvideo", "pipe:1", NULL
        };
        execvp(r->ffmpeg, argv);
        _exit(127);
    }
    close(pfd[1]);
    if (pid < 0) { close(pfd[0]); return -1; }
    r->fd = pfd[0];
    r->pid = (int)pid;
    r->start_sec = start_sec;
    r->frame_idx = 0;
    return 0;
}

static int ff_vid_read_some(FFVidReader* r, uint8_t* dst, size_t max_bytes) {
    if (r->fd < 0) return -1;
    ssize_t n = read(r->fd, dst, max_bytes);
    return (n <= 0) ? -1 : (int)n;
}

static int ff_vid_read_exact(FFVidReader* r, uint8_t* dst, size_t nbytes) {
    if (r->fd < 0) return -1;
    size_t got = 0;
    while (got < nbytes) {
        ssize_t n = read(r->fd, dst + got, nbytes - got);
        if (n <= 0) return -1;
        got += (size_t)n;
    }
    return 0;
}
#endif

static void ff_vid_close(FFVidReader* r) {
    ff_vid_stop_proc(r);
    free(r->jbuf);
    r->jbuf = NULL;
    r->jlen = r->jcap = 0;
}

static size_t find_jpeg_frame_end(const uint8_t* buf, size_t len, size_t* out_start) {
    size_t s = 0;
    while (s + 1 < len && !(buf[s] == 0xFF && buf[s + 1] == 0xD8)) ++s;
    if (s + 3 >= len) return 0;
    *out_start = s;
    size_t i = s + 2;
    int in_scan = 0;
    while (i + 1 < len) {
        if (!in_scan) {
            if (buf[i] != 0xFF) { ++i; continue; }
            while (i + 1 < len && buf[i + 1] == 0xFF) ++i;
            if (i + 1 >= len) return 0;
            uint8_t m = buf[i + 1];
            i += 2;
            if (m == 0xD9) return i;
            if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) continue;
            if (i + 1 >= len) return 0;
            uint16_t seg = (uint16_t)(((uint16_t)buf[i] << 8) | buf[i + 1]);
            if (seg < 2) return 0;
            if (i + seg > len) return 0;
            i += seg;
            if (m == 0xDA) in_scan = 1;
        } else {
            if (buf[i] == 0xFF) {
                uint8_t next = buf[i + 1];
                if (next == 0x00 || (next >= 0xD0 && next <= 0xD7)) { i += 2; continue; }
                if (next == 0xD9) return i + 2;
                if (next == 0xFF) { ++i; continue; }
                in_scan = 0;
                continue;
            }
            ++i;
        }
    }
    return 0;
}

static int ff_vid_read_frame(FFVidReader* r, uint32_t* dst_rgba) {
    if (!r->use_mjpeg) {
        return ff_vid_read_exact(r, (uint8_t*)dst_rgba, (size_t)r->out_w * (size_t)r->out_h * 4);
    }
    if (!r->jbuf) {
        r->jcap = 512 * 1024;
        r->jbuf = (uint8_t*)malloc(r->jcap);
        if (!r->jbuf) return -1;
    }
    for (;;) {
        size_t jstart = 0;
        size_t jend = find_jpeg_frame_end(r->jbuf, r->jlen, &jstart);
        if (jend > jstart) {
            int w = 0, h = 0, ch = 0;
            unsigned char* pix = stbi_load_from_memory(r->jbuf + jstart, (int)(jend - jstart), &w, &h, &ch, 4);
            size_t rem = r->jlen - jend;
            if (rem > 0) memmove(r->jbuf, r->jbuf + jend, rem);
            r->jlen = rem;
            if (pix && w > 0 && h > 0) {
                if (w == r->out_w && h == r->out_h) {
                    memcpy(dst_rgba, pix, (size_t)w * (size_t)h * 4);
                } else {
                    onyx_fit_16x9((const uint32_t*)pix, w, h, dst_rgba, r->out_w, r->out_h, 1);
                }
                stbi_image_free(pix);
                return 0;
            }
            if (pix) stbi_image_free(pix);
            continue;
        }
        if (r->jlen + 65536 > r->jcap) {
            if (r->jcap >= 8 * 1024 * 1024) { r->jlen = 0; return -1; }
            size_t nc = r->jcap * 2;
            uint8_t* nb = (uint8_t*)realloc(r->jbuf, nc);
            if (!nb) return -1;
            r->jbuf = nb;
            r->jcap = nc;
        }
        int got = ff_vid_read_some(r, r->jbuf + r->jlen, 32768);
        if (got <= 0) return -1;
        r->jlen += (size_t)got;
    }
}

static int ff_vid_open(FFVidReader* r, const char* path) {
    memset(r, 0, sizeof(*r));
#if !defined(_WIN32)
    r->fd = -1; r->pid = -1;
#endif
    if (!dec_find_ffmpeg(r->ffmpeg, sizeof(r->ffmpeg))) return -1;
    snprintf(r->path, sizeof(r->path), "%s", path);
    int sw = 0, sh = 0, has_v = 0;
    float fps = 30.0f;
    double dur = 0.0;
    if (ff_vid_probe(r->ffmpeg, path, &sw, &sh, &fps, &dur, &has_v) != 0) return -1;
    r->src_w = sw;
    r->src_h = sh;
    calc_scaled_dims(sw, sh, &r->out_w, &r->out_h);
    r->fps = fps;
    r->dur = dur;
    r->use_mjpeg = ff_has_rawvideo_muxer(r->ffmpeg) ? 0 : 1;
    if (ff_vid_spawn(r, 0.0) != 0) return -1;
    return 0;
}

/* ============================================================================
 * Async Video Playback Thread & Double-Buffered Frame State
 * ============================================================================ */
static PlatThread g_vthread;
static PlatMutex  g_vmtx;
static int        g_vinit = 0;
static volatile int g_vrun = 0;

static volatile int g_cmd_seq = 0;
static volatile int g_cmd_done = 0;
static volatile int g_cmd_type = 0; /* 1=open, 2=close, 3=seek */
static char         g_cmd_path[600];
static volatile double g_cmd_seek_sec = 0.0;

static volatile int    g_vactive = 0;
static volatile int    g_vready = 0;
static volatile int    g_vhas_frame = 0;
static volatile int    g_veof = 0;
static volatile int    g_vpaused = 0;
static volatile int    g_vaudio_ready = 0;
static volatile float  g_vspeed = 1.0f;
static volatile double g_vaudio_pos = 0.0;
static volatile double g_vdur = 0.0;
static volatile double g_vpts = 0.0;
static volatile int    g_vsrc_w = 0;
static volatile int    g_vsrc_h = 0;
static volatile float  g_vfps = 30.0f;
static volatile int    g_vbackend = VBACK_NONE;

/* Internal clock for silent videos (no audio stream) */
static double   g_sclk_base = 0.0;
static uint64_t g_sclk_ns = 0;

static uint32_t* g_front_px = NULL;
static int       g_front_w = 0;
static int       g_front_h = 0;
static uint32_t* g_back_px = NULL;
static int       g_back_cap = 0;

static double current_master_clock(void) {
    if (g_vaudio_ready) return g_vaudio_pos;
    if (g_vpaused) return g_sclk_base;
    uint64_t now = plat_ticks_ns();
    double dt = (now > g_sclk_ns) ? ((double)(now - g_sclk_ns) / 1e9) : 0.0;
    double c = g_sclk_base + dt * (double)g_vspeed;
    if (g_vdur > 0.0 && c > g_vdur) c = g_vdur;
    return c;
}

static void publish_back_frame(int w, int h, double pts) {
    plat_mutex_lock(&g_vmtx);
    if (!g_front_px || g_front_w != w || g_front_h != h) {
        free(g_front_px);
        g_front_px = (uint32_t*)malloc((size_t)w * (size_t)h * 4);
        g_front_w = g_front_px ? w : 0;
        g_front_h = g_front_px ? h : 0;
    }
    if (g_front_px && g_back_px) {
        memcpy(g_front_px, g_back_px, (size_t)w * (size_t)h * 4);
        g_vhas_frame = 1;
        g_vpts = pts;
    }
    plat_mutex_unlock(&g_vmtx);
}

static void ensure_back_buf(int w, int h) {
    int need = w * h;
    if (need > g_back_cap) {
        uint32_t* nb = (uint32_t*)realloc(g_back_px, (size_t)need * 4);
        if (nb) { g_back_px = nb; g_back_cap = need; }
    }
}

static void video_thread_fn(void* arg) {
    (void)arg;
#if defined(_WIN32)
    MFVidReader mfr;
    memset(&mfr, 0, sizeof(mfr));
#endif
    FFVidReader ffr;
    memset(&ffr, 0, sizeof(ffr));
#if !defined(_WIN32)
    ffr.fd = -1; ffr.pid = -1;
#endif
    VideoBackend cur_back = VBACK_NONE;
    int out_w = 0, out_h = 0;
    int force_show_one = 0;

    while (g_vrun) {
        int seq = __atomic_load_n(&g_cmd_seq, __ATOMIC_SEQ_CST);
        if (seq != g_cmd_done) {
            int ctype = g_cmd_type;
            if (ctype == 1 || ctype == 2) {
                /* Close existing reader */
#if defined(_WIN32)
                if (cur_back == VBACK_MF) mf_vid_close(&mfr);
#endif
                if (cur_back == VBACK_FF) ff_vid_close(&ffr);
                cur_back = VBACK_NONE;
                g_vbackend = VBACK_NONE;
                g_vready = 0;
                g_vhas_frame = 0;
                g_veof = 0;
                g_vdur = 0.0;
                g_vpts = 0.0;
                g_vsrc_w = g_vsrc_h = 0;
                g_sclk_base = 0.0;
                g_sclk_ns = plat_ticks_ns();

                if (ctype == 2) {
                    g_vactive = 0;
                } else {
                    int opened = 0;
#if defined(_WIN32)
                    if (mf_vid_open(&mfr, g_cmd_path) == 0) {
                        cur_back = VBACK_MF;
                        g_vsrc_w = mfr.src_w;
                        g_vsrc_h = mfr.src_h;
                        g_vfps   = mfr.fps;
                        g_vdur   = mfr.dur;
                        calc_scaled_dims(mfr.src_w, mfr.src_h, &out_w, &out_h);
                        opened = 1;
                    }
#endif
                    if (!opened && ff_vid_open(&ffr, g_cmd_path) == 0) {
                        cur_back = VBACK_FF;
                        g_vsrc_w = ffr.src_w;
                        g_vsrc_h = ffr.src_h;
                        g_vfps   = ffr.fps;
                        g_vdur   = ffr.dur;
                        out_w    = ffr.out_w;
                        out_h    = ffr.out_h;
                        opened = 1;
                    }
                    if (opened) {
                        ensure_back_buf(out_w, out_h);
                        g_vbackend = cur_back;
                        g_vready = 1;
                        force_show_one = 1;
                    } else {
                        g_vactive = 0;
                    }
                }
            } else if (ctype == 3) {
                double target = g_cmd_seek_sec;
                if (target < 0.0) target = 0.0;
                g_veof = 0;
                g_sclk_base = target;
                g_sclk_ns = plat_ticks_ns();
#if defined(_WIN32)
                if (cur_back == VBACK_MF) mf_vid_seek(&mfr, target);
#endif
                if (cur_back == VBACK_FF) ff_vid_spawn(&ffr, target);
                force_show_one = 1;
            }
            __atomic_store_n(&g_cmd_done, seq, __ATOMIC_SEQ_CST);
        }

        if (cur_back != VBACK_NONE && g_vready && !g_veof && (!g_vpaused || force_show_one)) {
            double pts = 0.0;
            int got = 0;

            if (cur_back == VBACK_MF) {
#if defined(_WIN32)
                double clk = current_master_clock();
                int r = mf_vid_read_frame(&mfr, g_back_px, out_w, out_h, &pts, 0);
                if (r < 0) {
                    g_veof = 1;
                    force_show_one = 0;
                    continue;
                }
                if (r == 0) continue;
                /* If way behind master clock (not right after seek), catch up by skipping frames */
                if (!force_show_one && pts < clk - 0.14) {
                    continue;
                }
                got = 1;
#endif
            } else if (cur_back == VBACK_FF) {
                if (!g_back_px || ff_vid_read_frame(&ffr, g_back_px) != 0) {
                    g_veof = 1;
                    force_show_one = 0;
                    continue;
                }
                pts = ffr.start_sec + (double)ffr.frame_idx / (double)(ffr.fps > 1.0f ? ffr.fps : 24.0f);
                ffr.frame_idx++;
                got = 1;
            }

            if (got) {
                if (!force_show_one) {
                    /* Pace presentation cleanly against master audio/monotonic clock */
                    while (g_vrun && __atomic_load_n(&g_cmd_seq, __ATOMIC_SEQ_CST) == g_cmd_done) {
                        if (g_vpaused) {
                            plat_sleep_ms(6);
                            continue;
                        }
                        double clk = current_master_clock();
                        double diff = pts - clk;
                        if (diff <= 0.004) break;
                        int slp = (diff > 0.020) ? 10 : 3;
                        plat_sleep_ms(slp);
                    }
                    if (!g_vrun || __atomic_load_n(&g_cmd_seq, __ATOMIC_SEQ_CST) != g_cmd_done) continue;
                }
                publish_back_frame(out_w, out_h, pts);
                force_show_one = 0;
            }
        } else {
            plat_sleep_ms(8);
        }
    }

#if defined(_WIN32)
    if (cur_back == VBACK_MF) mf_vid_close(&mfr);
#endif
    if (cur_back == VBACK_FF) ff_vid_close(&ffr);
}

static void video_wait_cmd(void) {
    for (int i = 0; i < 600; ++i) {
        if (__atomic_load_n(&g_cmd_done, __ATOMIC_SEQ_CST) >= __atomic_load_n(&g_cmd_seq, __ATOMIC_SEQ_CST)) return;
        plat_sleep_ms(2);
    }
}

int video_init(void) {
    if (g_vinit) return 0;
    plat_mutex_init(&g_vmtx);
    g_vrun = 1;
    if (plat_thread_create(&g_vthread, video_thread_fn, NULL) != 0) {
        g_vrun = 0;
        return -1;
    }
    g_vinit = 1;
    return 0;
}

void video_exit(void) {
    if (!g_vinit) return;
    g_vrun = 0;
    plat_thread_join(&g_vthread);
    free(g_front_px); g_front_px = NULL; g_front_w = g_front_h = 0;
    free(g_back_px);  g_back_px  = NULL; g_back_cap = 0;
    g_vinit = 0;
}

int video_open(const char* path) {
    if (!g_vinit || !path || !*path) return -1;
    snprintf(g_cmd_path, sizeof(g_cmd_path), "%s", path);
    g_vactive = 1;
    g_vpaused = 0;
    g_cmd_type = 1;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&g_cmd_seq, 1, __ATOMIC_SEQ_CST);
    video_wait_cmd();
    return g_vready ? 0 : -1;
}

void video_close(void) {
    if (!g_vinit) return;
    g_cmd_type = 2;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&g_cmd_seq, 1, __ATOMIC_SEQ_CST);
    video_wait_cmd();
}

void video_seek(double sec) {
    if (!g_vinit || !g_vactive) return;
    g_cmd_seek_sec = sec;
    g_cmd_type = 3;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&g_cmd_seq, 1, __ATOMIC_SEQ_CST);
}

void video_sync(double audio_pos, int audio_ready, int paused, float speed) {
    if (speed < 0.25f) speed = 0.25f;
    if (speed > 4.0f) speed = 4.0f;
    int prev_paused = g_vpaused;
    if (!audio_ready && !prev_paused && paused) {
        /* Latch standalone clock at pause moment */
        g_sclk_base = current_master_clock();
    } else if (!audio_ready && prev_paused && !paused) {
        g_sclk_ns = plat_ticks_ns();
    }
    g_vaudio_pos   = audio_pos;
    g_vaudio_ready = audio_ready ? 1 : 0;
    g_vpaused      = paused ? 1 : 0;
    g_vspeed       = speed;
}

int video_lock_frame(const uint32_t** out_px, int* out_w, int* out_h) {
    if (!g_vinit) return 0;
    plat_mutex_lock(&g_vmtx);
    if (!g_vhas_frame || !g_front_px || g_front_w <= 0 || g_front_h <= 0) {
        plat_mutex_unlock(&g_vmtx);
        return 0;
    }
    if (out_px) *out_px = g_front_px;
    if (out_w)  *out_w  = g_front_w;
    if (out_h)  *out_h  = g_front_h;
    return 1;
}

void video_unlock_frame(void) {
    if (g_vinit) plat_mutex_unlock(&g_vmtx);
}

int    video_is_active(void)  { return g_vactive; }
int    video_has_frame(void)  { return g_vhas_frame; }
int    video_is_ready(void)   { return g_vready; }
int    video_finished(void)   { return (g_vready && !g_vaudio_ready && g_veof) ? 1 : 0; }
double video_duration(void)   { return g_vdur; }
double video_position(void)   { return g_vaudio_ready ? g_vaudio_pos : current_master_clock(); }
int    video_src_width(void)  { return g_vsrc_w; }
int    video_src_height(void) { return g_vsrc_h; }
float  video_fps(void)        { return g_vfps; }

const char* video_backend_name(void) {
    if (g_vbackend == VBACK_MF) return "Media Foundation";
    if (g_vbackend == VBACK_FF) return "FFmpeg";
    return "Idle";
}

void video_get_diag(char* buf, size_t cap) {
    if (!buf || cap == 0) return;
    char ffp[256] = {0};
    int has_ff = dec_find_ffmpeg(ffp, sizeof(ffp));
    if (g_vready) {
        snprintf(buf, cap, "Video=%s %dx%d %.1ffps  FFmpeg=%s",
                 video_backend_name(), g_vsrc_w, g_vsrc_h, (double)g_vfps,
                 has_ff ? "OK" : "MF-only");
    } else {
        snprintf(buf, cap, "Video=Ready (MF + %s)", has_ff ? "FFmpeg" : "Native");
    }
}

/* ============================================================================
 * 16:9 Video Thumbnail Extractor (Media Foundation primary + FFmpeg fallback)
 * ============================================================================ */
int video_extract_thumb(const char* path, uint32_t* dst_rgba, int dst_w, int dst_h, double* out_dur) {
    if (!path || !*path || !dst_rgba || dst_w <= 0 || dst_h <= 0) return 0;
#if defined(_WIN32)
    MFVidReader r;
    if (mf_vid_open(&r, path) == 0) {
        if (out_dur && r.dur > 0.0) *out_dur = r.dur;
        double seek_t = (r.dur > 4.0) ? (r.dur * 0.12) : (r.dur * 0.25);
        if (seek_t > 5.0) seek_t = 5.0;
        if (seek_t > 0.1) mf_vid_seek(&r, seek_t);

        int tw = 0, th = 0;
        calc_scaled_dims(r.src_w, r.src_h, &tw, &th);
        uint32_t* tmp = (uint32_t*)malloc((size_t)tw * (size_t)th * 4);
        int ok = 0;
        if (tmp) {
            for (int pass = 0; pass < 2 && !ok; ++pass) {
                if (pass == 1) {
                    if (seek_t <= 0.1) break;
                    mf_vid_seek(&r, 0.0);
                }
                for (int tries = 0; tries < 24; ++tries) {
                    double pts = 0.0;
                    int rr = mf_vid_read_frame(&r, tmp, tw, th, &pts, 0);
                    if (rr > 0) {
                        onyx_fit_16x9(tmp, tw, th, dst_rgba, dst_w, dst_h, 1);
                        ok = 1;
                        break;
                    }
                    if (rr < 0) break;
                }
            }
            free(tmp);
        }
        mf_vid_close(&r);
        if (ok) return 1;
    }
#endif
    /* FFmpeg thumbnail fallback */
    char ffp[600];
    if (!dec_find_ffmpeg(ffp, sizeof(ffp))) return 0;
    int sw = 0, sh = 0, has_v = 0;
    float fps = 24.0f;
    double dur = 0.0;
    if (ff_vid_probe(ffp, path, &sw, &sh, &fps, &dur, &has_v) != 0) return 0;
    if (out_dur && dur > 0.0) *out_dur = dur;
    double seek_t = (dur > 4.0) ? (dur * 0.12) : (dur * 0.25);
    if (seek_t > 5.0) seek_t = 5.0;

    FFVidReader tr;
    memset(&tr, 0, sizeof(tr));
#if !defined(_WIN32)
    tr.fd = -1; tr.pid = -1;
#endif
    snprintf(tr.ffmpeg, sizeof(tr.ffmpeg), "%s", ffp);
    snprintf(tr.path, sizeof(tr.path), "%s", path);
    tr.src_w = sw; tr.src_h = sh;
    tr.out_w = dst_w; tr.out_h = dst_h;
    tr.fps = 10.0f;

    /* Extract 1 center-cropped 16:9 frame via ffmpeg */
#if defined(_WIN32)
    int raw_ok = ff_has_rawvideo_muxer(ffp);
    char cmd[2048];
    if (raw_ok) {
        snprintf(cmd, sizeof(cmd),
                 "\"%s\" -v error -nostdin -ss %.2f -i \"%s\" -an -sn -dn -frames:v 1 -vf \"scale=%d:%d:force_original_aspect_ratio=increase,crop=%d:%d\" -pix_fmt rgba -f rawvideo pipe:1",
                 ffp, seek_t, path, dst_w, dst_h, dst_w, dst_h);
    } else {
        snprintf(cmd, sizeof(cmd),
                 "\"%s\" -v error -nostdin -ss %.2f -i \"%s\" -an -sn -dn -frames:v 1 -vf \"scale=%d:%d:force_original_aspect_ratio=increase,crop=%d:%d\" -f image2pipe -vcodec png pipe:1",
                 ffp, seek_t, path, dst_w, dst_h, dst_w, dst_h);
    }
    wchar_t wcmd[2048];
    if (!plat_utf8_to_wide(cmd, wcmd, 2048)) return 0;
    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRd = NULL, hWr = NULL;
    if (!CreatePipe(&hRd, &hWr, &sa, (DWORD)(dst_w * dst_h * 4 + 4096))) return 0;
    SetHandleInformation(hRd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWr;
    si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);
    BOOL okp = CreateProcessW(NULL, wcmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(hWr);
    if (!okp) { CloseHandle(hRd); return 0; }
    tr.hRead = hRd;
    tr.hProc = pi.hProcess;
    CloseHandle(pi.hThread);
    int res = 0;
    if (raw_ok) {
        res = (ff_vid_read_exact(&tr, (uint8_t*)dst_rgba, (size_t)dst_w * (size_t)dst_h * 4) == 0) ? 1 : 0;
    } else {
        size_t cap = 512 * 1024, len = 0;
        uint8_t* pbuf = (uint8_t*)malloc(cap);
        if (pbuf) {
            for (;;) {
                if (len + 32768 > cap) {
                    if (cap >= 4 * 1024 * 1024) break;
                    uint8_t* nb = (uint8_t*)realloc(pbuf, cap * 2);
                    if (!nb) break;
                    pbuf = nb; cap *= 2;
                }
                int got = ff_vid_read_some(&tr, pbuf + len, 32768);
                if (got <= 0) break;
                len += (size_t)got;
            }
            if (len > 16) {
                int pw = 0, ph = 0, pc = 0;
                unsigned char* pix = stbi_load_from_memory(pbuf, (int)len, &pw, &ph, &pc, 4);
                if (pix && pw > 0 && ph > 0) {
                    onyx_fit_16x9((const uint32_t*)pix, pw, ph, dst_rgba, dst_w, dst_h, 1);
                    res = 1;
                }
                if (pix) stbi_image_free(pix);
            }
            free(pbuf);
        }
    }
    ff_vid_stop_proc(&tr);
    return res;
#else
    if (ff_vid_spawn(&tr, seek_t) != 0) return 0;
    int res = (ff_vid_read_exact(&tr, (uint8_t*)dst_rgba, (size_t)dst_w * (size_t)dst_h * 4) == 0) ? 1 : 0;
    ff_vid_stop_proc(&tr);
    return res;
#endif
}

#elif defined(__SWITCH__) && defined(ORPHEUS_SWITCH_FFMPEG)
/* ============================================================================
 * Nintendo Switch Multi-Format Video Decoder (switch-ffmpeg libav*)
 *   Hardware-friendly multi-threaded decode (3 threads on Tegra X1, leaving 1 core
 *   for audout + 60fps UI), direct SWS_FAST_BILINEAR RGBA scaling to <= 854x480.
 * ============================================================================ */
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libavutil/imgutils.h>

#define SW_VID_MAX_W 854
#define SW_VID_MAX_H 480

typedef struct {
    AVFormatContext* fmt_ctx;
    AVCodecContext*  cc;
    struct SwsContext* sws;
    AVPacket*        pkt;
    AVFrame*         frm;
    int              stream_idx;
    int              src_w, src_h;
    int              out_w, out_h;
    int              sws_w, sws_h;
    enum AVPixelFormat sws_fmt;
    float            fps;
    double           dur;
    double           tb;
} SwFFVid;

static void sw_calc_dims(int sw, int sh, int* ow, int* oh) {
    if (sw <= 0 || sh <= 0) { *ow = 640; *oh = 360; return; }
    float sc = 1.0f;
    if (sw > SW_VID_MAX_W) sc = (float)SW_VID_MAX_W / (float)sw;
    if ((float)sh * sc > (float)SW_VID_MAX_H) sc = (float)SW_VID_MAX_H / (float)sh;
    int w = (int)(sw * sc + 0.5f) & ~1;
    int h = (int)(sh * sc + 0.5f) & ~1;
    if (w < 64) w = 64;
    if (h < 36) h = 36;
    *ow = w; *oh = h;
}

static void sw_vid_close_ctx(SwFFVid* v) {
    if (v->sws) { sws_freeContext(v->sws); v->sws = NULL; }
    if (v->frm) { av_frame_free(&v->frm); }
    if (v->pkt) { av_packet_free(&v->pkt); }
    if (v->cc)  { avcodec_free_context(&v->cc); }
    if (v->fmt_ctx) { avformat_close_input(&v->fmt_ctx); }
    memset(v, 0, sizeof(*v));
    v->stream_idx = -1;
    v->sws_fmt = AV_PIX_FMT_NONE;
}

static int sw_vid_open_ctx(SwFFVid* v, const char* path) {
    sw_vid_close_ctx(v);
    if (avformat_open_input(&v->fmt_ctx, path, NULL, NULL) < 0 || !v->fmt_ctx) return -1;
    if (avformat_find_stream_info(v->fmt_ctx, NULL) < 0) { sw_vid_close_ctx(v); return -1; }
    int si = av_find_best_stream(v->fmt_ctx, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (si < 0) { sw_vid_close_ctx(v); return -1; }
    AVStream* st = v->fmt_ctx->streams[si];
    const AVCodec* dec = avcodec_find_decoder(st->codecpar->codec_id);
    if (!dec) { sw_vid_close_ctx(v); return -1; }

    v->cc = avcodec_alloc_context3(dec);
    if (!v->cc) { sw_vid_close_ctx(v); return -1; }
    if (avcodec_parameters_to_context(v->cc, st->codecpar) < 0) { sw_vid_close_ctx(v); return -1; }
    v->cc->thread_count = 3;
    v->cc->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    if (avcodec_open2(v->cc, dec, NULL) < 0) { sw_vid_close_ctx(v); return -1; }

    v->pkt = av_packet_alloc();
    v->frm = av_frame_alloc();
    if (!v->pkt || !v->frm) { sw_vid_close_ctx(v); return -1; }

    v->stream_idx = si;
    v->src_w = v->cc->width > 0 ? v->cc->width : st->codecpar->width;
    v->src_h = v->cc->height > 0 ? v->cc->height : st->codecpar->height;
    if (v->src_w <= 0 || v->src_h <= 0) { sw_vid_close_ctx(v); return -1; }
    sw_calc_dims(v->src_w, v->src_h, &v->out_w, &v->out_h);
    v->tb = av_q2d(st->time_base);
    double fr = av_q2d(av_guess_frame_rate(v->fmt_ctx, st, NULL));
    v->fps = (fr >= 5.0 && fr <= 120.0) ? (float)fr : 24.0f;
    if (st->duration != AV_NOPTS_VALUE && st->duration > 0) {
        v->dur = (double)st->duration * v->tb;
    } else if (v->fmt_ctx->duration != AV_NOPTS_VALUE && v->fmt_ctx->duration > 0) {
        v->dur = (double)v->fmt_ctx->duration / (double)AV_TIME_BASE;
    } else {
        v->dur = 0.0;
    }
    return 0;
}

static int sw_vid_seek_ctx(SwFFVid* v, double sec) {
    if (!v->fmt_ctx || v->stream_idx < 0) return -1;
    if (sec < 0.0) sec = 0.0;
    int64_t ts = (v->tb > 0.0) ? (int64_t)(sec / v->tb) : (int64_t)(sec * (double)AV_TIME_BASE);
    if (av_seek_frame(v->fmt_ctx, v->stream_idx, ts, AVSEEK_FLAG_BACKWARD) < 0) {
        av_seek_frame(v->fmt_ctx, -1, (int64_t)(sec * (double)AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
    }
    avcodec_flush_buffers(v->cc);
    return 0;
}

/* Read one decoded frame into dst_rgba (out_w x out_h). Returns 1=frame, 0=skipped, -1=EOF. */
static int sw_vid_read_frame(SwFFVid* v, uint32_t* dst_rgba, double* out_pts, double drop_before_pts) {
    if (!v->fmt_ctx || !v->cc) return -1;
    for (;;) {
        int r = avcodec_receive_frame(v->cc, v->frm);
        if (r == 0) {
            int64_t raw_ts = (v->frm->best_effort_timestamp != AV_NOPTS_VALUE)
                             ? v->frm->best_effort_timestamp : v->frm->pts;
            double pts = (raw_ts != AV_NOPTS_VALUE) ? ((double)raw_ts * v->tb) : 0.0;
            if (out_pts) *out_pts = pts;

            if (drop_before_pts > 0.0 && pts < drop_before_pts) {
                av_frame_unref(v->frm);
                return 0;
            }
            if (dst_rgba && v->frm->width > 0 && v->frm->height > 0) {
                enum AVPixelFormat pf = (enum AVPixelFormat)v->frm->format;
                if (!v->sws || v->sws_w != v->frm->width || v->sws_h != v->frm->height || v->sws_fmt != pf) {
                    if (v->sws) sws_freeContext(v->sws);
                    v->sws = sws_getContext(v->frm->width, v->frm->height, pf,
                                            v->out_w, v->out_h, AV_PIX_FMT_RGBA,
                                            SWS_FAST_BILINEAR, NULL, NULL, NULL);
                    v->sws_w = v->frm->width;
                    v->sws_h = v->frm->height;
                    v->sws_fmt = pf;
                }
                if (v->sws) {
                    uint8_t* dst_planes[4] = { (uint8_t*)dst_rgba, NULL, NULL, NULL };
                    int dst_lines[4] = { v->out_w * 4, 0, 0, 0 };
                    sws_scale(v->sws, (const uint8_t* const*)v->frm->data, v->frm->linesize,
                              0, v->frm->height, dst_planes, dst_lines);
                    av_frame_unref(v->frm);
                    return 1;
                }
            }
            av_frame_unref(v->frm);
            return 0;
        }
        if (r == AVERROR_EOF) return -1;

        int fed = 0;
        while (av_read_frame(v->fmt_ctx, v->pkt) >= 0) {
            if (v->pkt->stream_index == v->stream_idx) {
                avcodec_send_packet(v->cc, v->pkt);
                av_packet_unref(v->pkt);
                fed = 1;
                break;
            }
            av_packet_unref(v->pkt);
        }
        if (!fed) {
            avcodec_send_packet(v->cc, NULL);
        }
    }
}

static PlatThread g_sw_vthread;
static PlatMutex  g_sw_vmtx;
static int        g_sw_vinit = 0;
static volatile int g_sw_vrun = 0;
static volatile int g_sw_cmd_seq = 0;
static volatile int g_sw_cmd_done = 0;
static volatile int g_sw_cmd_type = 0;
static char         g_sw_cmd_path[600];
static volatile double g_sw_cmd_seek = 0.0;

static volatile int    g_sw_vactive = 0;
static volatile int    g_sw_vready = 0;
static volatile int    g_sw_vhas_frame = 0;
static volatile int    g_sw_veof = 0;
static volatile int    g_sw_vpaused = 0;
static volatile int    g_sw_vaudio_ready = 0;
static volatile float  g_sw_vspeed = 1.0f;
static volatile double g_sw_vaudio_pos = 0.0;
static volatile double g_sw_vdur = 0.0;
static volatile double g_sw_vpts = 0.0;
static volatile int    g_sw_vsrc_w = 0;
static volatile int    g_sw_vsrc_h = 0;
static volatile float  g_sw_vfps = 24.0f;
static double          g_sw_sclk_base = 0.0;
static uint64_t        g_sw_sclk_ns = 0;

static uint32_t* g_sw_front_px = NULL;
static int       g_sw_front_w = 0;
static int       g_sw_front_h = 0;
static uint32_t* g_sw_back_px = NULL;
static int       g_sw_back_cap = 0;

static double sw_master_clock(void) {
    if (g_sw_vaudio_ready) return g_sw_vaudio_pos;
    if (g_sw_vpaused) return g_sw_sclk_base;
    uint64_t now = plat_ticks_ns();
    double dt = (now > g_sw_sclk_ns) ? ((double)(now - g_sw_sclk_ns) / 1e9) : 0.0;
    double c = g_sw_sclk_base + dt * (double)g_sw_vspeed;
    if (g_sw_vdur > 0.0 && c > g_sw_vdur) c = g_sw_vdur;
    return c;
}

static void sw_publish_frame(int w, int h, double pts) {
    plat_mutex_lock(&g_sw_vmtx);
    if (!g_sw_front_px || g_sw_front_w != w || g_sw_front_h != h) {
        free(g_sw_front_px);
        g_sw_front_px = (uint32_t*)malloc((size_t)w * (size_t)h * 4);
        g_sw_front_w = g_sw_front_px ? w : 0;
        g_sw_front_h = g_sw_front_px ? h : 0;
    }
    if (g_sw_front_px && g_sw_back_px) {
        memcpy(g_sw_front_px, g_sw_back_px, (size_t)w * (size_t)h * 4);
        g_sw_vhas_frame = 1;
        g_sw_vpts = pts;
    }
    plat_mutex_unlock(&g_sw_vmtx);
}

static void sw_video_thread_fn(void* arg) {
    (void)arg;
    SwFFVid v;
    memset(&v, 0, sizeof(v));
    v.stream_idx = -1;
    v.sws_fmt = AV_PIX_FMT_NONE;
    int opened = 0;
    int force_show = 0;
    double seek_floor = -1.0;

    while (g_sw_vrun) {
        int seq = __atomic_load_n(&g_sw_cmd_seq, __ATOMIC_SEQ_CST);
        if (seq != g_sw_cmd_done) {
            int ctype = g_sw_cmd_type;
            if (ctype == 1 || ctype == 2) {
                sw_vid_close_ctx(&v);
                opened = 0;
                g_sw_vready = 0;
                g_sw_vhas_frame = 0;
                g_sw_veof = 0;
                g_sw_vdur = 0.0;
                g_sw_vpts = 0.0;
                g_sw_vsrc_w = g_sw_vsrc_h = 0;
                g_sw_sclk_base = 0.0;
                g_sw_sclk_ns = plat_ticks_ns();
                seek_floor = -1.0;

                if (ctype == 2) {
                    g_sw_vactive = 0;
                } else if (sw_vid_open_ctx(&v, g_sw_cmd_path) == 0) {
                    int need = v.out_w * v.out_h;
                    if (need > g_sw_back_cap) {
                        uint32_t* nb = (uint32_t*)realloc(g_sw_back_px, (size_t)need * 4);
                        if (nb) { g_sw_back_px = nb; g_sw_back_cap = need; }
                    }
                    g_sw_vsrc_w = v.src_w;
                    g_sw_vsrc_h = v.src_h;
                    g_sw_vfps   = v.fps;
                    g_sw_vdur   = v.dur;
                    opened = 1;
                    g_sw_vready = 1;
                    force_show = 1;
                } else {
                    g_sw_vactive = 0;
                }
            } else if (ctype == 3 && opened) {
                double t = g_sw_cmd_seek;
                if (t < 0.0) t = 0.0;
                g_sw_veof = 0;
                g_sw_sclk_base = t;
                g_sw_sclk_ns = plat_ticks_ns();
                sw_vid_seek_ctx(&v, t);
                seek_floor = t - 0.15;
                force_show = 1;
            }
            __atomic_store_n(&g_sw_cmd_done, seq, __ATOMIC_SEQ_CST);
        }

        if (opened && g_sw_vready && !g_sw_veof && (!g_sw_vpaused || force_show)) {
            double clk = sw_master_clock();
            double drop_before = force_show ? seek_floor : (clk - 0.14);
            double pts = 0.0;
            int r = sw_vid_read_frame(&v, g_sw_back_px, &pts, drop_before);
            if (r < 0) {
                g_sw_veof = 1;
                force_show = 0;
                continue;
            }
            if (r == 0) continue;

            if (!force_show) {
                while (g_sw_vrun && __atomic_load_n(&g_sw_cmd_seq, __ATOMIC_SEQ_CST) == g_sw_cmd_done) {
                    if (g_sw_vpaused) { plat_sleep_ms(6); continue; }
                    double c = sw_master_clock();
                    double diff = pts - c;
                    if (diff <= 0.005) break;
                    plat_sleep_ms(diff > 0.020 ? 10 : 3);
                }
                if (!g_sw_vrun || __atomic_load_n(&g_sw_cmd_seq, __ATOMIC_SEQ_CST) != g_sw_cmd_done) continue;
            }
            sw_publish_frame(v.out_w, v.out_h, pts);
            force_show = 0;
            seek_floor = -1.0;
        } else {
            plat_sleep_ms(8);
        }
    }
    sw_vid_close_ctx(&v);
}

static void sw_video_wait_cmd(void) {
    for (int i = 0; i < 600; ++i) {
        if (__atomic_load_n(&g_sw_cmd_done, __ATOMIC_SEQ_CST) >= __atomic_load_n(&g_sw_cmd_seq, __ATOMIC_SEQ_CST)) return;
        plat_sleep_ms(2);
    }
}

int video_init(void) {
    if (g_sw_vinit) return 0;
    plat_mutex_init(&g_sw_vmtx);
    g_sw_vrun = 1;
    if (plat_thread_create(&g_sw_vthread, sw_video_thread_fn, NULL) != 0) {
        g_sw_vrun = 0;
        return -1;
    }
    g_sw_vinit = 1;
    return 0;
}

void video_exit(void) {
    if (!g_sw_vinit) return;
    g_sw_vrun = 0;
    plat_thread_join(&g_sw_vthread);
    free(g_sw_front_px); g_sw_front_px = NULL; g_sw_front_w = g_sw_front_h = 0;
    free(g_sw_back_px);  g_sw_back_px  = NULL; g_sw_back_cap = 0;
    g_sw_vinit = 0;
}

int video_open(const char* path) {
    if (!g_sw_vinit || !path || !*path) return -1;
    snprintf(g_sw_cmd_path, sizeof(g_sw_cmd_path), "%s", path);
    g_sw_vactive = 1;
    g_sw_vpaused = 0;
    g_sw_cmd_type = 1;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&g_sw_cmd_seq, 1, __ATOMIC_SEQ_CST);
    sw_video_wait_cmd();
    return g_sw_vready ? 0 : -1;
}

void video_close(void) {
    if (!g_sw_vinit) return;
    g_sw_cmd_type = 2;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&g_sw_cmd_seq, 1, __ATOMIC_SEQ_CST);
    sw_video_wait_cmd();
}

void video_seek(double sec) {
    if (!g_sw_vinit || !g_sw_vready) return;
    g_sw_cmd_seek = sec;
    g_sw_cmd_type = 3;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&g_sw_cmd_seq, 1, __ATOMIC_SEQ_CST);
}

void video_sync(double audio_pos, int audio_ready, int paused, float speed) {
    if (!g_sw_vinit) return;
    if (speed < 0.5f) speed = 0.5f;
    if (speed > 2.0f) speed = 2.0f;
    int prev_p = g_sw_vpaused;
    if (!audio_ready) {
        if (paused && !prev_p) g_sw_sclk_base = sw_master_clock();
        else if (!paused && prev_p) g_sw_sclk_ns = plat_ticks_ns();
    }
    g_sw_vaudio_pos = audio_pos;
    g_sw_vaudio_ready = audio_ready;
    g_sw_vpaused = paused;
    g_sw_vspeed = speed;
}

int video_lock_frame(const uint32_t** out_px, int* out_w, int* out_h) {
    if (!g_sw_vinit || !g_sw_vhas_frame) return 0;
    plat_mutex_lock(&g_sw_vmtx);
    if (!g_sw_front_px || g_sw_front_w <= 0 || g_sw_front_h <= 0) {
        plat_mutex_unlock(&g_sw_vmtx);
        return 0;
    }
    if (out_px) *out_px = g_sw_front_px;
    if (out_w)  *out_w  = g_sw_front_w;
    if (out_h)  *out_h  = g_sw_front_h;
    return 1;
}

void video_unlock_frame(void) {
    if (!g_sw_vinit) return;
    plat_mutex_unlock(&g_sw_vmtx);
}

int    video_is_active(void)  { return g_sw_vactive; }
int    video_has_frame(void)  { return g_sw_vhas_frame; }
int    video_is_ready(void)   { return g_sw_vready; }
int    video_finished(void)   { return g_sw_vready && g_sw_veof && !g_sw_vaudio_ready; }
double video_duration(void)   { return g_sw_vdur; }
double video_position(void)   { return g_sw_vaudio_ready ? g_sw_vaudio_pos : sw_master_clock(); }
int    video_src_width(void)  { return g_sw_vsrc_w; }
int    video_src_height(void) { return g_sw_vsrc_h; }
float  video_fps(void)        { return g_sw_vfps; }
const char* video_backend_name(void) { return g_sw_vready ? "Switch FFmpeg" : "FFmpeg Ready"; }
void video_get_diag(char* buf, size_t cap) {
    if (!buf || cap == 0) return;
    if (g_sw_vready) snprintf(buf, cap, "Switch FFmpeg %dx%d %.1ffps", g_sw_vsrc_w, g_sw_vsrc_h, (double)g_sw_vfps);
    else snprintf(buf, cap, "Switch FFmpeg Video Ready");
}

int video_extract_thumb(const char* path, uint32_t* dst_rgba, int dst_w, int dst_h, double* out_dur) {
    if (!path || !*path || !dst_rgba || dst_w <= 0 || dst_h <= 0) return 0;
    SwFFVid v;
    memset(&v, 0, sizeof(v));
    v.stream_idx = -1;
    v.sws_fmt = AV_PIX_FMT_NONE;
    if (sw_vid_open_ctx(&v, path) != 0) return 0;
    if (out_dur && v.dur > 0.0) *out_dur = v.dur;

    double seek_t = (v.dur > 4.0) ? (v.dur * 0.12) : (v.dur * 0.25);
    if (seek_t > 5.0) seek_t = 5.0;
    if (seek_t > 0.1) sw_vid_seek_ctx(&v, seek_t);

    uint32_t* tmp = (uint32_t*)malloc((size_t)v.out_w * (size_t)v.out_h * 4);
    int ok = 0;
    if (tmp) {
        for (int pass = 0; pass < 2 && !ok; ++pass) {
            if (pass == 1) {
                if (seek_t <= 0.1) break;
                sw_vid_seek_ctx(&v, 0.0);
            }
            for (int tries = 0; tries < 24; ++tries) {
                double pts = 0.0;
                int rr = sw_vid_read_frame(&v, tmp, &pts, -1.0);
                if (rr > 0) {
                    onyx_fit_16x9(tmp, v.out_w, v.out_h, dst_rgba, dst_w, dst_h, 1);
                    ok = 1;
                    break;
                }
                if (rr < 0) break;
            }
        }
        free(tmp);
    }
    sw_vid_close_ctx(&v);
    return ok;
}

#else /* ================= SWITCH STUB ================= */

int  video_init(void) { return 0; }
void video_exit(void) {}
int  video_open(const char* path) { (void)path; return -1; }
void video_close(void) {}
void video_seek(double sec) { (void)sec; }
void video_sync(double audio_pos, int audio_ready, int paused, float speed) {
    (void)audio_pos; (void)audio_ready; (void)paused; (void)speed;
}
int  video_lock_frame(const uint32_t** out_px, int* out_w, int* out_h) {
    (void)out_px; (void)out_w; (void)out_h; return 0;
}
void video_unlock_frame(void) {}
int    video_is_active(void)  { return 0; }
int    video_has_frame(void)  { return 0; }
int    video_is_ready(void)   { return 0; }
int    video_finished(void)   { return 0; }
double video_duration(void)   { return 0.0; }
double video_position(void)   { return 0.0; }
int    video_src_width(void)  { return 0; }
int    video_src_height(void) { return 0; }
float  video_fps(void)        { return 0.0f; }
const char* video_backend_name(void) { return "Switch Audio"; }
void video_get_diag(char* buf, size_t cap) {
    if (buf && cap > 0) snprintf(buf, cap, "Switch Audio Mode");
}
int video_extract_thumb(const char* path, uint32_t* dst_rgba, int dst_w, int dst_h, double* out_dur) {
    (void)path; (void)dst_rgba; (void)dst_w; (void)dst_h; (void)out_dur; return 0;
}

#endif
