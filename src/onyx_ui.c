#include "onyx_ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline float o_clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
static inline int o_clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
static inline uint8_t o_u8(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

uint32_t onyx_mix_col(uint32_t a, uint32_t b, float t) {
    t = o_clampf(t, 0.0f, 1.0f);
    uint32_t ar = a & 0xFFu, ag = (a >> 8) & 0xFFu, ab = (a >> 16) & 0xFFu;
    uint32_t br = b & 0xFFu, bg = (b >> 8) & 0xFFu, bb = (b >> 16) & 0xFFu;
    return COL(
        (uint8_t)(ar + ((float)br - (float)ar) * t + 0.5f),
        (uint8_t)(ag + ((float)bg - (float)ag) * t + 0.5f),
        (uint8_t)(ab + ((float)bb - (float)ab) * t + 0.5f),
        255);
}

uint32_t onyx_with_a(uint32_t col, uint8_t a) {
    return (col & 0x00FFFFFFu) | ((uint32_t)a << 24);
}

/* ============================================================================
 * 16:9 Procedural Flat Saturated Posters (DESIGN.md §2 & §4)
 * Each poster owns a diagonal two-stop ground plus ONE bold cropped motif.
 * ============================================================================ */
static void poster_blend_px(uint32_t* dst, int w, int h, int x, int y, uint32_t col, float cov) {
    if (x < 0 || y < 0 || x >= w || y >= h || cov <= 0.001f) return;
    if (cov >= 0.999f) {
        dst[(size_t)y * w + x] = col | 0xFF000000u;
        return;
    }
    uint32_t d = dst[(size_t)y * w + x];
    uint32_t a = (uint32_t)(cov * 255.0f + 0.5f);
    uint32_t na = 255u - a;
    uint32_t rb = ((col & 0x00FF00FFu) * a + (d & 0x00FF00FFu) * na) >> 8;
    uint32_t g  = ((col & 0x0000FF00u) * a + (d & 0x0000FF00u) * na) >> 8;
    dst[(size_t)y * w + x] = 0xFF000000u | (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
}

static void poster_disc(uint32_t* dst, int w, int h, float cx, float cy, float r, uint32_t col) {
    int x0 = o_clampi((int)floorf(cx - r - 2.0f), 0, w - 1);
    int x1 = o_clampi((int)ceilf(cx + r + 2.0f),  0, w - 1);
    int y0 = o_clampi((int)floorf(cy - r - 2.0f), 0, h - 1);
    int y1 = o_clampi((int)ceilf(cy + r + 2.0f),  0, h - 1);
    for (int y = y0; y <= y1; ++y) {
        float dy = (float)y + 0.5f - cy;
        for (int x = x0; x <= x1; ++x) {
            float dx = (float)x + 0.5f - cx;
            float d = sqrtf(dx * dx + dy * dy);
            float cov = r - d + 0.5f;
            if (cov > 0.0f) poster_blend_px(dst, w, h, x, y, col, o_clampf(cov, 0.0f, 1.0f));
        }
    }
}

static void poster_rrect(uint32_t* dst, int w, int h, float rx, float ry, float rw, float rh, float rad, uint32_t col) {
    if (rw <= 0.0f || rh <= 0.0f) return;
    if (rad > rw * 0.5f) rad = rw * 0.5f;
    if (rad > rh * 0.5f) rad = rh * 0.5f;
    int x0 = o_clampi((int)floorf(rx - 1.0f), 0, w - 1);
    int x1 = o_clampi((int)ceilf(rx + rw + 1.0f), 0, w - 1);
    int y0 = o_clampi((int)floorf(ry - 1.0f), 0, h - 1);
    int y1 = o_clampi((int)ceilf(ry + rh + 1.0f), 0, h - 1);
    float cx = rx + rw * 0.5f, cy = ry + rh * 0.5f;
    float hx = rw * 0.5f - rad, hy = rh * 0.5f - rad;
    for (int y = y0; y <= y1; ++y) {
        float py = fabsf((float)y + 0.5f - cy) - hy;
        float qy = py > 0.0f ? py : 0.0f;
        for (int x = x0; x <= x1; ++x) {
            float px = fabsf((float)x + 0.5f - cx) - hx;
            float qx = px > 0.0f ? px : 0.0f;
            float inside = px > py ? px : py;
            float dist = sqrtf(qx * qx + qy * qy) + (inside < 0.0f ? inside : 0.0f) - rad;
            float cov = 0.5f - dist;
            if (cov > 0.0f) poster_blend_px(dst, w, h, x, y, col, o_clampf(cov, 0.0f, 1.0f));
        }
    }
}

static float poster_seg_dist(float px, float py, float ax, float ay, float bx, float by) {
    float vx = bx - ax, vy = by - ay;
    float wx = px - ax, wy = py - ay;
    float c1 = vx * wx + vy * wy;
    if (c1 <= 0.0f) return sqrtf(wx * wx + wy * wy);
    float c2 = vx * vx + vy * vy;
    if (c2 <= c1) {
        float dx = px - bx, dy = py - by;
        return sqrtf(dx * dx + dy * dy);
    }
    float t = c1 / c2;
    float dx = px - (ax + t * vx), dy = py - (ay + t * vy);
    return sqrtf(dx * dx + dy * dy);
}

static void poster_capsule_line(uint32_t* dst, int w, int h, float ax, float ay, float bx, float by, float r, uint32_t col) {
    float minx = (ax < bx ? ax : bx) - r - 2.0f;
    float maxx = (ax > bx ? ax : bx) + r + 2.0f;
    float miny = (ay < by ? ay : by) - r - 2.0f;
    float maxy = (ay > by ? ay : by) + r + 2.0f;
    int x0 = o_clampi((int)floorf(minx), 0, w - 1);
    int x1 = o_clampi((int)ceilf(maxx),  0, w - 1);
    int y0 = o_clampi((int)floorf(miny), 0, h - 1);
    int y1 = o_clampi((int)ceilf(maxy),  0, h - 1);
    for (int y = y0; y <= y1; ++y) {
        float py = (float)y + 0.5f;
        for (int x = x0; x <= x1; ++x) {
            float d = poster_seg_dist((float)x + 0.5f, py, ax, ay, bx, by);
            float cov = r - d + 0.5f;
            if (cov > 0.0f) poster_blend_px(dst, w, h, x, y, col, o_clampf(cov, 0.0f, 1.0f));
        }
    }
}

static void poster_tri(uint32_t* dst, int w, int h,
                       float x0, float y0, float x1, float y1, float x2, float y2, uint32_t col) {
    float minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
    float maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
    float miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    float maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    int ix0 = o_clampi((int)floorf(minx) - 1, 0, w - 1);
    int ix1 = o_clampi((int)ceilf(maxx) + 1,  0, w - 1);
    int iy0 = o_clampi((int)floorf(miny) - 1, 0, h - 1);
    int iy1 = o_clampi((int)ceilf(maxy) + 1,  0, h - 1);
    float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (fabsf(area) < 1e-4f) return;
    float sgn = area > 0.0f ? 1.0f : -1.0f;
    for (int y = iy0; y <= iy1; ++y) {
        for (int x = ix0; x <= ix1; ++x) {
            int hit = 0;
            for (int sy = 0; sy < 2; ++sy) {
                float py = (float)y + (sy ? 0.75f : 0.25f);
                for (int sx = 0; sx < 2; ++sx) {
                    float px = (float)x + (sx ? 0.75f : 0.25f);
                    float e0 = ((x1 - x0) * (py - y0) - (y1 - y0) * (px - x0)) * sgn;
                    float e1 = ((x2 - x1) * (py - y1) - (y2 - y1) * (px - x1)) * sgn;
                    float e2 = ((x0 - x2) * (py - y2) - (y0 - y2) * (px - x2)) * sgn;
                    if (e0 >= 0.0f && e1 >= 0.0f && e2 >= 0.0f) hit++;
                }
            }
            if (hit > 0) poster_blend_px(dst, w, h, x, y, col, (float)hit * 0.25f);
        }
    }
}

void onyx_render_poster(uint32_t* dst, int w, int h, int hue_idx) {
    if (!dst || w <= 0 || h <= 0) return;
    const OnyxPosterTheme* th = onyx_poster_theme(hue_idx);
    const float inv_wh = 1.0f / (float)(w + h);

    /* Diagonal two-stop flat ground */
    for (int y = 0; y < h; ++y) {
        uint32_t* row = dst + (size_t)y * w;
        for (int x = 0; x < w; ++x) {
            float t = (float)(x + y) * inv_wh;
            row[x] = onyx_mix_col(th->g0, th->g1, t);
        }
    }

    const float fw = (float)w, fh = (float)h;
    const float sc = fh / 148.0f; /* canonical 264x148 scale */

    switch (th->motif) {
    case 0: {
        /* Vermilion: deep cropped sun disc top-right + 4 wavy staff ribbons + note dots */
        poster_disc(dst, w, h, fw * 0.72f, fh * 0.36f, fh * 0.27f, th->m1);
        for (int line = 0; line < 4; ++line) {
            float y_base = fh * (0.58f + (float)line * 0.11f);
            float amp = fh * 0.048f;
            float thick = 1.55f * sc;
            for (int x = 0; x < w; ++x) {
                float u = (float)x / fw;
                float wy = y_base + sinf(u * 6.4f + (float)line * 0.55f) * amp + u * fh * 0.06f;
                int y0 = o_clampi((int)floorf(wy - thick - 1.5f), 0, h - 1);
                int y1 = o_clampi((int)ceilf(wy + thick + 1.5f),  0, h - 1);
                for (int y = y0; y <= y1; ++y) {
                    float cov = thick - fabsf((float)y + 0.5f - wy) + 0.5f;
                    if (cov > 0.0f) poster_blend_px(dst, w, h, x, y, th->m0, o_clampf(cov, 0.0f, 1.0f));
                }
            }
        }
        /* Crisp note dots sitting on the waves */
        static const float nx[5] = { 0.13f, 0.27f, 0.40f, 0.54f, 0.86f };
        static const int   nl[5] = { 2, 1, 2, 0, 3 };
        for (int i = 0; i < 5; ++i) {
            float u = nx[i];
            int ln = nl[i];
            float cy = fh * (0.58f + (float)ln * 0.11f) + sinf(u * 6.4f + (float)ln * 0.55f) * fh * 0.048f + u * fh * 0.06f;
            poster_disc(dst, w, h, fw * u, cy, 4.8f * sc, th->m0);
        }
        break;
    }
    case 1: {
        /* Navy: row of varied-height rounded bars anchored to bottom, two highlighted in gold + sun dot */
        poster_disc(dst, w, h, fw * 0.16f, fh * 0.26f, fh * 0.075f, th->m0);
        static const float heights[9] = { 0.42f, 0.58f, 0.78f, 0.64f, 0.86f, 0.52f, 0.72f, 0.48f, 0.36f };
        const int nbars = 9;
        float pad = fw * 0.07f;
        float span = fw - pad * 2.0f;
        float step = span / (float)nbars;
        float bw = step * 0.56f;
        for (int i = 0; i < nbars; ++i) {
            float bh = fh * heights[i];
            float bx = pad + (float)i * step + (step - bw) * 0.5f;
            uint32_t bc = (i == 2 || i == 6) ? th->m0 : th->m1;
            poster_rrect(dst, w, h, bx, fh - bh + 4.0f * sc, bw, bh + 8.0f * sc, bw * 0.45f, bc);
        }
        break;
    }
    case 2: {
        /* Teal: diagonal rain strokes + glowing moon disc top-right + subtle bottom shore */
        poster_disc(dst, w, h, fw * 0.78f, fh * 0.27f, fh * 0.15f, th->m0);
        for (int r = 0; r < 5; ++r) {
            for (int c = 0; c < 6; ++c) {
                float sx = fw * (0.06f + (float)c * 0.15f + (float)(r & 1) * 0.06f);
                float sy = fh * (0.10f + (float)r * 0.19f);
                if (sx > fw * 0.64f && sy < fh * 0.42f) continue;
                poster_capsule_line(dst, w, h, sx, sy, sx - 9.0f * sc, sy + 14.0f * sc, 1.8f * sc, th->m1);
            }
        }
        poster_rrect(dst, w, h, -10.0f, fh * 0.78f, fw + 20.0f, fh * 0.30f, 18.0f * sc, onyx_mix_col(th->g1, COL(0,0,0,255), 0.28f));
        break;
    }
    case 3: {
        /* Sun: 3 crisp navy sails over soft warm lower wave */
        poster_rrect(dst, w, h, -12.0f, fh * 0.70f, fw + 24.0f, fh * 0.36f, 20.0f * sc, th->m1);
        poster_tri(dst, w, h, fw * 0.22f, fh * 0.24f, fw * 0.14f, fh * 0.65f, fw * 0.31f, fh * 0.65f, th->m0);
        poster_tri(dst, w, h, fw * 0.49f, fh * 0.16f, fw * 0.38f, fh * 0.65f, fw * 0.60f, fh * 0.65f, th->m0);
        poster_tri(dst, w, h, fw * 0.77f, fh * 0.28f, fw * 0.69f, fh * 0.65f, fw * 0.85f, fh * 0.65f, th->m0);
        poster_rrect(dst, w, h, fw * 0.13f, fh * 0.68f, fw * 0.20f, 6.0f * sc, 3.0f * sc, th->m0);
        poster_rrect(dst, w, h, fw * 0.37f, fh * 0.68f, fw * 0.24f, 6.0f * sc, 3.0f * sc, th->m0);
        poster_rrect(dst, w, h, fw * 0.68f, fh * 0.68f, fw * 0.18f, 6.0f * sc, 3.0f * sc, th->m0);
        break;
    }
    case 4: {
        /* Violet: concentric thin rings radiating from bottom-left corner + orbit dots */
        float cx = fw * 0.08f, cy = fh * 0.94f;
        float thick = 1.6f * sc;
        for (int ring = 1; ring <= 5; ++ring) {
            float rad = fh * (0.24f * (float)ring);
            for (int y = 0; y < h; ++y) {
                float dy = (float)y + 0.5f - cy;
                for (int x = 0; x < w; ++x) {
                    float dx = (float)x + 0.5f - cx;
                    float d = fabsf(sqrtf(dx * dx + dy * dy) - rad);
                    float cov = thick - d + 0.5f;
                    if (cov > 0.0f) poster_blend_px(dst, w, h, x, y, th->m1, o_clampf(cov, 0.0f, 1.0f));
                }
            }
        }
        poster_disc(dst, w, h, fw * 0.38f, fh * 0.56f, 6.5f * sc, th->m0);
        poster_disc(dst, w, h, fw * 0.62f, fh * 0.28f, 8.5f * sc, th->m2);
        poster_disc(dst, w, h, fw * 0.78f, fh * 0.62f, 5.0f * sc, th->m0);
        break;
    }
    case 5: {
        /* Bone: ascending staircase of blocks + vermilion sun dot top-left */
        poster_disc(dst, w, h, fw * 0.20f, fh * 0.27f, fh * 0.105f, th->m2);
        const int steps = 7;
        float sx0 = fw * 0.10f;
        float sw = (fw * 0.80f) / (float)steps;
        float bw = sw * 0.74f;
        for (int i = 0; i < steps; ++i) {
            float bh = fh * (0.16f + (float)i * 0.115f);
            float bx = sx0 + (float)i * sw;
            uint32_t bc = (i == steps - 2) ? th->m2 : ((i & 1) ? th->m1 : th->m0);
            poster_rrect(dst, w, h, bx, fh - bh + 4.0f * sc, bw, bh + 8.0f * sc, 5.0f * sc, bc);
        }
        break;
    }
    default: {
        /* Pink: two large overlapping cropped discs */
        poster_disc(dst, w, h, fw * 0.36f, fh * 0.50f, fh * 0.33f, th->m0);
        poster_disc(dst, w, h, fw * 0.63f, fh * 0.50f, fh * 0.33f, th->m1);
        /* Intersection shade for crisp modernist overlap */
        float c1x = fw * 0.36f, c2x = fw * 0.63f, cy = fh * 0.50f, r = fh * 0.33f;
        uint32_t inter = onyx_mix_col(th->m0, th->g1, 0.36f);
        for (int y = 0; y < h; ++y) {
            float dy = (float)y + 0.5f - cy;
            for (int x = 0; x < w; ++x) {
                float px = (float)x + 0.5f;
                float d1 = r - sqrtf((px - c1x) * (px - c1x) + dy * dy) + 0.5f;
                float d2 = r - sqrtf((px - c2x) * (px - c2x) + dy * dy) + 0.5f;
                float cov = d1 < d2 ? d1 : d2;
                if (cov > 0.0f) poster_blend_px(dst, w, h, x, y, inter, o_clampf(cov, 0.0f, 1.0f));
            }
        }
        break;
    }
    }
}

void onyx_fit_16x9(const uint32_t* src, int sw, int sh, uint32_t* dst, int dw, int dh, int crop_cover) {
    if (!src || !dst || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    if (crop_cover) {
        float src_ar = (float)sw / (float)sh;
        float dst_ar = (float)dw / (float)dh;
        int sx0 = 0, sy0 = 0, cw = sw, ch = sh;
        if (src_ar > dst_ar) {
            cw = o_clampi((int)((float)sh * dst_ar + 0.5f), 1, sw);
            sx0 = (sw - cw) / 2;
        } else {
            ch = o_clampi((int)((float)sw / dst_ar + 0.5f), 1, sh);
            sy0 = (sh - ch) / 2;
        }
        if (sx0 == 0 && sy0 == 0 && cw == sw && ch == sh) {
            resample_bilinear(src, sw, sh, dst, dw, dh);
        } else {
            uint32_t* tmp = (uint32_t*)malloc((size_t)cw * (size_t)ch * 4);
            if (!tmp) {
                resample_bilinear(src, sw, sh, dst, dw, dh);
                return;
            }
            for (int y = 0; y < ch; ++y) {
                memcpy(tmp + (size_t)y * cw, src + (size_t)(sy0 + y) * sw + sx0, (size_t)cw * 4);
            }
            resample_bilinear(tmp, cw, ch, dst, dw, dh);
            free(tmp);
        }
    } else {
        /* Letterbox fit on true black */
        size_t total = (size_t)dw * (size_t)dh;
        for (size_t i = 0; i < total; ++i) dst[i] = ONYX_COL_PAGE;
        float src_ar = (float)sw / (float)sh;
        float dst_ar = (float)dw / (float)dh;
        int rw = dw, rh = dh;
        if (src_ar > dst_ar) rh = o_clampi((int)((float)dw / src_ar + 0.5f), 1, dh);
        else                 rw = o_clampi((int)((float)dh * src_ar + 0.5f), 1, dw);
        int ox = (dw - rw) / 2;
        int oy = (dh - rh) / 2;
        uint32_t* tmp = (uint32_t*)malloc((size_t)rw * (size_t)rh * 4);
        if (!tmp) return;
        resample_bilinear(src, sw, sh, tmp, rw, rh);
        for (int y = 0; y < rh; ++y) {
            memcpy(dst + (size_t)(oy + y) * dw + ox, tmp + (size_t)y * rw, (size_t)rw * 4);
        }
        free(tmp);
    }
}

/* ============================================================================
 * Hue Card Surface (30pt radius, vertical 3-stop hue ramp: 0% -> 52% -> 100%)
 * ============================================================================ */
void onyx_draw_hue_card(Canvas* c, int x, int y, int w, int h, int r, int hue_idx) {
    if (!c || !c->px || w <= 0 || h <= 0) return;
    const OnyxPosterTheme* th = onyx_poster_theme(hue_idx);
    const float sc = (c->s > 0.1f) ? c->s : 1.0f;
    int px0 = (int)floorf((float)x * sc + 0.5f);
    int py0 = (int)floorf((float)y * sc + 0.5f);
    int pw  = (int)floorf((float)w * sc + 0.5f);
    int ph  = (int)floorf((float)h * sc + 0.5f);
    int pr  = (int)floorf((float)r * sc + 0.5f);
    if (pw <= 0 || ph <= 0) return;
    if (pr > pw / 2) pr = pw / 2;
    if (pr > ph / 2) pr = ph / 2;

    int cx0 = c->clip_x0, cy0 = c->clip_y0, cx1 = c->clip_x1, cy1 = c->clip_y1;
    if (cx0 == 0 && cy0 == 0 && cx1 == 0 && cy1 == 0) { cx1 = c->w; cy1 = c->h; }
    cx0 = o_clampi(cx0, 0, c->w); cy0 = o_clampi(cy0, 0, c->h);
    cx1 = o_clampi(cx1, 0, c->w); cy1 = o_clampi(cy1, 0, c->h);

    int iy0 = py0 < cy0 ? cy0 : py0;
    int iy1 = (py0 + ph > cy1) ? cy1 : (py0 + ph);
    int ix0 = px0 < cx0 ? cx0 : px0;
    int ix1 = (px0 + pw > cx1) ? cx1 : (px0 + pw);
    if (ix1 <= ix0 || iy1 <= iy0) return;

    float inv_ph = (ph > 1) ? (1.0f / (float)(ph - 1)) : 0.0f;
    float r_f = (float)pr;

    for (int py = iy0; py < iy1; ++py) {
        int ly = py - py0;
        float u = (float)ly * inv_ph;
        uint32_t col;
        if (u <= 0.52f) col = onyx_mix_col(th->hc0, th->hc1, u / 0.52f);
        else            col = onyx_mix_col(th->hc1, th->hc2, (u - 0.52f) / 0.48f);

        int dy_c = 0;
        if (ly < pr) dy_c = pr - ly;
        else if (ly >= ph - pr) dy_c = ly - (ph - 1 - pr);

        uint32_t* drow = c->px + (size_t)py * c->w;
        if (dy_c == 0) {
            for (int px = ix0; px < ix1; ++px) drow[px] = col;
            continue;
        }
        int mid_s = (px0 + pr > ix0) ? (px0 + pr) : ix0;
        int mid_e = (px0 + pw - pr < ix1) ? (px0 + pw - pr) : ix1;
        for (int px = mid_s; px < mid_e; ++px) drow[px] = col;

        for (int px = ix0; px < mid_s && px < ix1; ++px) {
            float dx = (float)(px0 + pr - px);
            float d = sqrtf(dx * dx + (float)(dy_c * dy_c));
            float cov = r_f - d + 0.5f;
            if (cov >= 1.0f) drow[px] = col;
            else if (cov > 0.0f) {
                uint32_t a = (uint32_t)(cov * 255.0f + 0.5f);
                uint32_t na = 255u - a;
                uint32_t d0 = drow[px];
                uint32_t rb = ((col & 0x00FF00FFu) * a + (d0 & 0x00FF00FFu) * na) >> 8;
                uint32_t g  = ((col & 0x0000FF00u) * a + (d0 & 0x0000FF00u) * na) >> 8;
                drow[px] = 0xFF000000u | (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
            }
        }
        int rstart = (mid_e > ix0) ? mid_e : ix0;
        for (int px = rstart; px < ix1; ++px) {
            float dx = (float)(px - (px0 + pw - 1 - pr));
            float d = sqrtf(dx * dx + (float)(dy_c * dy_c));
            float cov = r_f - d + 0.5f;
            if (cov >= 1.0f) drow[px] = col;
            else if (cov > 0.0f) {
                uint32_t a = (uint32_t)(cov * 255.0f + 0.5f);
                uint32_t na = 255u - a;
                uint32_t d0 = drow[px];
                uint32_t rb = ((col & 0x00FF00FFu) * a + (d0 & 0x00FF00FFu) * na) >> 8;
                uint32_t g  = ((col & 0x0000FF00u) * a + (d0 & 0x0000FF00u) * na) >> 8;
                drow[px] = 0xFF000000u | (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
            }
        }
    }
}

void onyx_draw_bottom_fade(Canvas* c, int x, int y, int w, int h, uint32_t page_col) {
    if (!c || !c->px || w <= 0 || h <= 0) return;
    const float sc = (c->s > 0.1f) ? c->s : 1.0f;
    int px0 = o_clampi((int)floorf((float)x * sc + 0.5f), 0, c->w);
    int py0 = o_clampi((int)floorf((float)y * sc + 0.5f), 0, c->h);
    int px1 = o_clampi((int)floorf((float)(x + w) * sc + 0.5f), 0, c->w);
    int py1 = o_clampi((int)floorf((float)(y + h) * sc + 0.5f), 0, c->h);
    if (px1 <= px0 || py1 <= py0) return;
    int ph = py1 - py0;
    int mid = ph / 2; /* solid page_col from midpoint down (DESIGN.md §4 Tab Capsule) */
    uint32_t prb = page_col & 0x00FF00FFu;
    uint32_t pg  = page_col & 0x0000FF00u;

    for (int py = py0; py < py1; ++py) {
        int ly = py - py0;
        uint32_t* drow = c->px + (size_t)py * c->w;
        if (ly >= mid) {
            for (int px = px0; px < px1; ++px) drow[px] = page_col;
        } else {
            float t = (float)ly / (float)(mid > 0 ? mid : 1);
            float sm = t * t * (3.0f - 2.0f * t);
            uint32_t a = (uint32_t)(sm * 255.0f + 0.5f);
            if (a == 0) continue;
            uint32_t na = 255u - a;
            uint32_t s_rb = prb * a;
            uint32_t s_g  = pg  * a;
            for (int px = px0; px < px1; ++px) {
                uint32_t d = drow[px];
                uint32_t rb = (s_rb + (d & 0x00FF00FFu) * na) >> 8;
                uint32_t g  = (s_g  + (d & 0x0000FF00u) * na) >> 8;
                drow[px] = 0xFF000000u | (rb & 0x00FF00FFu) | (g & 0x0000FF00u);
            }
        }
    }
}

void onyx_draw_thumb_badge(Canvas* c, Font* f, int tx, int ty, int tw, int th, const char* text) {
    if (!c || !f || !text || !*text) return;
    int text_w = text_width_bold(f, ONYX_FS_BADGE, text);
    int bw = text_w + 10;
    int bh = 18;
    if (bw > tw - 8) bw = tw - 8;
    if (bw < 18 || th < 26) return;
    int bx = tx + tw - bw - 5;
    int by = ty + th - bh - 5;
    fill_round_rect_aa_a(c, bx, by, bw, bh, ONYX_R_BADGE, COL(0, 0, 0, 255), 184);
    draw_text_centered_bold(c, f, ONYX_FS_BADGE, bx, bx + bw, by + 3, ONYX_COL_WHITE, text);
}

/* ============================================================================
 * Signature Notched Rail (DESIGN.md §4)
 * ============================================================================ */
void onyx_draw_notched_rail(Canvas* c, int x, int y, int w, int h, int gap,
                            int seg_count, const float* weights, float frac,
                            int draw_knob, uint32_t col_reached, uint32_t col_rest) {
    if (!c || w <= 8 || h <= 0) return;
    if (seg_count < 1) seg_count = 1;
    if (seg_count > 14) seg_count = 14;
    frac = o_clampf(frac, 0.0f, 1.0f);

    float wsum = 0.0f;
    float norm_w[16];
    for (int i = 0; i < seg_count; ++i) {
        float wi = (weights && weights[i] > 0.01f) ? weights[i] : 1.0f;
        norm_w[i] = wi;
        wsum += wi;
    }
    if (wsum <= 0.0f) wsum = 1.0f;

    int total_gap = gap * (seg_count - 1);
    int usable_w = w - total_gap;
    if (usable_w < seg_count * 4) {
        gap = 2;
        total_gap = gap * (seg_count - 1);
        usable_w = w - total_gap;
    }
    if (usable_w <= 0) return;

    int rad = h / 2;
    if (rad < 1) rad = 1;

    float acc_f = 0.0f;
    int cur_x = x;
    int knob_x = x;
    int knob_set = 0;

    for (int i = 0; i < seg_count; ++i) {
        float seg_f = norm_w[i] / wsum;
        int sw = (i == seg_count - 1)
                 ? (x + w - cur_x)
                 : (int)floorf(seg_f * (float)usable_w + 0.5f);
        if (sw < 2) sw = 2;

        float f0 = acc_f;
        float f1 = acc_f + seg_f;
        if (i == seg_count - 1) f1 = 1.0f;

        if (frac >= f1 - 1e-4f) {
            fill_round_rect_aa(c, cur_x, y, sw, h, rad, col_reached);
            knob_x = cur_x + sw;
            knob_set = 1;
        } else if (frac <= f0 + 1e-4f) {
            fill_round_rect_aa(c, cur_x, y, sw, h, rad, col_rest);
            if (!knob_set && i == 0) { knob_x = cur_x; knob_set = 1; }
        } else {
            /* Mid-segment: rest rail full + reached left slice with crisp square right cut */
            fill_round_rect_aa(c, cur_x, y, sw, h, rad, col_rest);
            float local_u = o_clampf((frac - f0) / (f1 - f0), 0.0f, 1.0f);
            int rw = (int)floorf(local_u * (float)sw + 0.5f);
            if (rw > 0) {
                if (rw >= sw - 1) {
                    fill_round_rect_aa(c, cur_x, y, sw, h, rad, col_reached);
                } else if (rw <= rad * 2) {
                    fill_round_rect_aa(c, cur_x, y, rw, h, rw / 2, col_reached);
                } else {
                    /* Left round cap + square cut right edge */
                    fill_round_rect_aa(c, cur_x, y, rad * 2, h, rad, col_reached);
                    fill_rect(c, cur_x + rad, y, rw - rad, h, col_reached);
                }
            }
            knob_x = cur_x + rw;
            knob_set = 1;
        }

        cur_x += sw + gap;
        acc_f = f1;
    }

    if (draw_knob) {
        if (!knob_set) knob_x = x + (int)(frac * (float)w + 0.5f);
        knob_x = o_clampi(knob_x, x + 3, x + w - 3);
        fill_ellipse_aa(c, knob_x, y + h / 2, ONYX_RAIL_KNOB_R, ONYX_RAIL_KNOB_R, col_reached);
    }
}

void onyx_draw_tally_rail(Canvas* c, int x, int y, int w, int h, int gap,
                          int done_count, int total_count,
                          uint32_t col_reached, uint32_t col_rest) {
    if (total_count < 1) total_count = 1;
    if (done_count < 0) done_count = 0;
    if (done_count > total_count) done_count = total_count;
    float frac = (float)done_count / (float)total_count;
    onyx_draw_notched_rail(c, x, y, w, h, gap, total_count, NULL, frac, 0, col_reached, col_rest);
}

/* ============================================================================
 * Dotted Slider (46pt full / 30pt compact inside Stat Tile)
 * ============================================================================ */
void onyx_draw_dotted_slider(Canvas* c, Font* f, int x, int y, int w, int h,
                             float frac, const char* knob_label,
                             int compact, int has_end_glyphs,
                             const OnyxPalette* pal) {
    if (!c || !pal || w < 60 || h < 20) return;
    frac = o_clampf(frac, 0.0f, 1.0f);
    uint32_t bg = compact ? pal->page : pal->sheet;
    fill_round_rect_aa(c, x, y, w, h, h / 2, bg);

    int knob_d = compact ? ONYX_SLIDER_MINI_KNOB : ONYX_SLIDER_KNOB;
    int knob_r = knob_d / 2;
    int end_pad = has_end_glyphs ? 32 : (compact ? 14 : 20);
    int tx0 = x + end_pad;
    int tx1 = x + w - end_pad;
    if (tx1 <= tx0 + knob_d) { tx0 = x + knob_r + 4; tx1 = x + w - knob_r - 4; }

    int cy = y + h / 2;
    int kx = tx0 + (int)(frac * (float)(tx1 - tx0) + 0.5f);

    /* Optional subtle end icons (minus / plus) */
    if (has_end_glyphs && !compact) {
        fill_round_rect_aa(c, x + 13, cy - 1, 8, 2, 1, pal->ink3);
        fill_round_rect_aa(c, x + w - 21, cy - 1, 8, 2, 1, pal->ink3);
        fill_round_rect_aa(c, x + w - 18, cy - 4, 2, 8, 1, pal->ink3);
    }

    /* Row of dots every 7pt (5pt compact): every 5th dot larger */
    int step = compact ? 5 : 7;
    int idx = 0;
    for (int dx = tx0; dx <= tx1; dx += step, ++idx) {
        if (abs(dx - kx) <= knob_r + 2) continue;
        int dr = (idx % 5 == 0) ? (compact ? 2 : 2) : 1;
        uint32_t dcol = (dx < kx) ? pal->ink2 : pal->lift;
        fill_ellipse_aa(c, dx, cy, dr, dr, dcol);
    }

    /* White knob with black tabular value */
    fill_ellipse_aa(c, kx, cy, knob_r, knob_r, pal->accent);
    if (f && knob_label && *knob_label) {
        float lpx = compact ? 8.5f : 12.5f;
        int ty = cy - (int)(lpx * (compact ? 0.66f : 0.62f) + 0.5f);
        draw_text_centered_bold(c, f, lpx, kx - knob_r, kx + knob_r, ty, pal->on_accent, knob_label);
    }
}

/* ============================================================================
 * Pill Tag, Count Pill, Status Disc, 7-Bar Monochrome Chart
 * ============================================================================ */
int onyx_draw_pill_tag(Canvas* c, Font* f, int x, int y, const char* label, const OnyxPalette* pal) {
    if (!c || !f || !label || !*label || !pal) return 0;
    int tw = text_width_bold(f, ONYX_FS_CAPS, label);
    int pw = tw + 14;
    int ph = 18;
    fill_round_rect_aa(c, x, y, pw, ph, ph / 2, pal->accent);
    draw_text_centered_bold(c, f, ONYX_FS_CAPS, x, x + pw, y + 3, pal->on_accent, label);
    return pw;
}

void onyx_draw_count_pill(Canvas* c, Font* f, int x, int y, int w, int h, const char* label, const OnyxPalette* pal) {
    if (!c || !f || !label || !pal) return;
    fill_round_rect_aa(c, x, y, w, h, h / 2, pal->key);
    draw_text_centered_bold(c, f, 13.0f, x, x + w, y + (h - 14) / 2, pal->ink2, label);
}

void onyx_draw_status_disc(Canvas* c, Font* f, int cx, int cy, int state, int number, const OnyxPalette* pal) {
    if (!c || !pal) return;
    int r = ONYX_STATUS_DISC / 2;
    if (state == 2) {
        fill_ellipse_aa(c, cx, cy, r, r, pal->accent);
        onyx_ico_check(c, cx, cy, 11, pal->on_accent);
    } else if (state == 1) {
        fill_ellipse_aa(c, cx, cy, r, r, pal->key);
        onyx_ico_play(c, cx + 1, cy, 5, pal->ink);
    } else {
        fill_ellipse_aa(c, cx, cy, r, r, pal->sheet);
        if (f) {
            char nb[12];
            snprintf(nb, sizeof(nb), "%d", number);
            draw_text_centered_bold(c, f, 12.0f, cx - r, cx + r, cy - 7, pal->ink3, nb);
        }
    }
}

void onyx_draw_bar_chart(Canvas* c, Font* f, int x, int y, int w, int max_bar_h,
                         int count, const int* values, const char* const* labels,
                         int active_idx, const OnyxPalette* pal) {
    if (!c || !f || !values || !pal || count <= 0 || w <= 0 || max_bar_h < 24) return;
    int vmax = 1;
    for (int i = 0; i < count; ++i) {
        if (values[i] > vmax) vmax = values[i];
    }
    int col_w = w / count;
    int bar_w = (count <= 8) ? 34 : 10;
    if (bar_w > col_w - 8) bar_w = col_w - 8;
    if (bar_w < 6) bar_w = 6;
    int bar_r = (bar_w >= 24) ? ONYX_R_BAR : (bar_w / 2);

    int base_y = y + 20 + max_bar_h; /* room for value above */
    for (int i = 0; i < count; ++i) {
        int cx = x + i * col_w + col_w / 2;
        int bx = cx - bar_w / 2;
        int is_act = (i == active_idx);
        int val = values[i];
        if (val <= 0) {
            fill_round_rect_aa(c, bx, base_y - 10, bar_w, 10, 5, pal->sheet);
        } else {
            int bh = (int)((float)val / (float)vmax * (float)max_bar_h + 0.5f);
            if (bh < 14) bh = 14;
            if (bh > max_bar_h) bh = max_bar_h;
            fill_round_rect_aa(c, bx, base_y - bh, bar_w, bh, bar_r, is_act ? pal->accent : pal->key);
            if (count <= 8 || is_act) {
                char vb[16];
                snprintf(vb, sizeof(vb), "%d", val);
                draw_text_centered_bold(c, f, ONYX_FS_CHART_LBL, cx - col_w / 2, cx + col_w / 2,
                                        base_y - bh - 18, is_act ? pal->ink : pal->ink3, vb);
            }
        }
        if (labels && labels[i]) {
            draw_text_centered_bold(c, f, ONYX_FS_CHART_LBL, cx - col_w / 2, cx + col_w / 2,
                                    base_y + 7, is_act ? pal->ink : pal->ink3, labels[i]);
        }
    }
}

/* ============================================================================
 * Heavy Filled Vector Glyphs (stroke 2.5-3pt, filled closed shapes)
 * ============================================================================ */
static void draw_thick_seg(Canvas* c, int ax, int ay, int bx, int by, int r, uint32_t col) {
    int dx = bx - ax, dy = by - ay;
    int steps = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    if (steps < 1) steps = 1;
    for (int i = 0; i <= steps; ++i) {
        int px = ax + (dx * i) / steps;
        int py = ay + (dy * i) / steps;
        fill_ellipse_aa(c, px, py, r, r, col);
    }
}

void onyx_ico_play(Canvas* c, int cx, int cy, int r, uint32_t col) {
    int lx = cx - (int)(r * 0.42f);
    int rx = cx + (int)(r * 0.64f);
    int ty = cy - (int)(r * 0.58f);
    int by = cy + (int)(r * 0.58f);
    fill_tri_aa(c, lx, ty, lx, by, rx, cy, col);
}

void onyx_ico_pause(Canvas* c, int cx, int cy, int r, uint32_t col) {
    int bw = (r * 38) / 100;
    if (bw < 3) bw = 3;
    int gap = (r * 24) / 100;
    if (gap < 3) gap = 3;
    int bh = (int)(r * 1.16f);
    int rad = bw / 3;
    if (rad < 1) rad = 1;
    fill_round_rect_aa(c, cx - gap / 2 - bw, cy - bh / 2, bw, bh, rad, col);
    fill_round_rect_aa(c, cx + gap / 2,      cy - bh / 2, bw, bh, rad, col);
}

void onyx_ico_prev(Canvas* c, int cx, int cy, int r, uint32_t col) {
    int bw = r / 4;
    if (bw < 3) bw = 3;
    fill_round_rect_aa(c, cx - (int)(r * 0.62f), cy - (int)(r * 0.52f), bw, (int)(r * 1.04f), 1, col);
    fill_tri_aa(c, cx + (int)(r * 0.56f), cy - (int)(r * 0.52f),
                   cx + (int)(r * 0.56f), cy + (int)(r * 0.52f),
                   cx - (int)(r * 0.28f), cy, col);
}

void onyx_ico_next(Canvas* c, int cx, int cy, int r, uint32_t col) {
    int bw = r / 4;
    if (bw < 3) bw = 3;
    fill_tri_aa(c, cx - (int)(r * 0.56f), cy - (int)(r * 0.52f),
                   cx - (int)(r * 0.56f), cy + (int)(r * 0.52f),
                   cx + (int)(r * 0.28f), cy, col);
    fill_round_rect_aa(c, cx + (int)(r * 0.36f), cy - (int)(r * 0.52f), bw, (int)(r * 1.04f), 1, col);
}

void onyx_ico_dbl_chev_l(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int h = sz / 2, d = sz / 3;
    draw_thick_seg(c, cx - 1, cy - h, cx - d - 1, cy, 1, col);
    draw_thick_seg(c, cx - d - 1, cy, cx - 1, cy + h, 1, col);
    draw_thick_seg(c, cx + d, cy - h, cx, cy, 1, col);
    draw_thick_seg(c, cx, cy, cx + d, cy + h, 1, col);
}

void onyx_ico_dbl_chev_r(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int h = sz / 2, d = sz / 3;
    draw_thick_seg(c, cx - d, cy - h, cx, cy, 1, col);
    draw_thick_seg(c, cx, cy, cx - d, cy + h, 1, col);
    draw_thick_seg(c, cx + 1, cy - h, cx + d + 1, cy, 1, col);
    draw_thick_seg(c, cx + d + 1, cy, cx + 1, cy + h, 1, col);
}

void onyx_ico_chev_l(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int h = sz / 2, w = sz / 3;
    draw_thick_seg(c, cx + w, cy - h, cx - w, cy, 1, col);
    draw_thick_seg(c, cx - w, cy, cx + w, cy + h, 1, col);
}

void onyx_ico_chev_d(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int w = sz / 2, h = sz / 3;
    draw_thick_seg(c, cx - w, cy - h / 2, cx, cy + h, 1, col);
    draw_thick_seg(c, cx, cy + h, cx + w, cy - h / 2, 1, col);
}

void onyx_ico_check(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int r = sz >= 16 ? 2 : 1;
    draw_thick_seg(c, cx - sz / 2, cy, cx - sz / 8, cy + sz / 2 - 1, r, col);
    draw_thick_seg(c, cx - sz / 8, cy + sz / 2 - 1, cx + sz / 2, cy - sz / 2 + 1, r, col);
}

void onyx_ico_plus(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int t = sz >= 14 ? 3 : 2;
    fill_round_rect_aa(c, cx - sz / 2, cy - t / 2, sz, t, 1, col);
    fill_round_rect_aa(c, cx - t / 2, cy - sz / 2, t, sz, 1, col);
}

void onyx_ico_close(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int h = sz / 2;
    draw_thick_seg(c, cx - h, cy - h, cx + h, cy + h, 1, col);
    draw_thick_seg(c, cx + h, cy - h, cx - h, cy + h, 1, col);
}

void onyx_ico_refresh(Canvas* c, int cx, int cy, int r, uint32_t col) {
    stroke_circle_aa(c, cx, cy, r, 2, col, 240);
    fill_tri_aa(c, cx + r - 3, cy - r + 1, cx + r + 4, cy - 1, cx + r - 5, cy, col);
}

void onyx_ico_expand(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int h = sz / 2;
    draw_thick_seg(c, cx - h + 1, cy + h - 1, cx + h - 1, cy - h + 1, 1, col);
    fill_tri_aa(c, cx + h, cy - h, cx + h - 6, cy - h, cx + h, cy - h + 6, col);
    fill_tri_aa(c, cx - h, cy + h, cx - h + 6, cy + h, cx - h, cy + h - 6, col);
}

void onyx_ico_repeat(Canvas* c, int cx, int cy, int sz, uint32_t col, int one) {
    int hw = sz / 2, hh = sz / 3;
    stroke_round_rect_aa(c, cx - hw, cy - hh, hw * 2, hh * 2, hh / 2, 2, col, 245);
    fill_tri_aa(c, cx + hw - 5, cy - hh - 3, cx + hw - 5, cy - hh + 4, cx + hw + 1, cy - hh, col);
    fill_tri_aa(c, cx - hw + 5, cy + hh - 3, cx - hw + 5, cy + hh + 4, cx - hw - 1, cy + hh, col);
    if (one) fill_round_rect_aa(c, cx - 1, cy - 3, 2, 6, 1, col);
}

void onyx_ico_shuffle(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int hw = sz / 2, hh = sz / 3;
    draw_thick_seg(c, cx - hw, cy - hh, cx + hw - 2, cy + hh, 1, col);
    draw_thick_seg(c, cx - hw, cy + hh, cx + hw - 2, cy - hh, 1, col);
    fill_tri_aa(c, cx + hw - 4, cy - hh - 3, cx + hw - 4, cy - hh + 3, cx + hw + 1, cy - hh, col);
    fill_tri_aa(c, cx + hw - 4, cy + hh - 3, cx + hw - 4, cy + hh + 3, cx + hw + 1, cy + hh, col);
}

void onyx_ico_video(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int w = sz, h = (sz * 72) / 100;
    stroke_round_rect_aa(c, cx - w / 2, cy - h / 2, w, h, 4, 2, col, 245);
    onyx_ico_play(c, cx + 1, cy, h / 2 - 1, col);
}

void onyx_ico_queue(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int w = sz, h = sz;
    int top = cy - h / 2;
    fill_round_rect_aa(c, cx - w / 2, top + 1, w, 3, 1, col);
    fill_round_rect_aa(c, cx - w / 2, top + h / 2 - 1, w, 3, 1, col);
    fill_round_rect_aa(c, cx - w / 2, top + h - 4, (w * 7) / 10, 3, 1, col);
}

void onyx_ico_bars(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int bw = sz / 4;
    if (bw < 3) bw = 3;
    int gap = 3;
    int tot = bw * 3 + gap * 2;
    int x0 = cx - tot / 2;
    int bot = cy + sz / 2;
    int h0 = (sz * 52) / 100, h1 = sz, h2 = (sz * 74) / 100;
    fill_round_rect_aa(c, x0, bot - h0, bw, h0, 2, col);
    fill_round_rect_aa(c, x0 + bw + gap, bot - h1, bw, h1, 2, col);
    fill_round_rect_aa(c, x0 + (bw + gap) * 2, bot - h2, bw, h2, 2, col);
}

void onyx_ico_disc_stage(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int r = sz / 2;
    stroke_circle_aa(c, cx, cy, r, 2, col, 245);
    onyx_ico_play(c, cx + 1, cy, r - 3, col);
}

void onyx_ico_sliders(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int hw = sz / 2;
    int ys[3] = { cy - sz / 3, cy, cy + sz / 3 };
    int ks[3] = { cx - hw / 2, cx + hw / 2, cx - hw / 5 };
    for (int i = 0; i < 3; ++i) {
        fill_round_rect_aa(c, cx - hw, ys[i] - 1, sz, 2, 1, col);
        fill_ellipse_aa(c, ks[i], ys[i], 3, 3, col);
    }
}

void onyx_ico_cloud(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int r = sz / 3;
    fill_ellipse_aa(c, cx - r / 2, cy + 2, r, r - 1, col);
    fill_ellipse_aa(c, cx + r / 2, cy + 2, r - 1, r - 2, col);
    fill_ellipse_aa(c, cx, cy - 2, r, r, col);
    fill_round_rect_aa(c, cx - r - 1, cy + 2, r * 2 + 2, r - 1, 2, col);
}

void onyx_ico_grip(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int hw = sz / 2;
    for (int i = -1; i <= 1; ++i) {
        fill_round_rect_aa(c, cx - hw, cy + i * 4 - 1, sz, 2, 1, col);
    }
}

void onyx_ico_heart(Canvas* c, int cx, int cy, int sz, uint32_t col, int filled) {
    int x = cx - sz / 2, y = cy - sz / 2;
    if (filled) {
        int r1 = (int)(sz * 0.26f + 0.5f);
        fill_ellipse_aa(c, x + (int)(sz * 0.28f), y + (int)(sz * 0.34f), r1, r1, col);
        fill_ellipse_aa(c, x + (int)(sz * 0.72f), y + (int)(sz * 0.34f), r1, r1, col);
        fill_tri_aa(c, x + (int)(sz * 0.05f), y + (int)(sz * 0.42f),
                       x + (int)(sz * 0.95f), y + (int)(sz * 0.42f),
                       x + sz / 2, y + (int)(sz * 0.92f), col);
        fill_tri_aa(c, x + (int)(sz * 0.26f), y + (int)(sz * 0.32f),
                       x + (int)(sz * 0.74f), y + (int)(sz * 0.32f),
                       x + sz / 2, y + (int)(sz * 0.62f), col);
    } else {
        int r1 = (int)(sz * 0.24f + 0.5f);
        stroke_circle_aa(c, x + (int)(sz * 0.30f), y + (int)(sz * 0.36f), r1, 2, col, 235);
        stroke_circle_aa(c, x + (int)(sz * 0.70f), y + (int)(sz * 0.36f), r1, 2, col, 235);
        draw_thick_seg(c, x + (int)(sz * 0.12f), y + (int)(sz * 0.48f), x + sz / 2, y + (int)(sz * 0.88f), 1, col);
        draw_thick_seg(c, x + (int)(sz * 0.88f), y + (int)(sz * 0.48f), x + sz / 2, y + (int)(sz * 0.88f), 1, col);
    }
}

void onyx_ico_folder(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int x = cx - sz / 2, y = cy - sz / 2;
    fill_round_rect_aa(c, x, y + 1, (sz * 42) / 100, 4, 2, col);
    stroke_round_rect_aa(c, x, y + 3, sz, sz - 4, 3, 2, col, 240);
}

void onyx_ico_search(Canvas* c, int cx, int cy, int r, uint32_t col) {
    stroke_circle_aa(c, cx - 2, cy - 2, r, 2, col, 240);
    draw_thick_seg(c, cx + r / 2, cy + r / 2, cx + r + 2, cy + r + 2, 1, col);
}

void onyx_ico_speaker(Canvas* c, int cx, int cy, int sz, uint32_t col, int muted) {
    fill_round_rect_aa(c, cx - sz / 2, cy - sz / 5, sz / 4 + 1, (sz * 2) / 5 + 1, 1, col);
    fill_tri_aa(c, cx - sz / 3, cy, cx + 1, cy - sz / 2 + 1, cx + 1, cy + sz / 2 - 1, col);
    if (!muted) stroke_circle_aa(c, cx + 2, cy, sz / 3, 2, col, 220);
    else draw_thick_seg(c, cx + 3, cy - 3, cx + sz / 2 + 1, cy + 3, 1, col);
}

void onyx_ico_lyrics(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int hw = sz / 2;
    fill_round_rect_aa(c, cx - hw, cy - 6, sz, 3, 1, col);
    fill_round_rect_aa(c, cx - hw, cy - 1, (sz * 78) / 100, 3, 1, col);
    fill_round_rect_aa(c, cx - hw, cy + 4, (sz * 55) / 100, 3, 1, col);
}

void onyx_ico_dots_more(Canvas* c, int cx, int cy, int sz, uint32_t col) {
    int sp = sz / 3;
    if (sp < 5) sp = 5;
    fill_ellipse_aa(c, cx - sp, cy, 2, 2, col);
    fill_ellipse_aa(c, cx,      cy, 2, 2, col);
    fill_ellipse_aa(c, cx + sp, cy, 2, 2, col);
}

void onyx_ico_download(Canvas* c, int cx, int cy, int sz, uint32_t col, int done) {
    if (done) {
        onyx_ico_check(c, cx, cy, sz, col);
        return;
    }
    int r = sz / 2;
    fill_round_rect_aa(c, cx - 1, cy - r + 1, 3, r + 1, 1, col);
    fill_tri_aa(c, cx - r / 2 - 1, cy, cx + r / 2 + 2, cy, cx, cy + r / 2, col);
    fill_round_rect_aa(c, cx - r / 2 - 1, cy + r / 2 + 2, r + 3, 2, 1, col);
}
