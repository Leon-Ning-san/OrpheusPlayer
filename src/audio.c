#include "audio.h"
#include "decode.h"
#include "plat.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdio.h>

#if defined(_WIN32) && !defined(USE_SDL_AUDIO)
#define AUDIO_USE_WINMM 1
#include <mmsystem.h>
#elif defined(__SWITCH__)
#define AUDIO_USE_SWITCH 1
#include <switch.h>
#include <stdalign.h>
#else
#define AUDIO_USE_SDL 1
#include <SDL2/SDL.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RING_FRAMES   (48000 * 12)   // 12 seconds @48k stereo
#define CHUNK_FRAMES  4096
#define OUT_RATE      48000
#define SPEC_N        2048
#define QUEUE_TARGET  (48000 * 2 * 2 * 15 / 100)  // keep ~150ms queued (bytes)

// ---------------- ring buffer (decoder thread -> output thread) ----------------
static int16_t* ring = NULL;
static volatile uint64_t ring_w = 0;
static volatile uint64_t ring_r = 0;
static PlatMutex ringmtx;

static uint64_t ring_count(void) {
    return __atomic_load_n(&ring_w, __ATOMIC_ACQUIRE) - __atomic_load_n(&ring_r, __ATOMIC_ACQUIRE);
}
static uint64_t ring_free(void) {
    uint64_t used = ring_count();
    return (used < (uint64_t)RING_FRAMES) ? ((uint64_t)RING_FRAMES - used) : 0;
}

// ---------------- decoder thread state ----------------
static PlatThread decThread;
static volatile int thrun = 1;
static volatile int a_paused = 0;
static volatile float a_volume = 0.85f;
static volatile float a_speed  = 1.0f;
static volatile int a_status = 0;        // 0 idle, 1 opening, 2 ready, 3 failed
static volatile double a_duration = 0;
static volatile uint32_t a_rate = OUT_RATE;
static volatile uint32_t a_channels = 2;
static volatile int dec_eof = 0;

static Decoder dec;

// resampler state (decoder thread only)
static double rs_pos = 0;
static int16_t rs_last[2] = {0, 0};
static int rs_has_last = 0;
static int fade_in_rem = 0;
static volatile uint64_t out_total = 0;

// command protocol
static volatile int cmd_seq = 0;
static volatile int cmd_done = 0;
static char cmd_path[600];
static volatile int cmd_is_play = 0;
static volatile uint64_t cmd_seek_frame = 0;
static volatile int cmd_seek_ok = 0;

// ---------------- audio output device ----------------
#if AUDIO_USE_SDL
static SDL_AudioDeviceID sdl_dev = 0;
#elif AUDIO_USE_SWITCH
#define SW_NUM_BUFS   4
#define SW_BUF_FRAMES 4096
#define SW_BUF_BYTES  (SW_BUF_FRAMES * 2 * (int)sizeof(int16_t))
static alignas(0x1000) int16_t sw_pcm[SW_NUM_BUFS][SW_BUF_FRAMES * 2];
static AudioOutBuffer sw_buf[SW_NUM_BUFS];
static uint32_t sw_buf_frames[SW_NUM_BUFS];
static int sw_inflight[SW_NUM_BUFS];
static int sw_in_head = 0, sw_in_tail = 0, sw_in_cnt = 0;
static int sw_next_buf = 0;
static Thread swAudioThread;
static volatile int sw_thread_ok = 0;
static volatile int sw_aud_open = 0;
static volatile int sw_hold_reset = 0;
static volatile int sw_suspended = 0;
static volatile uint32_t sw_queued_bytes = 0;
#else
#define WIN_BUFS 12
#define WIN_BUF_FRAMES 2048
static HWAVEOUT hwo = NULL;
static WAVEHDR whdr[WIN_BUFS];
static int16_t* wbuf[WIN_BUFS];
#endif
static volatile uint64_t total_queued_bytes = 0;
static volatile uint64_t speed_anchor_bytes = 0;
static volatile double base_sec = 0;

// ---------------- diagnostics ----------------
static volatile int diag_sdl_init = 0;
static volatile int diag_dev_open = 0;
static volatile int diag_thread = 0;
static volatile uint64_t diag_decoded_chunks = 0;
static char diag_last_error[128] = {0};

// spectrum history (main thread)
static int16_t spec_hist[SPEC_N * 2];
static volatile uint64_t spec_w = 0;

// ---------------- resample & push into ring ----------------
static inline int16_t downmix_lr(const int16_t* frm, int channels, int lr) {
    if (channels <= 1) return frm[0];
    if (channels == 2) return frm[lr];
    int32_t v = frm[lr];
    if (channels >= 3) v += (frm[2] * 7) / 10;       // Center
    if (channels >= 6) v += (frm[4 + lr] * 7) / 10;  // Surround L/R
    if (channels >= 8) v += (frm[6 + lr] * 5) / 10;  // Back L/R
    v = (v * 3) / 4;
    if (v > 32767) v = 32767;
    if (v < -32768) v = -32768;
    return (int16_t)v;
}

