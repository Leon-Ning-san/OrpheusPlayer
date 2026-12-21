#pragma once
#include <stdint.h>
#include <stddef.h>
#include "draw.h"
#include "onyx_tokens.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Color helpers ---- */
uint32_t onyx_mix_col(uint32_t a, uint32_t b, float t);
uint32_t onyx_with_a(uint32_t col, uint8_t a);

/* ---- 16:9 Procedural Flat Saturated Posters (7 Onyx Hue Themes) ---- */
/* Renders a flat 16:9 poster with diagonal two-stop ground + bold cropped motif.
 * dst must hold w * h uint32_t RGBA pixels. */
void onyx_render_poster(uint32_t* dst, int w, int h, int hue_idx);

/* Center-crop or aspect-fit any RGBA image into a 16:9 buffer (cover mode if crop_cover != 0). */
void onyx_fit_16x9(const uint32_t* src, int sw, int sh, uint32_t* dst, int dw, int dh, int crop_cover);

/* ---- Surfaces & Cards ---- */
/* Vertical 3-stop Hue Card (30pt continuous corners, zero shadow/border). */
void onyx_draw_hue_card(Canvas* c, int x, int y, int w, int h, int r, int hue_idx);

/* Bottom 144pt vertical fade: transparent at top -> solid page col from midpoint down. */
void onyx_draw_bottom_fade(Canvas* c, int x, int y, int w, int h, uint32_t page_col);

/* ---- Thumbnail Badge (bottom-right 72% black 5pt radius) ---- */
void onyx_draw_thumb_badge(Canvas* c, Font* f, int tx, int ty, int tw, int th, const char* text);

/* ---- Signature Notched Rail (Progress & Tally) ---- */
/* Progress mode: segments split by gap, reached in accent (#FFFFFF), unreached in lift (#3D3C41).
 * If weights != NULL, uses seg_count proportional weights; otherwise equal segments.
 * draw_knob != 0 draws a 14pt white scrubber dot at current position. */
void onyx_draw_notched_rail(Canvas* c, int x, int y, int w, int h, int gap,
                            int seg_count, const float* weights, float frac,
                            int draw_knob, uint32_t col_reached, uint32_t col_rest);

/* Tally mode: first done_count of total_count segments are wholly col_reached. */
void onyx_draw_tally_rail(Canvas* c, int x, int y, int w, int h, int gap,
                          int done_count, int total_count,
                          uint32_t col_reached, uint32_t col_rest);

/* ---- Dotted Slider (46pt full or 30pt compact) ---- */
void onyx_draw_dotted_slider(Canvas* c, Font* f, int x, int y, int w, int h,
                             float frac, const char* knob_label,
                             int compact, int has_end_glyphs,
                             const OnyxPalette* pal);

/* ---- Pill Tag & Count Pill ---- */
/* White capsule with black 10.5pt heavy label; returns drawn width. */
int onyx_draw_pill_tag(Canvas* c, Font* f, int x, int y, const char* label, const OnyxPalette* pal);

/* 40x30 #2E2E31 capsule with 13pt Ink-2 label (e.g. "+5"). */
void onyx_draw_count_pill(Canvas* c, Font* f, int x, int y, int w, int h, const char* label, const OnyxPalette* pal);

/* ---- Status Disc (28pt, Step Row leading indicator) ---- */
/* state: 0=todo (sheet + number), 1=current (key + play glyph), 2=done (white + black check). */
void onyx_draw_status_disc(Canvas* c, Font* f, int cx, int cy, int state, int number, const OnyxPalette* pal);

/* ---- 7-Bar Monochrome Chart ---- */
void onyx_draw_bar_chart(Canvas* c, Font* f, int x, int y, int w, int max_bar_h,
                         int count, const int* values, const char* const* labels,
                         int active_idx, const OnyxPalette* pal);

/* ---- Heavy Filled Onyx Glyphs ---- */
void onyx_ico_play(Canvas* c, int cx, int cy, int r, uint32_t col);
void onyx_ico_pause(Canvas* c, int cx, int cy, int r, uint32_t col);
void onyx_ico_prev(Canvas* c, int cx, int cy, int r, uint32_t col);
void onyx_ico_next(Canvas* c, int cx, int cy, int r, uint32_t col);
void onyx_ico_dbl_chev_l(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_dbl_chev_r(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_chev_l(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_chev_d(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_check(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_plus(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_close(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_refresh(Canvas* c, int cx, int cy, int r, uint32_t col);
void onyx_ico_expand(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_repeat(Canvas* c, int cx, int cy, int sz, uint32_t col, int one);
void onyx_ico_shuffle(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_video(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_queue(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_bars(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_disc_stage(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_sliders(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_cloud(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_grip(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_heart(Canvas* c, int cx, int cy, int sz, uint32_t col, int filled);
void onyx_ico_folder(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_search(Canvas* c, int cx, int cy, int r, uint32_t col);
void onyx_ico_speaker(Canvas* c, int cx, int cy, int sz, uint32_t col, int muted);
void onyx_ico_lyrics(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_dots_more(Canvas* c, int cx, int cy, int sz, uint32_t col);
void onyx_ico_download(Canvas* c, int cx, int cy, int sz, uint32_t col, int done);

#ifdef __cplusplus
}
#endif
