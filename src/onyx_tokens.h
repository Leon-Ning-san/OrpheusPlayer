#pragma once
#include <stdint.h>
#include "draw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * Onyx Chapters Design System — Unified Tokens (DESIGN.md)
 * Shared single source of truth for Desktop (C++17) & Switch (C99) targets.
 *
 * Four-step dark elevation ladder (zero shadows, glows, blurs, or dividers;
 * Tab Capsule's 1px white-8% edge is the single stroke in the system):
 *   Page   #000000  (bare canvas: titles, charts, ordinary rows)
 *   Sheet  #17171A  (current row, Now Bar, Stat Tiles, Dotted Slider, Drawer, Tab Capsule)
 *   Key    #2E2E31  (discs, 46pt square keys, resting bars, count pills, active step disc)
 *   Lift   #3D3C41  (unreached rail, selected tab, grab handles, inactive dots, grip glyphs)
 *   Accent #FFFFFF  (primary disc, capsule button, reached rail, current bar, done check)
 * ============================================================================ */

/* ---- Core Chrome Palette (Dark Home Mode) ---- */
#define ONYX_COL_PAGE           COL(0x00, 0x00, 0x00, 0xFF)
#define ONYX_COL_SHEET          COL(0x17, 0x17, 0x1A, 0xFF)
#define ONYX_COL_KEY            COL(0x2E, 0x2E, 0x31, 0xFF)
#define ONYX_COL_LIFT           COL(0x3D, 0x3C, 0x41, 0xFF)
#define ONYX_COL_WHITE          COL(0xFF, 0xFF, 0xFF, 0xFF)
#define ONYX_COL_ON_WHITE       COL(0x00, 0x00, 0x00, 0xFF)

#define ONYX_COL_INK            COL(0xFF, 0xFF, 0xFF, 0xFF)
#define ONYX_COL_INK_2          COL(0xB8, 0xB7, 0xBC, 0xFF)
#define ONYX_COL_INK_3          COL(0x77, 0x76, 0x7B, 0xFF)

/* ---- Secondary Light Mode Palette (DESIGN.md §2) ---- */
#define ONYX_LIGHT_PAGE         COL(0xF2, 0xF2, 0xF4, 0xFF)
#define ONYX_LIGHT_SHEET        COL(0xFF, 0xFF, 0xFF, 0xFF)
#define ONYX_LIGHT_KEY          COL(0xE6, 0xE6, 0xEA, 0xFF)
#define ONYX_LIGHT_LIFT         COL(0xD2, 0xD2, 0xD8, 0xFF)
#define ONYX_LIGHT_ACCENT       COL(0x11, 0x11, 0x13, 0xFF)
#define ONYX_LIGHT_ON_ACCENT    COL(0xFF, 0xFF, 0xFF, 0xFF)
#define ONYX_LIGHT_INK          COL(0x11, 0x11, 0x13, 0xFF)
#define ONYX_LIGHT_INK_2        COL(0x5E, 0x5D, 0x63, 0xFF)
#define ONYX_LIGHT_INK_3        COL(0x9A, 0x99, 0x9F, 0xFF)

/* ---- Scrims & Translucent Overlays ---- */
#define ONYX_SCRIM_BADGE        COL(0x00, 0x00, 0x00, 0xB8) /* 72% */
#define ONYX_SCRIM_CONTROL      COL(0x00, 0x00, 0x00, 0x4D) /* 30% */
#define ONYX_SCRIM_DISC         COL(0x00, 0x00, 0x00, 0x42) /* 26% */
#define ONYX_SCRIM_STAGE_KEY    COL(0x00, 0x00, 0x00, 0x6B) /* 42% */
#define ONYX_SCRIM_STAGE_PILL   COL(0x00, 0x00, 0x00, 0x7A) /* 48% */
#define ONYX_SCRIM_MODAL        COL(0x00, 0x00, 0x00, 0x80) /* 50% */
#define ONYX_TAB_STROKE_A       20                          /* white 8% */
#define ONYX_HUE_SUB_A          173                         /* white 68% */
#define ONYX_HUE_LABEL_A        158                         /* white 62% */

/* ---- Border Radius Scale (pt, continuous corners) ---- */
#define ONYX_R_BADGE            5
#define ONYX_R_THUMB_XS         7   /* 64x36 tally row */
#define ONYX_R_THUMB_SM         8   /* 78x44 now bar */
#define ONYX_R_THUMB            10  /* 132x74 media row */
#define ONYX_R_STAGE_KEY        11  /* 38pt overlay key on stage */
#define ONYX_R_BAR              11  /* 34pt bar chart column */
#define ONYX_R_KEY              13  /* 46pt square key & setting tile */
#define ONYX_R_STEP_ROW         16  /* active step row */
#define ONYX_R_ROW              19  /* active media row */
#define ONYX_R_NOW_BAR          20  /* pinned now bar */
#define ONYX_R_TILE             22  /* stat tile */
#define ONYX_R_STAGE            24  /* 16:9 stage poster / video viewport */
#define ONYX_R_CARD             30  /* hue card & bottom drawer */
#define ONYX_R_FULL             9999

/* ---- Spacing & Dimensions (pt) ---- */
#define ONYX_INSET_STAGE        8
#define ONYX_INSET_SURFACE      12
#define ONYX_MARGIN_TEXT        20
#define ONYX_RAIL_H             4
#define ONYX_RAIL_GAP           4
#define ONYX_RAIL_KNOB_R        7   /* 14pt diameter scrubber knob */
#define ONYX_MINI_RAIL_H        3
#define ONYX_MINI_RAIL_GAP      3

#define ONYX_DISC_PRIMARY       88
#define ONYX_DISC_FLANK         58
#define ONYX_DISC_GAP           34
#define ONYX_DISC_SM            38
#define ONYX_DISC_HDR           40
#define ONYX_KEY_SZ             46
#define ONYX_KEY_GAP            8
#define ONYX_CAPSULE_H          46
#define ONYX_SLIDER_H           46
#define ONYX_SLIDER_KNOB        36
#define ONYX_SLIDER_MINI_H      30
#define ONYX_SLIDER_MINI_KNOB   20
#define ONYX_STAT_TILE_H        116
#define ONYX_STEP_ROW_H         50
#define ONYX_STATUS_DISC        28
#define ONYX_TAB_SLOT_W         64
#define ONYX_TAB_SLOT_W4        52
#define ONYX_TAB_SLOT_H         44
#define ONYX_TAB_PAD            6
#define ONYX_TAB_FADE_H         144

/* ---- 16:9 Thumbnail Canonical Sizes (pt) ---- */
#define ONYX_THM_MEDIA_W        132
#define ONYX_THM_MEDIA_H        74
#define ONYX_THM_DRAWER_W       96
#define ONYX_THM_DRAWER_H       54
#define ONYX_THM_NOW_W          78
#define ONYX_THM_NOW_H          44
#define ONYX_THM_TALLY_W        64
#define ONYX_THM_TALLY_H        36
/* Stored 16:9 poster/thumbnail pixel buffer resolution (2x crisp) */
#define ONYX_POSTER_BUF_W       264
#define ONYX_POSTER_BUF_H       148

/* ---- Typography Scale (pt, Heavy 700-800 default; 500-600 metadata) ---- */
#define ONYX_FS_HERO            64.0f
#define ONYX_FS_HERO_UNIT       24.0f
#define ONYX_FS_ITEM_TITLE      36.0f
#define ONYX_FS_PAGE_TITLE      32.0f
#define ONYX_FS_TILE_FIG        30.0f
#define ONYX_FS_STAGE_TITLE     26.0f
#define ONYX_FS_PART_NAME       19.0f
#define ONYX_FS_SECTION         17.0f
#define ONYX_FS_ROW_TITLE       16.5f
#define ONYX_FS_STEP_TITLE      16.0f
#define ONYX_FS_BTN             15.5f
#define ONYX_FS_COMPACT_TITLE   15.0f
#define ONYX_FS_TILE_UNIT       14.0f
#define ONYX_FS_SETTING_VAL     13.5f
#define ONYX_FS_SUBTITLE        13.0f
#define ONYX_FS_TRAILING        13.0f
#define ONYX_FS_NOW_SUB         12.5f
#define ONYX_FS_META            12.0f
#define ONYX_FS_CHART_LBL       11.5f
#define ONYX_FS_BADGE           11.0f
#define ONYX_FS_CAPS            10.5f

/* ---- Runtime Palette Struct (Dark / Light) ---- */
typedef struct OnyxPalette {
    uint32_t page;
    uint32_t sheet;
    uint32_t key;
    uint32_t lift;
    uint32_t accent;      /* #FFFFFF in dark, #111113 in light */
    uint32_t on_accent;   /* #000000 in dark, #FFFFFF in light */
    uint32_t ink;
    uint32_t ink2;
    uint32_t ink3;
    uint32_t tab_stroke;
    uint8_t  tab_stroke_a;
    int      is_light;
} OnyxPalette;

static inline OnyxPalette onyx_palette(int light) {
    OnyxPalette p;
    if (light) {
        p.page         = ONYX_LIGHT_PAGE;
        p.sheet        = ONYX_LIGHT_SHEET;
        p.key          = ONYX_LIGHT_KEY;
        p.lift         = ONYX_LIGHT_LIFT;
        p.accent       = ONYX_LIGHT_ACCENT;
        p.on_accent    = ONYX_LIGHT_ON_ACCENT;
        p.ink          = ONYX_LIGHT_INK;
        p.ink2         = ONYX_LIGHT_INK_2;
        p.ink3         = ONYX_LIGHT_INK_3;
        p.tab_stroke   = COL(0x00, 0x00, 0x00, 0xFF);
        p.tab_stroke_a = 18;
        p.is_light     = 1;
    } else {
        p.page         = ONYX_COL_PAGE;
        p.sheet        = ONYX_COL_SHEET;
        p.key          = ONYX_COL_KEY;
        p.lift         = ONYX_COL_LIFT;
        p.accent       = ONYX_COL_WHITE;
        p.on_accent    = ONYX_COL_ON_WHITE;
        p.ink          = ONYX_COL_INK;
        p.ink2         = ONYX_COL_INK_2;
        p.ink3         = ONYX_COL_INK_3;
        p.tab_stroke   = ONYX_COL_WHITE;
        p.tab_stroke_a = ONYX_TAB_STROKE_A;
        p.is_light     = 0;
    }
    return p;
}

/* ---- 7 Content Hue Pairs (Posters & Hue Card ONLY — DESIGN.md §2) ---- */
typedef enum OnyxHueId {
    ONYX_HUE_VERMILION = 0,
    ONYX_HUE_NAVY      = 1,
    ONYX_HUE_TEAL      = 2,
    ONYX_HUE_SUN       = 3,
    ONYX_HUE_VIOLET    = 4,
    ONYX_HUE_BONE      = 5,
    ONYX_HUE_PINK      = 6,
    ONYX_HUE_COUNT     = 7
} OnyxHueId;

typedef struct OnyxPosterTheme {
    const char* name;
    uint32_t g0;     /* top-left diagonal ground */
    uint32_t g1;     /* bottom-right diagonal ground */
    uint32_t m0;     /* primary motif ink */
    uint32_t m1;     /* quiet / secondary motif ink */
    uint32_t m2;     /* accent motif dot/shape (Bone vermilion, etc.) */
    uint32_t hc0;    /* Hue Card 0% (top) */
    uint32_t hc1;    /* Hue Card 52% (mid) */
    uint32_t hc2;    /* Hue Card 100% (bottom near-black) */
    int      motif;  /* 0..6 geometric motif */
} OnyxPosterTheme;

static inline const OnyxPosterTheme* onyx_poster_theme(int idx) {
    static const OnyxPosterTheme kThemes[ONYX_HUE_COUNT] = {
        /* 0: Vermilion — wavy staves + deep cropped sun disc */
        { "Vermilion",
          COL(0xE8, 0x45, 0x2C, 0xFF), COL(0xB8, 0x22, 0x0F, 0xFF),
          COL(0xFF, 0xE9, 0xD6, 0xFF), COL(0x7C, 0x15, 0x0A, 0xFF), COL(0xFF, 0xE9, 0xD6, 0xFF),
          COL(0xE2, 0x3A, 0x22, 0xFF), COL(0xA8, 0x20, 0x0F, 0xFF), COL(0x3E, 0x15, 0x12, 0xFF),
          0 },
        /* 1: Navy — rounded vertical bars + sun dot */
        { "Navy",
          COL(0x24, 0x32, 0x72, 0xFF), COL(0x12, 0x1A, 0x44, 0xFF),
          COL(0xF7, 0xB2, 0x3B, 0xFF), COL(0x3B, 0x4C, 0x96, 0xFF), COL(0xF7, 0xB2, 0x3B, 0xFF),
          COL(0x2F, 0x3F, 0x8E, 0xFF), COL(0x1B, 0x24, 0x58, 0xFF), COL(0x12, 0x15, 0x2E, 0xFF),
          1 },
        /* 2: Teal — diagonal rain dashes + moon disc */
        { "Teal",
          COL(0x2F, 0x74, 0x79, 0xFF), COL(0x19, 0x44, 0x49, 0xFF),
          COL(0xD7, 0xF2, 0xE8, 0xFF), COL(0x7F, 0xC4, 0xBE, 0xFF), COL(0xD7, 0xF2, 0xE8, 0xFF),
          COL(0x2D, 0x78, 0x7E, 0xFF), COL(0x1B, 0x4B, 0x50, 0xFF), COL(0x10, 0x24, 0x28, 0xFF),
          2 },
        /* 3: Sun — geometric triangles + horizon wave */
        { "Sun",
          COL(0xF6, 0xCF, 0x55, 0xFF), COL(0xEB, 0xA7, 0x36, 0xFF),
          COL(0x1D, 0x24, 0x40, 0xFF), COL(0xFF, 0xED, 0xB8, 0xFF), COL(0x1D, 0x24, 0x40, 0xFF),
          COL(0xD9, 0x98, 0x22, 0xFF), COL(0x8F, 0x5E, 0x14, 0xFF), COL(0x33, 0x23, 0x10, 0xFF),
          3 },
        /* 4: Violet — concentric corner arcs + orbit dots */
        { "Violet",
          COL(0x7C, 0x5C, 0xF2, 0xFF), COL(0x44, 0x28, 0xA8, 0xFF),
          COL(0xF3, 0xED, 0xFF, 0xFF), COL(0x9E, 0x85, 0xF7, 0xFF), COL(0xFF, 0xF6, 0xD6, 0xFF),
          COL(0x76, 0x54, 0xEB, 0xFF), COL(0x47, 0x2B, 0xA6, 0xFF), COL(0x1F, 0x15, 0x40, 0xFF),
          4 },
        /* 5: Bone — staircase blocks + vermilion sun dot */
        { "Bone",
          COL(0xEF, 0xE8, 0xDC, 0xFF), COL(0xD8, 0xCD, 0xBB, 0xFF),
          COL(0x23, 0x20, 0x1C, 0xFF), COL(0x52, 0x4C, 0x44, 0xFF), COL(0xD8, 0x45, 0x2F, 0xFF),
          COL(0xA6, 0x99, 0x84, 0xFF), COL(0x5E, 0x56, 0x4A, 0xFF), COL(0x24, 0x21, 0x1E, 0xFF),
          5 },
        /* 6: Pink — two overlapping cropped discs */
        { "Pink",
          COL(0xF4, 0x97, 0xAE, 0xFF), COL(0xE2, 0x64, 0x8A, 0xFF),
          COL(0x4A, 0x12, 0x30, 0xFF), COL(0xFF, 0xE2, 0xEA, 0xFF), COL(0x4A, 0x12, 0x30, 0xFF),
          COL(0xDB, 0x59, 0x80, 0xFF), COL(0x8E, 0x2E, 0x4E, 0xFF), COL(0x36, 0x13, 0x22, 0xFF),
          6 }
    };
    if (idx < 0) idx = -idx;
    return &kThemes[idx % ONYX_HUE_COUNT];
}

static inline uint32_t onyx_hash_str(const char* s) {
    uint32_t h = 2166136261u;
    if (!s) return h;
    for (const unsigned char* p = (const unsigned char*)s; *p; ++p) {
        h ^= (uint32_t)(*p);
        h *= 16777619u;
    }
    return h;
}

static inline int onyx_hue_from_key(const char* key) {
    return (int)(onyx_hash_str(key) % (uint32_t)ONYX_HUE_COUNT);
}

#ifdef __cplusplus
}
#endif