static void push_ring_frame(int16_t l, int16_t r) {
    if (fade_in_rem > 0) {
        double g = (double)(240 - fade_in_rem) / 240.0;
        l = (int16_t)((double)l * g);
        r = (int16_t)((double)r * g);
        fade_in_rem--;
    }
    plat_mutex_lock(&ringmtx);
    uint64_t cur_w = __atomic_load_n(&ring_w, __ATOMIC_RELAXED);
    uint64_t idx = cur_w % (uint64_t)RING_FRAMES;
    ring[(size_t)idx * 2 + 0] = l;
    ring[(size_t)idx * 2 + 1] = r;
    __atomic_store_n(&ring_w, cur_w + 1, __ATOMIC_RELEASE);
    out_total++;
    plat_mutex_unlock(&ringmtx);
}

static void push_chunk(const int16_t* chunk, int frames, int channels) {
    if (frames <= 0) return;
    float spd = a_speed;
    if (spd < 0.5f) spd = 0.5f;
    if (spd > 2.0f) spd = 2.0f;
    double step = (double)(a_rate > 0 ? a_rate : OUT_RATE) * (double)spd / (double)OUT_RATE;
    long need = (long)((double)frames / step) + 8;
    for (int waits = 0; waits < 50 && thrun && (long)ring_free() < need; waits++) {
        if (__atomic_load_n(&cmd_seq, __ATOMIC_SEQ_CST) != cmd_done) return;
        plat_sleep_ms(2);
    }
    long avail = (long)ring_free();
    if (avail < need) need = avail;
    if (need <= 0) return;
    int16_t* tmp = (int16_t*)malloc((size_t)need * 2 * sizeof(int16_t));
    if (!tmp) return;
    long outn = 0;
    double limit = (double)(frames - 1);
    while (outn < need && rs_pos < limit) {
        int i0 = (int)floor(rs_pos);
        if (i0 < -1) { rs_pos += step; continue; }
        if (i0 < 0 && !rs_has_last) { i0 = 0; }
        double frac = rs_pos - floor(rs_pos);
        if (frac < 0.0) frac = 0.0;
        if (frac > 1.0) frac = 1.0;
        int i1 = i0 + 1;
        if (i1 >= frames) break;
        const int16_t* p0 = (i0 >= 0) ? (chunk + (size_t)i0 * channels) : NULL;
        const int16_t* p1 = chunk + (size_t)i1 * channels;
        for (int c = 0; c < 2; c++) {
            int16_t s0 = p0 ? downmix_lr(p0, channels, c) : rs_last[c];
            int16_t s1 = downmix_lr(p1, channels, c);
            double v = (double)s0 + ((double)s1 - (double)s0) * frac;
            int iv = (int)lrint(v);
            if (fade_in_rem > 0) {
                double g = (double)(240 - fade_in_rem) / 240.0;
                iv = (int)lrint((double)iv * g);
            }
            if (iv > 32767) iv = 32767;
            if (iv < -32768) iv = -32768;
            tmp[(size_t)outn * 2 + c] = (int16_t)iv;
        }
        if (fade_in_rem > 0) fade_in_rem--;
        outn++;
        rs_pos += step;
    }
    const int16_t* plast = chunk + (size_t)(frames - 1) * channels;
    rs_last[0] = downmix_lr(plast, channels, 0);
    rs_last[1] = downmix_lr(plast, channels, 1);
    rs_has_last = 1;
    rs_pos -= (double)frames;
    if (outn > 0) {
        plat_mutex_lock(&ringmtx);
        uint64_t cur_w = __atomic_load_n(&ring_w, __ATOMIC_RELAXED);
        for (long i = 0; i < outn; i++) {
            uint64_t idx = cur_w % (uint64_t)RING_FRAMES;
            ring[(size_t)idx * 2 + 0] = tmp[(size_t)i * 2 + 0];
            ring[(size_t)idx * 2 + 1] = tmp[(size_t)i * 2 + 1];
            cur_w++;
        }
        __atomic_store_n(&ring_w, cur_w, __ATOMIC_RELEASE);
        out_total += (uint64_t)outn;
        plat_mutex_unlock(&ringmtx);
    }
    free(tmp);
}

