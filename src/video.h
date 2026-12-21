#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Orpheus Multi-Format Video Decoder Engine
 *   Windows: Media Foundation (hardware-accelerated MP4/MOV/M4V/MKV/WebM/AVI/WMV/TS/MPG)
 *            + automatic FFmpeg pipe fallback (FLV/RMVB/OGV/VOB/HEVC/AV1/AC3/etc.)
 *   macOS / Linux: FFmpeg raw RGBA pipe synced to master audio clock
 *   Switch: clean stub (no external deps)
 * ============================================================================ */

int  video_init(void);
void video_exit(void);

/* Open a video file asynchronously on the video decode thread. Returns 0 on command queued. */
int  video_open(const char* path);
void video_close(void);

/* Seek video stream to target second; displays preview frame immediately even when paused. */
void video_seek(double sec);

/* Update synchronization clock once per UI frame.
 * audio_ready != 0 locks video PTS to audio_pos; otherwise uses internal monotonic clock (silent videos). */
void video_sync(double audio_pos, int audio_ready, int paused, float speed);

/* Lock latest decoded RGBA8888 frame for blitting onto the 16:9 Onyx Stage.
 * Returns 1 if a valid frame is available (must call video_unlock_frame when done). */
int  video_lock_frame(const uint32_t** out_px, int* out_w, int* out_h);
void video_unlock_frame(void);

int    video_is_active(void);       /* 1 if a video file is opened/opening/ready */
int    video_has_frame(void);       /* 1 if at least one video frame has been decoded */
int    video_is_ready(void);        /* 1 if stream opened successfully */
int    video_finished(void);        /* 1 if silent/standalone video reached EOF */
double video_duration(void);        /* seconds (from container/MF/FFmpeg) */
double video_position(void);        /* seconds (current video clock / PTS) */
int    video_src_width(void);
int    video_src_height(void);
float  video_fps(void);
const char* video_backend_name(void); /* "Media Foundation" / "FFmpeg" / "None" */
void   video_get_diag(char* buf, size_t cap);

/* Synchronous 16:9 poster thumbnail extractor (e.g. 264x148 RGBA) for library rows.
 * Returns 1 on success and writes duration into out_dur if non-NULL. */
int video_extract_thumb(const char* path, uint32_t* dst_rgba, int dst_w, int dst_h, double* out_dur);

#ifdef __cplusplus
}
#endif