static void decoder_thread(void* arg) {
    (void)arg;
    static int16_t chunk[CHUNK_FRAMES * 8];
    while (thrun) {
        int seq = __atomic_load_n(&cmd_seq, __ATOMIC_SEQ_CST);
        if (seq != cmd_done) {
            if (cmd_is_play) {
                dec_close(&dec);
                plat_mutex_lock(&ringmtx);
                __atomic_store_n(&ring_w, 0, __ATOMIC_RELEASE);
                __atomic_store_n(&ring_r, 0, __ATOMIC_RELEASE);
                out_total = 0;
                plat_mutex_unlock(&ringmtx);
                dec_eof = 0;
                rs_pos = 0;
                rs_last[0] = rs_last[1] = 0;
                rs_has_last = 0;
                fade_in_rem = 240;
                a_status = 1;
                if (dec_open(&dec, cmd_path) == 0 && dec.channels >= 1 && dec.channels <= 8 && dec.rate > 0) {
                    a_rate = dec.rate;
                    a_channels = dec.channels;
                    a_duration = dec.total_frames > 0 ? (double)dec.total_frames / (double)dec.rate : 0;
                    a_status = 2;
                } else {
                    dec_close(&dec);
                    a_duration = 0;
                    a_status = 3;
                    snprintf(diag_last_error, sizeof(diag_last_error), "解码失败: %.110s", cmd_path);
                }
            } else {
                int ok = (dec.fmt != FMT_NONE && dec_seek(&dec, cmd_seek_frame) == 0) ? 1 : 0;
                if (ok) {
                    plat_mutex_lock(&ringmtx);
                    __atomic_store_n(&ring_w, 0, __ATOMIC_RELEASE);
                    __atomic_store_n(&ring_r, 0, __ATOMIC_RELEASE);
                    out_total = 0;
                    plat_mutex_unlock(&ringmtx);
                    dec_eof = 0;
                    rs_pos = 0;
                    rs_last[0] = rs_last[1] = 0;
                    rs_has_last = 0;
                    fade_in_rem = 240;
                }
                __atomic_store_n(&cmd_seek_ok, ok, __ATOMIC_SEQ_CST);
            }
            __atomic_store_n(&cmd_done, seq, __ATOMIC_SEQ_CST);
        }

        if (a_status == 2 && !a_paused && !dec_eof && dec.fmt != FMT_NONE) {
            uint64_t max_out = (uint64_t)((double)CHUNK_FRAMES * (double)OUT_RATE / (double)(a_rate > 0 ? a_rate : OUT_RATE)) + 64;
            if (max_out > (uint64_t)(RING_FRAMES / 2)) max_out = (uint64_t)(RING_FRAMES / 2);
#if AUDIO_USE_SWITCH
            const uint64_t reserve = (uint64_t)(SW_NUM_BUFS * SW_BUF_FRAMES);
#else
            const uint64_t reserve = 0;
#endif
            if (ring_free() >= max_out + reserve) {
                int got = dec_read(&dec, chunk, CHUNK_FRAMES);
                if (got <= 0) {
                    if (rs_has_last && ring_free() >= 1) {
                        push_ring_frame(rs_last[0], rs_last[1]);
                        rs_has_last = 0;
                    }
                    dec_eof = 1;
                } else {
                    push_chunk(chunk, got, (int)dec.channels);
                    diag_decoded_chunks++;
                }
            } else {
                plat_sleep_ms(3);
            }
        } else {
            plat_sleep_ms(6);
        }
    }
}

#if AUDIO_USE_WINMM
static uint32_t win_queued_bytes(void) {
    if (!hwo) return 0;
    uint32_t active_q = 0;
    for (int i = 0; i < WIN_BUFS; i++) {
        if ((whdr[i].dwFlags & WHDR_PREPARED) && !(whdr[i].dwFlags & WHDR_DONE))
            active_q += whdr[i].dwBufferLength;
    }
    if (active_q == 0) return 0;
    MMTIME mmt;
    mmt.wType = TIME_BYTES;
    if (waveOutGetPosition(hwo, &mmt, sizeof(mmt)) == MMSYSERR_NOERROR && mmt.wType == TIME_BYTES) {
        uint32_t q = 0;
        if ((uint64_t)mmt.u.cb < total_queued_bytes)
            q = (uint32_t)(total_queued_bytes - (uint64_t)mmt.u.cb);
        if (q > active_q) q = active_q;
        return q;
    }
    return active_q;
}
#endif

#if AUDIO_USE_SWITCH
static void sw_update_queued_bytes(void) {
    uint32_t bytes = 0;
    for (int i = 0; i < sw_in_cnt; i++) {
        int bi = sw_inflight[(sw_in_head + i) % SW_NUM_BUFS];
        bytes += sw_buf_frames[bi] * 4u;
    }
    __atomic_store_n(&sw_queued_bytes, bytes, __ATOMIC_RELEASE);
}

static void sw_reclaim_buffers(u64 timeout_ns) {
    while (sw_in_cnt > 0) {
        AudioOutBuffer* rel = NULL;
        u32 rel_cnt = 0;
        Result rc = audoutWaitPlayFinish(&rel, &rel_cnt, timeout_ns);
        if (R_FAILED(rc) || rel_cnt == 0) break;
        for (u32 i = 0; i < rel_cnt && sw_in_cnt > 0; i++) {
            sw_in_head = (sw_in_head + 1) % SW_NUM_BUFS;
            sw_in_cnt--;
        }
        timeout_ns = 0;
    }
    sw_update_queued_bytes();
}

static void sw_close_audout(int rewind_unplayed) {
    if (!sw_aud_open) return;
    sw_reclaim_buffers(0);
    audoutStopAudioOut();
    audoutExit();
    if (rewind_unplayed && sw_in_cnt > 0) {
        uint64_t unplayed = 0;
        for (int i = 0; i < sw_in_cnt; i++) {
            int bi = sw_inflight[(sw_in_head + i) % SW_NUM_BUFS];
            unplayed += sw_buf_frames[bi];
        }
        plat_mutex_lock(&ringmtx);
        uint64_t cur_r = __atomic_load_n(&ring_r, __ATOMIC_RELAXED);
        uint64_t cur_w = __atomic_load_n(&ring_w, __ATOMIC_RELAXED);
        if (unplayed > 0 && cur_r >= unplayed && (cur_w - (cur_r - unplayed)) <= (uint64_t)RING_FRAMES) {
            __atomic_store_n(&ring_r, cur_r - unplayed, __ATOMIC_RELEASE);
            uint64_t qb = __atomic_load_n(&total_queued_bytes, __ATOMIC_RELAXED);
            uint64_t ubytes = unplayed * 4ULL;
            __atomic_store_n(&total_queued_bytes, (qb > ubytes) ? (qb - ubytes) : 0, __ATOMIC_RELEASE);
        }
        plat_mutex_unlock(&ringmtx);
    }
    sw_in_head = sw_in_tail = sw_in_cnt = 0;
    __atomic_store_n(&sw_queued_bytes, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&sw_aud_open, 0, __ATOMIC_RELEASE);
    diag_dev_open = 0;
}

static void sw_audio_thread_fn(void* arg) {
    (void)arg;
    while (thrun) {
        int hold = __atomic_load_n(&sw_hold_reset, __ATOMIC_ACQUIRE);
        int susp = __atomic_load_n(&sw_suspended, __ATOMIC_ACQUIRE);
        int want_open = thrun && !hold && !susp && (a_status == 2) && !a_paused;

        if (!want_open) {
            if (sw_aud_open) {
                sw_close_audout(!hold && a_status == 2);
            }
            svcSleepThread(10000000ULL);
            continue;
        }

        if (!sw_aud_open) {
            Result rc = audoutInitialize();
            if (R_SUCCEEDED(rc)) {
                rc = audoutStartAudioOut();
                if (R_FAILED(rc)) {
                    audoutExit();
                }
            }
            if (R_FAILED(rc)) {
                snprintf(diag_last_error, sizeof(diag_last_error), "audout打开失败: 0x%x", (unsigned)rc);
                svcSleepThread(40000000ULL);
                continue;
            }
            sw_in_head = sw_in_tail = sw_in_cnt = 0;
            sw_next_buf = 0;
            __atomic_store_n(&sw_queued_bytes, 0, __ATOMIC_RELEASE);
            __atomic_store_n(&sw_aud_open, 1, __ATOMIC_RELEASE);
            diag_dev_open = 1;
            diag_last_error[0] = '\0';
        }

        if (sw_in_cnt > 0) {
            sw_reclaim_buffers(0);
        }

        while (sw_in_cnt >= SW_NUM_BUFS && thrun &&
               !__atomic_load_n(&sw_hold_reset, __ATOMIC_ACQUIRE) &&
               !__atomic_load_n(&sw_suspended, __ATOMIC_ACQUIRE) &&
               !a_paused && a_status == 2) {
            sw_reclaim_buffers(15000000ULL);
        }
        if (!thrun || __atomic_load_n(&sw_hold_reset, __ATOMIC_ACQUIRE) ||
            __atomic_load_n(&sw_suspended, __ATOMIC_ACQUIRE) ||
            a_paused || a_status != 2) {
            continue;
        }

        int b = sw_next_buf;
        int16_t* dst = sw_pcm[b];
        plat_mutex_lock(&ringmtx);
        uint64_t cur_r = __atomic_load_n(&ring_r, __ATOMIC_RELAXED);
        uint64_t cur_w = __atomic_load_n(&ring_w, __ATOMIC_RELAXED);
        uint64_t avail = (cur_w >= cur_r) ? (cur_w - cur_r) : 0;
        int want = SW_BUF_FRAMES;
        if ((uint64_t)want > avail) want = (int)avail;
        float vol = a_volume;
        for (int i = 0; i < want; i++) {
            uint64_t idx = cur_r % (uint64_t)RING_FRAMES;
            dst[i * 2 + 0] = (int16_t)(ring[(size_t)idx * 2 + 0] * vol);
            dst[i * 2 + 1] = (int16_t)(ring[(size_t)idx * 2 + 1] * vol);
            cur_r++;
        }
        if (want > 0) {
            __atomic_store_n(&ring_r, cur_r, __ATOMIC_RELEASE);
        }
        plat_mutex_unlock(&ringmtx);

        if (want <= 0) {
            if (dec_eof && sw_in_cnt > 0) {
                sw_reclaim_buffers(15000000ULL);
            } else {
                svcSleepThread(3000000ULL);
            }
            continue;
        }

        if (want < SW_BUF_FRAMES) {
            memset(dst + want * 2, 0, (size_t)(SW_BUF_FRAMES - want) * 2 * sizeof(int16_t));
        }

        uint64_t sw = __atomic_load_n(&spec_w, __ATOMIC_RELAXED);
        for (int i = 0; i < want; i++) {
            uint64_t w = sw % (uint64_t)SPEC_N;
            spec_hist[(size_t)w * 2 + 0] = dst[i * 2 + 0];
            spec_hist[(size_t)w * 2 + 1] = dst[i * 2 + 1];
            sw++;
        }
        __atomic_store_n(&spec_w, sw, __ATOMIC_RELEASE);

        memset(&sw_buf[b], 0, sizeof(AudioOutBuffer));
        sw_buf[b].buffer      = dst;
        sw_buf[b].buffer_size = SW_BUF_BYTES;
        sw_buf[b].data_size   = SW_BUF_BYTES;
        sw_buf[b].data_offset = 0;
        sw_buf_frames[b]      = (uint32_t)want;

        __atomic_fetch_add(&total_queued_bytes, (uint64_t)want * 4ULL, __ATOMIC_RELEASE);
        Result rc = audoutAppendAudioOutBuffer(&sw_buf[b]);
        if (R_SUCCEEDED(rc)) {
            sw_inflight[sw_in_tail] = b;
            sw_in_tail = (sw_in_tail + 1) % SW_NUM_BUFS;
            sw_in_cnt++;
            sw_next_buf = (b + 1) % SW_NUM_BUFS;
            sw_update_queued_bytes();
        } else {
            /* 回退刚才的读指针与计数并重建 audout（兼容休眠唤醒或底座切换） */
            plat_mutex_lock(&ringmtx);
            uint64_t r2 = __atomic_load_n(&ring_r, __ATOMIC_RELAXED);
            if (r2 >= (uint64_t)want) __atomic_store_n(&ring_r, r2 - (uint64_t)want, __ATOMIC_RELEASE);
            plat_mutex_unlock(&ringmtx);
            uint64_t qb = __atomic_load_n(&total_queued_bytes, __ATOMIC_RELAXED);
            uint64_t ubytes = (uint64_t)want * 4ULL;
            __atomic_store_n(&total_queued_bytes, (qb > ubytes) ? (qb - ubytes) : 0, __ATOMIC_RELEASE);
            sw_close_audout(1);
            svcSleepThread(30000000ULL);
        }
    }
    sw_close_audout(0);
}

static void sw_wait_audout_stopped(void) {
    for (int i = 0; i < 60; i++) {
        if (!__atomic_load_n(&sw_aud_open, __ATOMIC_ACQUIRE)) return;
        plat_sleep_ms(2);
    }
}
#endif

// ---------------- public API ----------------
int audio_init(void) {
#if AUDIO_USE_SDL
    diag_sdl_init = SDL_InitSubSystem(SDL_INIT_AUDIO);
    if (diag_sdl_init != 0) { snprintf(diag_last_error, sizeof(diag_last_error), "SDL_Init失败: %s", SDL_GetError()); return -1; }

    SDL_AudioSpec want, have;
    memset(&want, 0, sizeof(want));
    want.freq = OUT_RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = NULL;
    sdl_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    diag_dev_open = sdl_dev ? 1 : 0;
    if (sdl_dev == 0) { snprintf(diag_last_error, sizeof(diag_last_error), "音频设备打开失败: %s", SDL_GetError()); return -1; }
    SDL_PauseAudioDevice(sdl_dev, 0);
#elif AUDIO_USE_SWITCH
    diag_sdl_init = 0;
    diag_dev_open = 0;
    memset(sw_pcm, 0, sizeof(sw_pcm));
    memset(sw_buf, 0, sizeof(sw_buf));
    memset(sw_buf_frames, 0, sizeof(sw_buf_frames));
#else
    WAVEFORMATEX wf;
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = OUT_RATE;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = OUT_RATE * 4;
    MMRESULT mr = waveOutOpen(&hwo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL);
    diag_sdl_init = (mr == MMSYSERR_NOERROR) ? 0 : -1;
    diag_dev_open = (hwo != NULL) ? 1 : 0;
    if (mr != MMSYSERR_NOERROR) {
        snprintf(diag_last_error, sizeof(diag_last_error), "waveOutOpen失败: %u", (unsigned)mr);
        return -1;
    }
    for (int i = 0; i < WIN_BUFS; i++) {
        wbuf[i] = (int16_t*)calloc(WIN_BUF_FRAMES * 2, sizeof(int16_t));
        memset(&whdr[i], 0, sizeof(WAVEHDR));
        whdr[i].dwFlags = WHDR_DONE;
    }
#endif

    ring = (int16_t*)malloc((size_t)RING_FRAMES * 2 * sizeof(int16_t));
    if (!ring) { snprintf(diag_last_error, sizeof(diag_last_error), "环形缓冲分配失败"); return -1; }
    plat_mutex_init(&ringmtx);
    if (plat_thread_create(&decThread, decoder_thread, NULL) != 0) {
        snprintf(diag_last_error, sizeof(diag_last_error), "解码线程创建失败");
        return -1;
    }
#if AUDIO_USE_SWITCH
    if (R_FAILED(threadCreate(&swAudioThread, sw_audio_thread_fn, NULL, NULL, 0x10000, 0x2B, -2))) {
        snprintf(diag_last_error, sizeof(diag_last_error), "audout线程创建失败");
        thrun = 0;
        plat_thread_join(&decThread);
        free(ring);
        ring = NULL;
        return -1;
    }
    threadStart(&swAudioThread);
    sw_thread_ok = 1;
#endif
    diag_thread = 1;
    return 0;
}

void audio_exit(void) {
    thrun = 0;
#if AUDIO_USE_SWITCH
    a_paused = 1;
    __atomic_store_n(&sw_hold_reset, 1, __ATOMIC_RELEASE);
    if (sw_thread_ok) {
        threadWaitForExit(&swAudioThread);
        threadClose(&swAudioThread);
        sw_thread_ok = 0;
    }
#endif
    plat_thread_join(&decThread);
#if AUDIO_USE_SDL
    if (sdl_dev) {
        SDL_PauseAudioDevice(sdl_dev, 1);
        SDL_CloseAudioDevice(sdl_dev);
        sdl_dev = 0;
    }
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
#elif AUDIO_USE_SWITCH
    /* sw_audio_thread_fn exits cleanly after stopping audout */
#else
    if (hwo) {
        waveOutReset(hwo);
        for (int i = 0; i < WIN_BUFS; i++) {
            if (whdr[i].dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(hwo, &whdr[i], sizeof(WAVEHDR));
            free(wbuf[i]);
            wbuf[i] = NULL;
        }
        waveOutClose(hwo);
        hwo = NULL;
    }
#endif
    free(ring);
    ring = NULL;
}

static void wait_cmd_done(void) {
    for (int i = 0; i < 2000; i++) {
        if (__atomic_load_n(&cmd_done, __ATOMIC_SEQ_CST) >= __atomic_load_n(&cmd_seq, __ATOMIC_SEQ_CST)) return;
        plat_sleep_ms(2);
    }
}

static void reset_output(double base) {
    base_sec = base;
    __atomic_store_n(&total_queued_bytes, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&speed_anchor_bytes, 0, __ATOMIC_RELEASE);
#if AUDIO_USE_SDL
    if (sdl_dev) SDL_ClearQueuedAudio(sdl_dev);
#elif AUDIO_USE_SWITCH
    __atomic_store_n(&sw_queued_bytes, 0, __ATOMIC_RELEASE);
#else
    if (hwo) {
        waveOutReset(hwo);
        for (int i = 0; i < WIN_BUFS; i++) {
            if (whdr[i].dwFlags & WHDR_PREPARED) waveOutUnprepareHeader(hwo, &whdr[i], sizeof(WAVEHDR));
            memset(&whdr[i], 0, sizeof(WAVEHDR));
            whdr[i].dwFlags = WHDR_DONE;
        }
    }
#endif
}

int audio_play(const char* path) {
#if AUDIO_USE_SWITCH
    __atomic_store_n(&sw_hold_reset, 1, __ATOMIC_RELEASE);
    sw_wait_audout_stopped();
#endif
    snprintf(cmd_path, sizeof(cmd_path), "%s", path);
    cmd_is_play = 1;
    a_paused = 0;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&cmd_seq, 1, __ATOMIC_SEQ_CST);
    wait_cmd_done();
    reset_output(0);
#if AUDIO_USE_SDL
    if (sdl_dev) SDL_PauseAudioDevice(sdl_dev, 0);
#elif AUDIO_USE_SWITCH
    __atomic_store_n(&sw_hold_reset, 0, __ATOMIC_RELEASE);
#else
    if (hwo) waveOutRestart(hwo);
#endif
    return 0;
}

int audio_seek(double sec) {
    if (a_status != 2) return -1;
    if (sec < 0) sec = 0;
    double d = a_duration;
    if (d > 0.5 && sec > d - 0.25) sec = d - 0.25;
#if AUDIO_USE_SWITCH
    __atomic_store_n(&sw_hold_reset, 1, __ATOMIC_RELEASE);
    sw_wait_audout_stopped();
#endif
    cmd_seek_frame = (uint64_t)(sec * (double)a_rate);
    cmd_is_play = 0;
    __atomic_store_n(&cmd_seek_ok, 0, __ATOMIC_SEQ_CST);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    __atomic_add_fetch(&cmd_seq, 1, __ATOMIC_SEQ_CST);
    wait_cmd_done();
    if (!__atomic_load_n(&cmd_seek_ok, __ATOMIC_SEQ_CST)) {
#if AUDIO_USE_SWITCH
        __atomic_store_n(&sw_hold_reset, 0, __ATOMIC_RELEASE);
#endif
        return -1;
    }
    reset_output(sec);
#if AUDIO_USE_SWITCH
    __atomic_store_n(&sw_hold_reset, 0, __ATOMIC_RELEASE);
#endif
    return 0;
}

void audio_pause(void) {
    a_paused = 1;
#if AUDIO_USE_SDL
    if (sdl_dev) SDL_PauseAudioDevice(sdl_dev, 1);
#elif AUDIO_USE_SWITCH
    /* sw_audio_thread_fn releases audout and rewinds unplayed frames cleanly */
#else
    if (hwo) waveOutPause(hwo);
#endif
}
void audio_resume(void) {
    a_paused = 0;
#if AUDIO_USE_SDL
    if (sdl_dev) SDL_PauseAudioDevice(sdl_dev, 0);
#elif AUDIO_USE_SWITCH
    __atomic_store_n(&sw_suspended, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&sw_hold_reset, 0, __ATOMIC_RELEASE);
#else
    if (hwo) waveOutRestart(hwo);
#endif
}
void audio_suspend(void) {
    a_paused = 1;
#if AUDIO_USE_SDL
    if (sdl_dev) {
        SDL_PauseAudioDevice(sdl_dev, 1);
        SDL_ClearQueuedAudio(sdl_dev);
        SDL_CloseAudioDevice(sdl_dev);
        sdl_dev = 0;
        diag_dev_open = 0;
    }
#elif AUDIO_USE_SWITCH
    __atomic_store_n(&sw_suspended, 1, __ATOMIC_RELEASE);
    sw_wait_audout_stopped();
#else
    if (hwo) waveOutPause(hwo);
#endif
}
int audio_resume_device(void) {
#if AUDIO_USE_SDL
    if (sdl_dev) return 0;
    SDL_AudioSpec want, have;
    memset(&want, 0, sizeof(want));
    want.freq = OUT_RATE;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = NULL;
    for (int tries = 0; tries < 10; tries++) {
        sdl_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
        if (sdl_dev != 0) break;
        plat_sleep_ms(30);
    }
    diag_dev_open = sdl_dev ? 1 : 0;
    if (sdl_dev == 0) {
        snprintf(diag_last_error, sizeof(diag_last_error), "音频设备重连失败: %s", SDL_GetError());
        return -1;
    }
    SDL_PauseAudioDevice(sdl_dev, a_paused ? 1 : 0);
    return 0;
#elif AUDIO_USE_SWITCH
    __atomic_store_n(&sw_suspended, 0, __ATOMIC_RELEASE);
    return 0;
#else
    return 0;
#endif
}
int audio_paused(void) { return a_paused; }

void audio_set_volume(float v) {
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    a_volume = v;
}
float audio_volume(void) { return a_volume; }

void audio_set_speed(float s) {
    if (s < 0.5f) s = 0.5f;
    if (s > 2.0f) s = 2.0f;
    if (fabsf(s - a_speed) < 0.005f) return;
    if (a_status == 2) {
        double cur = audio_position();
#if AUDIO_USE_SDL
        uint32_t queued = sdl_dev ? SDL_GetQueuedAudioSize(sdl_dev) : 0;
#elif AUDIO_USE_SWITCH
        uint32_t queued = __atomic_load_n(&sw_queued_bytes, __ATOMIC_ACQUIRE);
#else
        uint32_t queued = win_queued_bytes();
#endif
        uint64_t played_bytes = __atomic_load_n(&total_queued_bytes, __ATOMIC_ACQUIRE);
        if (queued < played_bytes) played_bytes -= queued;
        else played_bytes = 0;
        base_sec = cur;
        __atomic_store_n(&speed_anchor_bytes, played_bytes, __ATOMIC_RELEASE);
    }
    a_speed = s;
}
float audio_speed(void) { return a_speed; }

double audio_duration(void) { return a_duration; }
uint32_t audio_sample_rate(void) { return a_rate; }
uint32_t audio_channels(void) { return a_channels; }

double audio_position(void) {
    if (a_status != 2) return 0;
#if AUDIO_USE_SDL
    uint32_t queued = sdl_dev ? SDL_GetQueuedAudioSize(sdl_dev) : 0;
#elif AUDIO_USE_SWITCH
    uint32_t queued = __atomic_load_n(&sw_queued_bytes, __ATOMIC_ACQUIRE);
#else
    uint32_t queued = win_queued_bytes();
#endif
    uint64_t played_bytes = __atomic_load_n(&total_queued_bytes, __ATOMIC_ACQUIRE);
    if (queued < played_bytes) played_bytes -= queued;
    else played_bytes = 0;
    uint64_t anchor = __atomic_load_n(&speed_anchor_bytes, __ATOMIC_ACQUIRE);
    uint64_t delta_bytes = (played_bytes > anchor) ? (played_bytes - anchor) : 0;
    double p = base_sec + ((double)delta_bytes / (4.0 * OUT_RATE)) * (double)a_speed;
    if (p < 0) p = 0;
    if (a_duration > 0 && p > a_duration) p = a_duration;
    return p;
}

int audio_status(void) { return a_status; }

int audio_finished(void) {
    if (a_status != 2) return 0;
#if AUDIO_USE_SDL
    uint32_t queued = sdl_dev ? SDL_GetQueuedAudioSize(sdl_dev) : 0;
#elif AUDIO_USE_SWITCH
    uint32_t queued = __atomic_load_n(&sw_queued_bytes, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&sw_hold_reset, __ATOMIC_ACQUIRE)) return 0;
#else
    uint32_t queued = win_queued_bytes();
#endif
    return (dec_eof && ring_count() == 0 && queued == 0) ? 1 : 0;
}

void audio_pump(void) {
    if (a_status != 2 || a_paused) return;
#if AUDIO_USE_SWITCH
    return;
#elif AUDIO_USE_SDL
    if (!sdl_dev) return;
    uint32_t queued = SDL_GetQueuedAudioSize(sdl_dev);
    if (queued >= QUEUE_TARGET) return;
    int total_want = (int)((QUEUE_TARGET - queued) / 4);
    do {
        int want = total_want > 4096 ? 4096 : total_want;
        int16_t buf[4096 * 2];
        plat_mutex_lock(&ringmtx);
        uint64_t avail = ring_count();
        if ((uint64_t)want > avail) want = (int)avail;
        float vol = a_volume;
        for (int i = 0; i < want; i++) {
            uint64_t idx = __atomic_load_n(&ring_r, __ATOMIC_RELAXED) % (uint64_t)RING_FRAMES;
            buf[i * 2 + 0] = (int16_t)(ring[(size_t)idx * 2 + 0] * vol);
            buf[i * 2 + 1] = (int16_t)(ring[(size_t)idx * 2 + 1] * vol);
            __atomic_store_n(&ring_r, __atomic_load_n(&ring_r, __ATOMIC_RELAXED) + 1, __ATOMIC_RELEASE);
        }
        plat_mutex_unlock(&ringmtx);
        if (want <= 0) break;

        SDL_QueueAudio(sdl_dev, buf, (Uint32)want * 4);
        __atomic_fetch_add(&total_queued_bytes, (uint64_t)want * 4ULL, __ATOMIC_RELEASE);

        uint64_t sw = __atomic_load_n(&spec_w, __ATOMIC_RELAXED);
        for (int i = 0; i < want; i++) {
            uint64_t w = sw % (uint64_t)SPEC_N;
            spec_hist[(size_t)w * 2 + 0] = buf[i * 2 + 0];
            spec_hist[(size_t)w * 2 + 1] = buf[i * 2 + 1];
            sw++;
        }
        __atomic_store_n(&spec_w, sw, __ATOMIC_RELEASE);
    } while (0);
#else
    if (!hwo) return;
    for (int b = 0; b < WIN_BUFS; b++) {
        if ((whdr[b].dwFlags & WHDR_PREPARED) && !(whdr[b].dwFlags & WHDR_DONE)) continue;
        if (win_queued_bytes() >= QUEUE_TARGET * 2) break;
        if (whdr[b].dwFlags & WHDR_PREPARED) {
            waveOutUnprepareHeader(hwo, &whdr[b], sizeof(WAVEHDR));
        }

        plat_mutex_lock(&ringmtx);
        uint64_t avail = ring_count();
        int want = WIN_BUF_FRAMES;
        if ((uint64_t)want > avail) want = (int)avail;
        float vol = a_volume;
        int16_t* dst = wbuf[b];
        for (int i = 0; i < want; i++) {
            uint64_t idx = __atomic_load_n(&ring_r, __ATOMIC_RELAXED) % (uint64_t)RING_FRAMES;
            dst[i * 2 + 0] = (int16_t)(ring[(size_t)idx * 2 + 0] * vol);
            dst[i * 2 + 1] = (int16_t)(ring[(size_t)idx * 2 + 1] * vol);
            __atomic_store_n(&ring_r, __atomic_load_n(&ring_r, __ATOMIC_RELAXED) + 1, __ATOMIC_RELEASE);
        }
        plat_mutex_unlock(&ringmtx);
        if (want <= 0) { whdr[b].dwFlags = WHDR_DONE; break; }

        memset(&whdr[b], 0, sizeof(WAVEHDR));
        whdr[b].lpData = (LPSTR)dst;
        whdr[b].dwBufferLength = (DWORD)(want * 4);
        waveOutPrepareHeader(hwo, &whdr[b], sizeof(WAVEHDR));
        waveOutWrite(hwo, &whdr[b], sizeof(WAVEHDR));
        __atomic_fetch_add(&total_queued_bytes, (uint64_t)want * 4ULL, __ATOMIC_RELEASE);

        uint64_t sw = __atomic_load_n(&spec_w, __ATOMIC_RELAXED);
        for (int i = 0; i < want; i++) {
            uint64_t w = sw % (uint64_t)SPEC_N;
            spec_hist[(size_t)w * 2 + 0] = dst[i * 2 + 0];
            spec_hist[(size_t)w * 2 + 1] = dst[i * 2 + 1];
            sw++;
        }
        __atomic_store_n(&spec_w, sw, __ATOMIC_RELEASE);
    }
#endif
}

// ---------------- spectrum ----------------
void audio_get_spectrum(float out[28]) {
    if (a_paused || a_status != 2) {
        memset(out, 0, sizeof(float) * 28);
        return;
    }
    static float cc_tbl[28];
    static float hann[SPEC_N];
    static int inited = 0;
    if (!inited) {
        double f = 60.0;
        for (int i = 0; i < 28; i++) {
            double k = 2.0 * M_PI * f / (double)OUT_RATE;
            cc_tbl[i] = (float)(2.0 * cos(k));
            f *= pow(12000.0 / 60.0, 1.0 / 27.0);
        }
        for (int n = 0; n < SPEC_N; n++) {
            hann[n] = (float)(0.5 * (1.0 - cos(2.0 * M_PI * n / (double)(SPEC_N - 1)))) * (1.0f / 65536.0f);
        }
        inited = 1;
    }
    float x[SPEC_N];
    uint64_t sw = __atomic_load_n(&spec_w, __ATOMIC_ACQUIRE);
    for (int n = 0; n < SPEC_N; n++) {
        uint64_t ridx = (sw + (uint64_t)(SPEC_N - 1 - n)) % (uint64_t)SPEC_N;
        float l = (float)spec_hist[(size_t)ridx * 2 + 0];
        float r = (float)spec_hist[(size_t)ridx * 2 + 1];
        x[n] = (l + r) * hann[n];
    }
    for (int b = 0; b < 28; b++) {
        float cc = cc_tbl[b];
        float s1 = 0.0f, s2 = 0.0f;
        for (int n = 0; n < SPEC_N; n++) {
            float s0 = x[n] + cc * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        float power = s1 * s1 + s2 * s2 - cc * s1 * s2;
        float v = power > 0.0f ? (sqrtf(power) * 400.0f) : 0.0f;
        if (v > 1.0f) v = 1.0f;
        out[b] = v;
    }
}

// ---------------- diagnostics ----------------
void audio_get_diag(char* buf, size_t cap) {
#if AUDIO_USE_SDL
    uint32_t queued = sdl_dev ? SDL_GetQueuedAudioSize(sdl_dev) : 0;
    const char* drv = "SDL2";
#elif AUDIO_USE_SWITCH
    uint32_t queued = __atomic_load_n(&sw_queued_bytes, __ATOMIC_ACQUIRE);
    const char* drv = "libnx audout";
#else
    uint32_t queued = win_queued_bytes();
    const char* drv = "WinMM";
#endif
    const char* st = a_status == 0 ? "IDLE" : a_status == 1 ? "OPENING" : a_status == 2 ? "READY" : "FAILED";
    snprintf(buf, cap,
        "%s Init=%d 设备=%d 线程=%d\n"
        "状态=%s  解码块=%lu\n"
        "队列=%u B  环形=%lu 帧\n"
        "时长=%.1fs 已播放=%.1fs\n"
        "重采样率=%u  声道=%u\n"
        "%s",
        drv, diag_sdl_init, diag_dev_open, diag_thread,
        st, (unsigned long)diag_decoded_chunks,
        (unsigned)queued, (unsigned long)ring_count(),
        (double)a_duration, audio_position(),
        (unsigned)a_rate, (unsigned)dec.channels,
        diag_last_error[0] ? diag_last_error : "");
}
