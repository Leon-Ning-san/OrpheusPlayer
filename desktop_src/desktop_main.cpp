#include "backend.h"
#include "audio.h"
#include "video.h"
#include "decode.h"
#include "meta.h"
#include "lrc.h"
#include "draw.h"
#include "onyx_tokens.h"
#include "onyx_ui.h"
#include "util.h"
#include "plat.h"
#include "desktop_plugin.h"
#include "stb_image.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

extern "C" {
extern const unsigned char font_ttf_start[];
extern const unsigned char font_ttf_end[];
extern const unsigned char poster_start[];
extern const unsigned char poster_end[];
}

namespace sirene {

constexpr int MAX_TRACKS     = 8192;
constexpr int MAX_DIRS       = 12;
constexpr int MAX_THUMBS     = 220;
constexpr int POSTER_W       = ONYX_POSTER_BUF_W; /* 264 (16:9 @2x) */
constexpr int POSTER_H       = ONYX_POSTER_BUF_H; /* 148 */
constexpr int STAGE_COV_W    = 640;
constexpr int STAGE_COV_H    = 360;
constexpr int LYRIC_MAX_HITS = 48;
constexpr float FADE_DUR     = 0.20f;

struct CanvasDel { void operator()(Canvas* c) const { if (c) canvas_free(c); } };
struct FontDel   { void operator()(Font* f) const { if (f) font_free(f); } };
struct LyricsDel { void operator()(Lyrics* l) const { if (l) lyrics_free(l); } };
using CanvasPtr = std::unique_ptr<Canvas, CanvasDel>;
using FontPtr   = std::unique_ptr<Font, FontDel>;
using LyricsPtr = std::unique_ptr<Lyrics, LyricsDel>;

struct TrackMetaGuard {
    TrackMeta m{};
    ~TrackMetaGuard() { meta_clear(&m); }
    void clear() { meta_clear(&m); }
};

struct Rect { int x = 0, y = 0, w = 0, h = 0; };

inline bool in_rect(int x, int y, int rx, int ry, int rw, int rh) {
    return rw > 0 && rh > 0 && x >= rx && y >= ry && x < rx + rw && y < ry + rh;
}
inline bool in_rc(int x, int y, Rect r) { return in_rect(x, y, r.x, r.y, r.w, r.h); }
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float smooth_u(float t) { t = clampf(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

int ascii_icmp(const std::string& a, const std::string& b) {
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        const unsigned char ca = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(a[i])));
        const unsigned char cb = static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(b[i])));
        if (ca != cb) return static_cast<int>(ca) - static_cast<int>(cb);
    }
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    return 0;
}

bool ascii_icase_contains(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    if (hay.size() < needle.size()) return false;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                          [](char c1, char c2) {
                              return std::tolower(static_cast<unsigned char>(c1)) ==
                                     std::tolower(static_cast<unsigned char>(c2));
                          });
    return it != hay.end();
}

std::string to_upper_ascii(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (unsigned char c : in) {
        out.push_back((c >= 'a' && c <= 'z') ? static_cast<char>(c - 32) : static_cast<char>(c));
    }
    return out;
}

struct Track {
    std::string path;
    std::string title;
    std::string artist;
    std::string album;
    char fmt[16] = "AUDIO";
    int is_video = 0;
    int hue_idx  = 0;
    double dur   = 0.0;
    int dir_idx  = 0;
    int fav      = 0;
    int played_cnt = 0;
    int meta_state = 0; /* 0=none, 1=quick, 2=full/thumb probed */
    std::vector<uint32_t> poster; /* 16:9 POSTER_W x POSTER_H RGBA */
    double cached_dur_val = -1.0;
    char cached_dur_s[20] = "--:--";
};

enum { DRAG_NONE = 0, DRAG_RAIL = 1, DRAG_SLIDER = 2, DRAG_TILE_SLIDER = 3, DRAG_LIST = 4, DRAG_LYRICS = 5 };

enum {
    PAGE_FOCUS  = 0, /* Screen 1: Focus Deck (16:9 Video/Poster Stage + Notched Rail + Dotted Slider + Discs) */
    PAGE_QUEUE  = 1, /* Screen 2: Queue / Media Library (Pinned Now Bar + Media Rows + 16:9 Posters) */
    PAGE_STATS  = 2, /* Screen 3: Summary & Cloud Hub (Hero Figure + 7-Bar Chart + Stat Tiles + Tally Rows / Plugins) */
    PAGE_STUDIO = 3  /* Screen 4: Item Hue Card & Settings (Hue Card + 3 Setting Tiles + Step Rows) */
};

enum { FILT_ALL = 0, FILT_VIDEO = 1, FILT_AUDIO = 2, FILT_FAV = 3, FILT_LOSSLESS = 4 };
enum { MODE_LOOP_ALL = 0, MODE_LOOP_ONE = 1, MODE_SHUFFLE = 2 };
enum { SORT_BY_DEFAULT = 0, SORT_BY_TITLE = 1, SORT_BY_ARTIST = 2, SORT_BY_TYPE = 3 };

enum {
    HIT_NONE = 0,
    HIT_TAB_FOCUS, HIT_TAB_QUEUE, HIT_TAB_STATS, HIT_TAB_STUDIO,
    HIT_NOW_BAR, HIT_NOW_PLAY,
    HIT_IMPORT_MEDIA, HIT_ADD_DIR, HIT_RESCAN, HIT_SEARCH_BOX, HIT_SEARCH_CLR,
    HIT_FILTER, HIT_SORT, HIT_VIEW_TOGGLE, HIT_DIR_CHIP,
    HIT_PLAY_PAUSE, HIT_PREV, HIT_NEXT, HIT_PART_PREV, HIT_PART_NEXT,
    HIT_STAGE_EXPAND, HIT_DIAL_MODE, HIT_PLAY_MODE, HIT_FAV_CUR, HIT_TOGGLE_LYRICS,
    HIT_DRAWER_NEXT, HIT_DRAWER_QUEUE,
    HIT_STATS_MODE_SUMMARY, HIT_STATS_MODE_CLOUD, HIT_TALLY_FILTER,
    HIT_STUDIO_PLAY, HIT_STUDIO_IMPORT, HIT_STUDIO_ADD_DIR, HIT_STUDIO_THEME,
    HIT_STUDIO_MODE, HIT_STUDIO_RESCAN, HIT_DIR_SELECT, HIT_DIR_REMOVE,
    HIT_SAVE_ONLINE, HIT_CINEMA_EXIT,
    /* Cloud Plugins hits */
    PLG_TAB_BROWSE = 100, PLG_TAB_MANAGE, PLG_RESCAN, PLG_CLEAR_CACHE,
    PLG_SELECT, PLG_TOGGLE, PLG_LOGIN, PLG_LOGOUT, PLG_REMOVE,
    PLG_PLAYLIST, PLG_TRACK, PLG_SEARCH_GO, PLG_CFG_EDIT, PLG_HOME,
    PLG_QUALITY, PLG_QR_MODE
};

struct HitBox {
    Rect rc{};
    int id = HIT_NONE;
    int arg = 0;
    std::string key;
};

struct MediaRowHit {
    Rect row{};
    Rect fav{};
    int track_idx = -1;
};

struct WrappedLyrLine {
    std::vector<std::string> o_lines;
    std::vector<std::string> s_lines;
    int y = 0, h = 0;
    float spring_y = 0.0f, spring_vy = 0.0f;
    float cur_scale = 1.0f, scale_from = 1.0f, scale_to = 1.0f, scale_t0 = -10.0f;
    float cur_alpha = 0.35f, alpha_from = 0.35f, alpha_to = 0.35f, anim_dur = 0.42f;
    int anim_init = 0;
};

struct LyrHit { Rect rc{}; double t = 0.0; };

struct AppState {
    CanvasPtr screen;
    CanvasPtr trans_shot;
    FontPtr   font;
    int W = 1280, H = 800;
    float ui_scale = 1.0f;

    OnyxPalette pal{};
    int is_light = 0;

    std::vector<Track> tracks;
    std::vector<int>   vis_idx;
    std::vector<std::string> scan_dirs;
    std::vector<std::string> imported_files;
    int active_dir = -1;

    int page = PAGE_QUEUE;
    int fmt_filter = FILT_ALL;
    int sort_mode = SORT_BY_DEFAULT;
    int view_grid = 0;       /* Default 0 = authentic Onyx Media Rows; 1 = 16:9 Poster Grid */
    int stats_cloud_mode = 0;/* 0 = Onyx Summary Stats, 1 = Cloud Lua Plugins */
    int focus_show_lyrics = 0;/* Mobile toggle between Focus Stage & Full Lyrics */
    int focus_right_queue = 0;/* Desktop right panel toggle: 0 = Lyrics/Subs, 1 = Queue */
    int cinema_fullscreen = 0;/* True borderless cinema fullscreen video mode */
    int cinema_entered_os_fs = 0; /* 1 if cinema mode triggered OS monitor fullscreen */
    int cinema_last_mx = -1, cinema_last_my = -1;
    uint64_t last_stage_click_ns = 0;
    Rect rc_stage{};
    int dial_is_speed = 1;   /* 1 = Dotted Slider controls Speed (0.5x..2.0x), 0 = Volume */

    int search_focused = 0;
    std::string search_q;

    int playing_idx = -1;
    int playing_is_video = 0;
    int playing_hue = ONYX_HUE_VERMILION;
    int play_mode = MODE_LOOP_ALL;
    float saved_vol = 0.85f;
    float play_speed = 1.0f;
    int shortcut_done = 0;

    TrackMetaGuard meta;
    LyricsPtr lyr;
    int lyr_req_id = 0;
    std::string p_title = "Orpheus";
    std::string p_artist;
    std::string p_album;
    char p_fmt[16] = "MEDIA";

    std::vector<uint32_t> stage_poster; /* STAGE_COV_W x STAGE_COV_H (16:9) */
    std::vector<uint32_t> now_poster;   /* POSTER_W x POSTER_H (16:9) */
    std::array<std::vector<uint32_t>, ONYX_HUE_COUNT> default_posters;

    /* 7-day listening/watching minutes (persisted) */
    std::array<int, 7> week_mins{ 22, 15, 38, 28, 19, 34, 45 };
    double session_accum_sec = 0.0;
    int total_sessions = 12;

    uint32_t seed_rng = 0x9E3779B9u;
    double dt = 1.0 / 60.0;
    uint64_t last_ns = 0;
    float fade_time = 0.0f;
    int   fade_armed = 0;
    float play_morph_t = 0.0f;
    float cinema_hud_timer = 3.0f;
    int ui_cursor_hand = 0;
    int probe_cursor = 0;

    float scroll_px = 0.0f, scroll_target = 0.0f, scroll_vel = 0.0f;
    float page_content_h = 800.0f;
    float scroll_rest_timer = 1.0f;

    float lyr_cam_y = 0.0f, lyr_scroll_vel = 0.0f, lyr_max_scroll = 0.0f;
    int   lyr_cam_valid = 0, lyr_last_cur = -1, lyr_springs_busy = 0;
    float lyr_manual_timer = 0.0f;
    const Lyrics* lyr_wrap_ptr = nullptr;
    int lyr_wrap_w = 0;
    float lyr_wrap_opx = 0.0f, lyr_wrap_spx = 0.0f;
    std::vector<WrappedLyrLine> lyr_wrapped;

    int drag_mode = DRAG_NONE;
    int scrub_drag = 0;
    double scrub_sec = 0.0;
    int drag_start_x = 0, drag_start_y = 0, drag_moved = 0;
    int drag_cand_track = -1, drag_cand_fav = 0;
    double drag_cand_lyr_t = -1.0;

    /* Interactive geometry rects updated every frame */
    Rect rc_rail{}, rc_slider{}, rc_tile_slider{}, rc_list_area{}, rc_lyr_area{};
    int ui_rail_x0 = 0, ui_rail_x1 = 100;
    int ui_sld_x0 = 0, ui_sld_x1 = 100;
    int ui_tsld_x0 = 0, ui_tsld_x1 = 100;

    std::vector<HitBox> hits;
    std::vector<MediaRowHit> media_hits;
    std::vector<LyrHit> lyr_hits;

    /* Cloud Lua Plugins (100% preserved) */
    int playing_online = 0;
    int online_play_pos = -1;
    double online_dur = 0.0;
    bool online_can_save = false;
    bool online_is_trial = false;
    bool online_saved_ok = false;
    long online_audio_bytes = 0;
    std::string online_play_id, online_play_pid;
    std::string online_audio_path, online_lrc_orig, online_lrc_trans;
    int plg_subtab = 0;
    float qr_poll_timer = 0.0f;
    int qr_tab = 0, qr_mode_idx = 0, qr_cookie_focused = 0;
    std::string qr_cookie_val;
    int plg_search_focused = 0;
    std::string plg_search_q;
    std::string plg_quality = "exhigh";
    std::string active_plugin_id;
    std::string cfg_edit_pid, cfg_edit_key, cfg_edit_val;
    int cfg_editing = 0;
    PluginUiSnapshot plg_snap;
    std::vector<PluginInfo> plg_list;
    Rect rc_plg_search{}, rc_plg_search_clr{};
    Rect rc_plg_qr_close{}, rc_plg_qr_tab[2]{}, rc_plg_qr_input{}, rc_plg_qr_submit{}, rc_plg_qr_refresh{};

    int toast_timer = 0;
    std::string toast_text;
};

AppState g;

inline bool is_compact_ui() { return g.W < 820; }

uint32_t next_rand() {
    g.seed_rng = g.seed_rng * 1664525u + 1013904223u;
    return g.seed_rng;
}

void show_toast(const char* s) {
    g.toast_text = s ? s : "";
    g.toast_timer = 135;
}

void capture_fade() {
    if (!g.screen) return;
    if (g.trans_shot && (g.trans_shot->w != g.screen->w || g.trans_shot->h != g.screen->h)) {
        g.trans_shot.reset();
    }
    if (!g.trans_shot) g.trans_shot.reset(canvas_new(g.screen->w, g.screen->h));
    if (g.trans_shot) {
        std::memcpy(g.trans_shot->px, g.screen->px, static_cast<size_t>(g.screen->w) * g.screen->h * 4);
        g.fade_time = FADE_DUR;
        g.fade_armed = 1;
    }
}

void reg_hit(Rect rc, int id, int arg = 0, const std::string& key = "") {
    if (rc.w > 0 && rc.h > 0) g.hits.push_back(HitBox{ rc, id, arg, key });
}

void track_format_tag(const char* path, char* out, size_t cap) {
    if (ci_ends_with(path, ".mp4"))  snprintf(out, cap, "MP4");
    else if (ci_ends_with(path, ".mkv"))  snprintf(out, cap, "MKV");
    else if (ci_ends_with(path, ".mov"))  snprintf(out, cap, "MOV");
    else if (ci_ends_with(path, ".avi"))  snprintf(out, cap, "AVI");
    else if (ci_ends_with(path, ".webm")) snprintf(out, cap, "WEBM");
    else if (ci_ends_with(path, ".flv") || ci_ends_with(path, ".f4v")) snprintf(out, cap, "FLV");
    else if (ci_ends_with(path, ".m4v"))  snprintf(out, cap, "M4V");
    else if (ci_ends_with(path, ".wmv") || ci_ends_with(path, ".asf")) snprintf(out, cap, "WMV");
    else if (ci_ends_with(path, ".ts") || ci_ends_with(path, ".m2ts") || ci_ends_with(path, ".mts")) snprintf(out, cap, "TS");
    else if (ci_ends_with(path, ".mpg") || ci_ends_with(path, ".mpeg")) snprintf(out, cap, "MPG");
    else if (ci_ends_with(path, ".ogv"))  snprintf(out, cap, "OGV");
    else if (ci_ends_with(path, ".3gp"))  snprintf(out, cap, "3GP");
    else if (ci_ends_with(path, ".vob"))  snprintf(out, cap, "VOB");
    else if (ci_ends_with(path, ".rmvb")) snprintf(out, cap, "RMVB");
    else if (ci_ends_with(path, ".flac")) snprintf(out, cap, "FLAC");
    else if (ci_ends_with(path, ".mp3"))  snprintf(out, cap, "MP3");
    else if (ci_ends_with(path, ".m4a") || ci_ends_with(path, ".alac")) snprintf(out, cap, "M4A");
    else if (ci_ends_with(path, ".aac"))  snprintf(out, cap, "AAC");
    else if (ci_ends_with(path, ".m4b"))  snprintf(out, cap, "M4B");
    else if (ci_ends_with(path, ".opus")) snprintf(out, cap, "OPUS");
    else if (ci_ends_with(path, ".ogg") || ci_ends_with(path, ".oga")) snprintf(out, cap, "OGG");
    else if (ci_ends_with(path, ".wav") || ci_ends_with(path, ".wave")) snprintf(out, cap, "WAV");
    else if (ci_ends_with(path, ".aiff") || ci_ends_with(path, ".aif") || ci_ends_with(path, ".aifc")) snprintf(out, cap, "AIFF");
    else if (ci_ends_with(path, ".wma"))  snprintf(out, cap, "WMA");
    else if (ci_ends_with(path, ".ape"))  snprintf(out, cap, "APE");
    else if (ci_ends_with(path, ".wv"))   snprintf(out, cap, "WV");
    else snprintf(out, cap, "MEDIA");
}

std::string basename_str(const std::string& path) {
    const size_t pos = path.find_last_of("/\\");
    return (pos != std::string::npos && pos + 1 < path.size()) ? path.substr(pos + 1) : path;
}

void ensure_dir_recursive(const char* path) {
    std::string tmp(path ? path : "");
    for (size_t i = 1; i < tmp.size(); ++i) {
        if (tmp[i] == '/') {
            tmp[i] = 0;
            plat_mkdir_p(tmp.c_str());
            tmp[i] = '/';
        }
    }
    if (!tmp.empty()) plat_mkdir_p(tmp.c_str());
}

void build_default_posters() {
    for (int i = 0; i < ONYX_HUE_COUNT; ++i) {
        g.default_posters[i].resize(static_cast<size_t>(POSTER_W) * POSTER_H);
        onyx_render_poster(g.default_posters[i].data(), POSTER_W, POSTER_H, i);
    }
    g.stage_poster.resize(static_cast<size_t>(STAGE_COV_W) * STAGE_COV_H);
    onyx_render_poster(g.stage_poster.data(), STAGE_COV_W, STAGE_COV_H, ONYX_HUE_VERMILION);
    g.now_poster = g.default_posters[ONYX_HUE_VERMILION];
}

const uint32_t* track_poster_px(const Track& tr) {
    if (!tr.poster.empty()) return tr.poster.data();
    return g.default_posters[tr.hue_idx % ONYX_HUE_COUNT].data();
}

/* ============================================================================
 * Persistence (Settings, Directories, Imported Videos/Media, Favorites, Stats)
 * ============================================================================ */
void load_settings() {
    char p[600]{};
    snprintf(p, sizeof(p), "%s/pc_settings.cfg", be_config_dir());
    FILE* f = plat_fopen(p, "r");
    if (!f) return;
    char line[768]{};
    while (fgets(line, sizeof(line), f)) {
        size_t len = std::strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        if (std::strncmp(line, "vol=", 4) == 0) {
            const float v = static_cast<float>(std::atof(line + 4));
            if (v >= 0.0f && v <= 1.0f) { audio_set_volume(v); g.saved_vol = v > 0.01f ? v : 0.85f; }
        } else if (std::strncmp(line, "speed=", 6) == 0) {
            const float s = clampf(static_cast<float>(std::atof(line + 6)), 0.5f, 2.0f);
            g.play_speed = s;
            audio_set_speed(s);
        } else if (std::strncmp(line, "mode=", 5) == 0) {
            const int m = std::atoi(line + 5);
            if (m >= 0 && m <= 2) g.play_mode = m;
        } else if (std::strncmp(line, "light=", 6) == 0) {
            g.is_light = std::atoi(line + 6) ? 1 : 0;
        } else if (std::strncmp(line, "view_grid=", 10) == 0) {
            g.view_grid = std::atoi(line + 10) ? 1 : 0;
        } else if (std::strncmp(line, "sort=", 5) == 0) {
            const int sm = std::atoi(line + 5);
            if (sm >= 0 && sm <= 3) g.sort_mode = sm;
        } else if (std::strncmp(line, "shortcut=", 9) == 0) {
            g.shortcut_done = std::atoi(line + 9) ? 1 : 0;
        }
    }
    fclose(f);
}

void save_settings() {
    ensure_dir_recursive(be_config_dir());
    char p[600]{};
    snprintf(p, sizeof(p), "%s/pc_settings.cfg", be_config_dir());
    FILE* f = plat_fopen(p, "w");
    if (!f) return;
    fprintf(f, "vol=%.3f\nspeed=%.2f\nmode=%d\nlight=%d\nview_grid=%d\nsort=%d\nshortcut=%d\n",
            audio_volume(), g.play_speed, g.play_mode, g.is_light, g.view_grid, g.sort_mode, g.shortcut_done);
    fclose(f);
}

void load_stats() {
    char p[600]{};
    snprintf(p, sizeof(p), "%s/onyx_stats.cfg", be_config_dir());
    FILE* f = plat_fopen(p, "r");
    if (!f) return;
    int vals[7]{};
    int sess = 0;
    if (fscanf(f, "%d %d %d %d %d %d %d %d",
               &vals[0], &vals[1], &vals[2], &vals[3], &vals[4], &vals[5], &vals[6], &sess) >= 7) {
        for (int i = 0; i < 7; ++i) g.week_mins[i] = std::max(0, vals[i]);
        if (sess > 0) g.total_sessions = sess;
    }
    fclose(f);
}

void save_stats() {
    ensure_dir_recursive(be_config_dir());
    char p[600]{};
    snprintf(p, sizeof(p), "%s/onyx_stats.cfg", be_config_dir());
    FILE* f = plat_fopen(p, "w");
    if (!f) return;
    fprintf(f, "%d %d %d %d %d %d %d %d\n",
            g.week_mins[0], g.week_mins[1], g.week_mins[2], g.week_mins[3],
            g.week_mins[4], g.week_mins[5], g.week_mins[6], g.total_sessions);
    fclose(f);
}

void load_imported_cfg() {
    g.imported_files.clear();
    char p[600]{};
    snprintf(p, sizeof(p), "%s/imported_media.cfg", be_config_dir());
    FILE* f = plat_fopen(p, "r");
    if (!f) return;
    char buf[600]{};
    while (fgets(buf, sizeof(buf), f)) {
        size_t n = std::strlen(buf);
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
        if (!buf[0]) continue;
        int is_d = 0, is_r = 0;
        if (plat_stat_type(buf, &is_d, &is_r) == 0 && is_r) {
            g.imported_files.emplace_back(buf);
        }
    }
    fclose(f);
}

void save_imported_cfg() {
    ensure_dir_recursive(be_config_dir());
    char p[600]{};
    snprintf(p, sizeof(p), "%s/imported_media.cfg", be_config_dir());
    FILE* f = plat_fopen(p, "w");
    if (!f) return;
    for (const auto& s : g.imported_files) fprintf(f, "%s\n", s.c_str());
    fclose(f);
}

void load_dirs_cfg() {
    g.scan_dirs.clear();
    auto read_cfg_lines = [&](const char* fname, bool single) {
        char p[600]{};
        snprintf(p, sizeof(p), "%s/%s", be_config_dir(), fname);
        FILE* f = plat_fopen(p, "r");
        if (!f) return;
        char buf[600]{};
        while (static_cast<int>(g.scan_dirs.size()) < MAX_DIRS && fgets(buf, sizeof(buf), f)) {
            size_t n = std::strlen(buf);
            while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
            if (buf[0]) g.scan_dirs.emplace_back(buf);
            if (single) break;
        }
        fclose(f);
    };
    read_cfg_lines("music_dirs.cfg", false);
    if (g.scan_dirs.empty()) read_cfg_lines("music_dir.cfg", true);
    if (g.scan_dirs.empty()) {
        char defs[4][600]{};
        const int nd = be_default_music_dirs(defs, 4);
        for (int i = 0; i < nd && static_cast<int>(g.scan_dirs.size()) < MAX_DIRS; ++i) {
            int is_d = 0, is_r = 0;
            if (plat_stat_type(defs[i], &is_d, &is_r) == 0 && is_d) {
                g.scan_dirs.emplace_back(defs[i]);
                break;
            }
        }
    }
}

void save_dirs_cfg() {
    ensure_dir_recursive(be_config_dir());
    char p[600]{};
    snprintf(p, sizeof(p), "%s/music_dirs.cfg", be_config_dir());
    FILE* f = plat_fopen(p, "w");
    if (!f) return;
    for (const auto& d : g.scan_dirs) fprintf(f, "%s\n", d.c_str());
    fclose(f);
}

int add_scan_dir(const char* dir) {
    if (!dir || !*dir) return -1;
    std::string norm(dir);
    std::replace(norm.begin(), norm.end(), '\\', '/');
    while (norm.size() > 1 && norm.back() == '/') norm.pop_back();
    for (size_t i = 0; i < g.scan_dirs.size(); ++i) {
        if (ascii_icmp(g.scan_dirs[i], norm) == 0) return static_cast<int>(i);
    }
    if (static_cast<int>(g.scan_dirs.size()) >= MAX_DIRS) return static_cast<int>(g.scan_dirs.size()) - 1;
    g.scan_dirs.push_back(std::move(norm));
    save_dirs_cfg();
    return static_cast<int>(g.scan_dirs.size()) - 1;
}

void load_favorites() {
    char p[600]{};
    snprintf(p, sizeof(p), "%s/favorites.cfg", be_config_dir());
    FILE* f = plat_fopen(p, "r");
    if (!f) return;
    char buf[600]{};
    while (fgets(buf, sizeof(buf), f)) {
        size_t n = std::strlen(buf);
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = 0;
        if (!buf[0]) continue;
        for (auto& tr : g.tracks) {
            if (tr.path == buf) { tr.fav = 1; break; }
        }
    }
    fclose(f);
}

void save_favorites() {
    ensure_dir_recursive(be_config_dir());
    char p[600]{};
    snprintf(p, sizeof(p), "%s/favorites.cfg", be_config_dir());
    FILE* f = plat_fopen(p, "w");
    if (!f) return;
    for (const auto& tr : g.tracks) if (tr.fav) fprintf(f, "%s\n", tr.path.c_str());
    fclose(f);
}

/* ============================================================================
 * Media Library & Multi-Format Video Import
 * ============================================================================ */
int add_track_path(const char* raw_path, int dir_idx, bool persist_import = false) {
    if (!raw_path || !*raw_path || static_cast<int>(g.tracks.size()) >= MAX_TRACKS) return -1;
    std::string path(raw_path);
    std::replace(path.begin(), path.end(), '\\', '/');
    for (size_t i = 0; i < g.tracks.size(); ++i) {
        if (ascii_icmp(g.tracks[i].path, path) == 0) return static_cast<int>(i);
    }
    Track tr;
    tr.path = path;
    char title_buf[192]{};
    basename_no_ext(path.c_str(), title_buf, sizeof(title_buf));
    tr.title = title_buf;
    track_format_tag(path.c_str(), tr.fmt, sizeof(tr.fmt));
    tr.is_video = dec_is_video(path.c_str());
    tr.hue_idx  = onyx_hue_from_key(path.c_str());
    tr.dir_idx  = dir_idx;
    if (tr.is_video) tr.artist = std::string("VIDEO · ") + tr.fmt;
    g.tracks.push_back(std::move(tr));

    if (persist_import) {
        bool exists = false;
        for (const auto& s : g.imported_files) {
            if (ascii_icmp(s, path) == 0) { exists = true; break; }
        }
        if (!exists) {
            g.imported_files.push_back(path);
            save_imported_cfg();
        }
    }
    return static_cast<int>(g.tracks.size()) - 1;
}

void scan_dir_rec(const char* dir, int dir_idx, int depth) {
    if (depth > 5 || static_cast<int>(g.tracks.size()) >= MAX_TRACKS) return;
    PlatDir* d = plat_opendir(dir);
    if (!d) return;
    PlatDirent e{};
    char sub[640]{};
    while (plat_readdir(d, &e)) {
        if (e.d_name[0] == '.') continue;
        const size_t dl = std::strlen(dir);
        if (dl > 0 && dir[dl - 1] == '/') snprintf(sub, sizeof(sub), "%s%s", dir, e.d_name);
        else                               snprintf(sub, sizeof(sub), "%s/%s", dir, e.d_name);
        int is_d = e.is_dir, is_r = e.is_reg;
        if (!is_d && !is_r) plat_stat_type(sub, &is_d, &is_r);
        if (is_d) scan_dir_rec(sub, dir_idx, depth + 1);
        else if (is_r && dec_is_media(e.d_name)) add_track_path(sub, dir_idx, false);
    }
    plat_closedir(d);
}

bool match_filter(const Track& tr) {
    if (g.active_dir >= 0 && tr.dir_idx != g.active_dir) return false;
    if (g.fmt_filter == FILT_VIDEO) return tr.is_video != 0;
    if (g.fmt_filter == FILT_AUDIO) return tr.is_video == 0;
    if (g.fmt_filter == FILT_FAV)   return tr.fav != 0;
    if (g.fmt_filter == FILT_LOSSLESS) {
        return !tr.is_video && (std::strcmp(tr.fmt, "FLAC") == 0 || std::strcmp(tr.fmt, "WAV") == 0 ||
                                std::strcmp(tr.fmt, "AIFF") == 0 || std::strcmp(tr.fmt, "APE") == 0 ||
                                std::strcmp(tr.fmt, "WV") == 0);
    }
    return true;
}

void rebuild_visible() {
    g.vis_idx.clear();
    for (int i = 0; i < static_cast<int>(g.tracks.size()); ++i) {
        const auto& tr = g.tracks[i];
        if (!match_filter(tr)) continue;
        if (!g.search_q.empty()) {
            if (!ascii_icase_contains(tr.title, g.search_q) &&
                !ascii_icase_contains(tr.artist, g.search_q) &&
                !ascii_icase_contains(tr.album, g.search_q) &&
                !ascii_icase_contains(tr.fmt, g.search_q) &&
                !ascii_icase_contains(tr.path, g.search_q)) continue;
        }
        g.vis_idx.push_back(i);
    }
    std::sort(g.vis_idx.begin(), g.vis_idx.end(), [](int ia, int ib) {
        const Track& ta = g.tracks[ia];
        const Track& tb = g.tracks[ib];
        if (g.sort_mode == SORT_BY_TITLE) return ascii_icmp(ta.title, tb.title) < 0;
        if (g.sort_mode == SORT_BY_ARTIST) {
            const int r = ascii_icmp(ta.artist, tb.artist);
            return r ? (r < 0) : (ascii_icmp(ta.title, tb.title) < 0);
        }
        if (g.sort_mode == SORT_BY_TYPE) {
            if (ta.is_video != tb.is_video) return ta.is_video > tb.is_video;
            const int r = std::strcmp(ta.fmt, tb.fmt);
            return r ? (r < 0) : (ascii_icmp(ta.title, tb.title) < 0);
        }
        /* Default: keep imported videos near top for immediate visibility, then path order */
        if (ta.dir_idx != tb.dir_idx && (ta.dir_idx < 0 || tb.dir_idx < 0)) return ta.dir_idx < tb.dir_idx;
        return ascii_icmp(ta.path, tb.path) < 0;
    });
}

void scan_library(int notify) {
    std::string prev_play;
    if (g.playing_idx >= 0 && g.playing_idx < static_cast<int>(g.tracks.size())) {
        prev_play = g.tracks[g.playing_idx].path;
    }
    g.tracks.clear();
    for (const auto& imp : g.imported_files) {
        int is_d = 0, is_r = 0;
        if (plat_stat_type(imp.c_str(), &is_d, &is_r) == 0 && is_r && dec_is_media(imp.c_str())) {
            add_track_path(imp.c_str(), -1, false);
        }
    }
    for (size_t i = 0; i < g.scan_dirs.size(); ++i) {
        scan_dir_rec(g.scan_dirs[i].c_str(), static_cast<int>(i), 0);
    }
    load_favorites();
    g.playing_idx = -1;
    if (!prev_play.empty()) {
        for (size_t i = 0; i < g.tracks.size(); ++i) {
            if (ascii_icmp(g.tracks[i].path, prev_play) == 0) { g.playing_idx = static_cast<int>(i); break; }
        }
    }
    rebuild_visible();
    g.probe_cursor = 0;
    g.scroll_px = g.scroll_target = 0.0f;
    if (notify) {
        int vcnt = 0;
        for (const auto& t : g.tracks) if (t.is_video) ++vcnt;
        char m[120]{};
        snprintf(m, sizeof(m), "扫描完成：%d 项媒体（%d 视频 · %d 音频）",
                 static_cast<int>(g.tracks.size()), vcnt, static_cast<int>(g.tracks.size()) - vcnt);
        show_toast(m);
    }
}

void ensure_track_meta(int idx, int probe_dur) {
    if (idx < 0 || idx >= static_cast<int>(g.tracks.size())) return;
    Track& tr = g.tracks[idx];
    if (tr.meta_state == 0) {
        if (tr.is_video) {
            std::vector<uint32_t> frame(static_cast<size_t>(POSTER_W) * POSTER_H);
            double vdur = 0.0;
            if (video_extract_thumb(tr.path.c_str(), frame.data(), POSTER_W, POSTER_H, &vdur)) {
                tr.poster = std::move(frame);
                if (vdur > 0.1) tr.dur = vdur;
            }
            tr.meta_state = (tr.dur > 0.1) ? 2 : 1;
        } else {
            TrackMetaGuard tm;
            if (meta_load_quick(tr.path.c_str(), &tm.m)) {
                if (tm.m.title[0])  tr.title  = tm.m.title;
                if (tm.m.artist[0]) tr.artist = tm.m.artist;
                if (tm.m.album[0])  tr.album  = tm.m.album;
                if (tm.m.art && tm.m.art_w > 8 && tm.m.art_h > 8) {
                    tr.poster.resize(static_cast<size_t>(POSTER_W) * POSTER_H);
                    onyx_fit_16x9(reinterpret_cast<const uint32_t*>(tm.m.art), tm.m.art_w, tm.m.art_h,
                                  tr.poster.data(), POSTER_W, POSTER_H, 1);
                }
            }
            tr.meta_state = 1;
        }
    }
    if (probe_dur && tr.meta_state < 2) {
        double d = 0.0;
        if (dec_probe_info(tr.path.c_str(), &d, nullptr, nullptr) == 0 && d > 0.0) tr.dur = d;
        tr.meta_state = 2;
    }
}

void trim_thumbs(int center_pos) {
    int cnt = 0;
    for (const auto& tr : g.tracks) if (!tr.poster.empty()) ++cnt;
    while (cnt > MAX_THUMBS) {
        int far_i = -1, max_dist = -1;
        for (int p = 0; p < static_cast<int>(g.vis_idx.size()); ++p) {
            const int idx = g.vis_idx[p];
            if (idx == g.playing_idx || g.tracks[idx].poster.empty()) continue;
            const int d = std::abs(p - center_pos);
            if (d > max_dist) { max_dist = d; far_i = idx; }
        }
        if (far_i < 0) break;
        std::vector<uint32_t>().swap(g.tracks[far_i].poster);
        --cnt;
    }
}

/* ============================================================================
 * Active Track / Video / Lyrics Control
 * ============================================================================ */
inline bool has_active_track() { return g.playing_idx >= 0 || g.playing_online; }

inline double active_track_dur() {
    if (!has_active_track()) return 0.0;
    const double ad = audio_duration();
    if (ad > 0.1) return ad;
    if (g.playing_is_video && video_duration() > 0.1) return video_duration();
    if (g.playing_idx >= 0 && g.playing_idx < static_cast<int>(g.tracks.size()) && g.tracks[g.playing_idx].dur > 0.1)
        return g.tracks[g.playing_idx].dur;
    return g.playing_online ? g.online_dur : 0.0;
}

inline double active_track_pos() {
    if (!has_active_track()) return 0.0;
    if (g.scrub_drag) return g.scrub_sec;
    if (audio_status() == 2) return audio_position();
    if (g.playing_is_video && video_is_ready()) return video_position();
    return 0.0;
}

inline bool is_media_paused() {
    if (!has_active_track()) return true;
    return audio_paused() != 0;
}

void seek_active_media(double sec) {
    const double dur = active_track_dur();
    if (dur > 0.1) sec = std::clamp(sec, 0.0, std::max(0.0, dur - 0.15));
    if (audio_status() == 2) audio_seek(sec);
    if (g.playing_is_video && video_is_active()) video_seek(sec);
}

void toggle_fav(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g.tracks.size())) return;
    g.tracks[idx].fav = !g.tracks[idx].fav;
    save_favorites();
    if (g.fmt_filter == FILT_FAV) rebuild_visible();
}

void set_playback_speed(float s) {
    s = clampf(std::round(s * 20.0f) / 20.0f, 0.5f, 2.0f);
    g.play_speed = s;
    audio_set_speed(s);
    save_settings();
}

bool can_save_active_online() {
    if (!g.playing_online || !g.online_can_save || g.online_is_trial || g.online_audio_bytes <= 4096) return false;
    const double adur = audio_duration();
    if (g.online_dur > 45.0 && adur > 0.5 && adur < g.online_dur * 0.65) return false;
    return true;
}

std::string sanitize_local_filename(const std::string& raw) {
    std::string s;
    for (unsigned char c : raw) {
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' ||
            c == '?' || c == '"' || c == '<' || c == '>' || c == '|') s.push_back('_');
        else s.push_back(static_cast<char>(c));
    }
    while (!s.empty() && (s.front() == ' ' || s.front() == '.')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '.')) s.pop_back();
    if (s.size() > 110) s.resize(110);
    return s;
}

void save_current_online_track() {
    if (!can_save_active_online()) { show_toast("仅完整可播曲目支持保存"); return; }
    if (g.scan_dirs.empty()) {
        char defs[4][600]{};
        const int nd = be_default_music_dirs(defs, 4);
        if (nd > 0 && defs[0][0]) { plat_mkdir_p(defs[0]); add_scan_dir(defs[0]); }
    }
    if (g.scan_dirs.empty()) { show_toast("请先添加本地目录"); return; }
    std::string dst_dir = g.scan_dirs[0];
    while (dst_dir.size() > 1 && dst_dir.back() == '/') dst_dir.pop_back();
    plat_mkdir_p(dst_dir.c_str());

    std::string ext = ".mp3";
    const size_t dot = g.online_audio_path.find_last_of('.');
    if (dot != std::string::npos && dot + 1 < g.online_audio_path.size() && g.online_audio_path.size() - dot <= 6)
        ext = g.online_audio_path.substr(dot);
    std::string stem = sanitize_local_filename((!g.p_artist.empty() ? (g.p_artist + " - ") : "") + g.p_title);
    if (stem.empty()) stem = "track";
    std::string dst_audio = dst_dir + "/" + stem + ext;

    FILE* fin = plat_fopen(g.online_audio_path.c_str(), "rb");
    if (!fin) { show_toast("无法读取已缓冲音频"); return; }
    FILE* fout = plat_fopen(dst_audio.c_str(), "wb");
    if (!fout) { fclose(fin); show_toast("写入本地目录失败"); return; }
    std::vector<char> buf(65536);
    for (;;) {
        size_t rd = fread(buf.data(), 1, buf.size(), fin);
        if (rd > 0) fwrite(buf.data(), 1, rd, fout);
        if (rd < buf.size()) break;
    }
    fclose(fin); fclose(fout);
    if (!g.online_lrc_orig.empty()) {
        std::string dst_lrc = dst_dir + "/" + stem + ".lrc";
        if (FILE* fl = plat_fopen(dst_lrc.c_str(), "wb")) {
            std::string comb = g.online_lrc_orig + (!g.online_lrc_trans.empty() ? ("\n" + g.online_lrc_trans) : "");
            fwrite(comb.data(), 1, comb.size(), fl);
            fclose(fl);
        }
    }
    add_track_path(dst_audio.c_str(), 0, false);
    rebuild_visible();
    g.online_saved_ok = true;
    show_toast("已保存至本地目录");
}

void play_online_step(int dir, bool manual) {
    if (g.plg_snap.tracks.empty()) return;
    const int n = static_cast<int>(g.plg_snap.tracks.size());
    int np = g.online_play_pos;
    if (np < 0 || np >= n) np = 0;
    if (!manual && g.play_mode == MODE_LOOP_ONE) {
        /* keep np */
    } else if (g.play_mode == MODE_SHUFFLE && n > 1) {
        np = static_cast<int>(next_rand() % static_cast<uint32_t>(n));
    } else {
        np = (dir >= 0) ? ((np + 1) % n) : ((np - 1 + n) % n);
    }
    g.online_play_pos = np;
    plugin_async_play_track(g.plg_snap.tracks[np].plugin_id, g.plg_snap.tracks[np], g.plg_quality);
    if (manual) show_toast("正在缓冲云端音轨...");
}

void play_online_ready(const PluginReadyPlay& rp) {
    if (!rp.ok || rp.audio_path.empty()) {
        show_toast(!rp.error.empty() ? rp.error.c_str() : "云端音轨缓冲失败");
        return;
    }
    video_close();
    g.playing_is_video = 0;
    if (g.cinema_fullscreen) {
        g.cinema_fullscreen = 0;
        if (g.cinema_entered_os_fs && be_is_fullscreen()) be_toggle_fullscreen();
        g.cinema_entered_os_fs = 0;
    }
    g.scrub_drag = 0; g.scrub_sec = 0.0;
    g.lyr_cam_valid = 0; g.lyr_manual_timer = 0.0f; g.lyr_last_cur = -1;
    g.lyr_wrap_ptr = nullptr; g.lyr_wrapped.clear();
    g.playing_idx = -1;
    g.playing_online = 1;
    g.playing_hue = onyx_hue_from_key(rp.track.id.c_str());
    g.online_dur = rp.track.dur;
    g.online_can_save = rp.can_save;
    g.online_is_trial = rp.is_trial;
    g.online_saved_ok = false;
    g.online_audio_bytes = 0;
    if (FILE* sf = plat_fopen(rp.audio_path.c_str(), "rb")) {
        fseek(sf, 0, SEEK_END); g.online_audio_bytes = ftell(sf); fclose(sf);
    }
    g.online_audio_path = rp.audio_path;
    g.online_lrc_orig = rp.lrc_orig;
    g.online_lrc_trans = rp.lrc_trans;
    g.online_play_id = rp.track.id;
    g.online_play_pid = rp.track.plugin_id;
    audio_play(rp.audio_path.c_str());

    g.meta.clear(); g.lyr.reset();
    g.p_title  = rp.track.title;
    g.p_artist = rp.track.artist;
    g.p_album  = rp.track.album;
    snprintf(g.p_fmt, sizeof(g.p_fmt), "%s", rp.track.fmt[0] ? rp.track.fmt : "CLOUD");

    bool got_cov = false;
    if (!rp.cover_path.empty()) {
        if (FILE* cf = plat_fopen(rp.cover_path.c_str(), "rb")) {
            fseek(cf, 0, SEEK_END); long sz = ftell(cf); fseek(cf, 0, SEEK_SET);
            if (sz > 16 && sz < 16 * 1024 * 1024) {
                std::vector<uint8_t> raw(static_cast<size_t>(sz));
                size_t rd = fread(raw.data(), 1, static_cast<size_t>(sz), cf);
                int cw = 0, ch = 0, cc = 0;
                unsigned char* img = stbi_load_from_memory(raw.data(), static_cast<int>(rd), &cw, &ch, &cc, 4);
                if (img && cw > 0 && ch > 0) {
                    std::vector<uint32_t> tmp(static_cast<size_t>(cw) * ch);
                    for (size_t i = 0; i < tmp.size(); ++i)
                        tmp[i] = COL(img[i * 4 + 0], img[i * 4 + 1], img[i * 4 + 2], 255);
                    onyx_fit_16x9(tmp.data(), cw, ch, g.stage_poster.data(), STAGE_COV_W, STAGE_COV_H, 1);
                    onyx_fit_16x9(tmp.data(), cw, ch, g.now_poster.data(), POSTER_W, POSTER_H, 1);
                    got_cov = true;
                }
                if (img) stbi_image_free(img);
            }
            fclose(cf);
        }
    }
    if (!got_cov) {
        onyx_render_poster(g.stage_poster.data(), STAGE_COV_W, STAGE_COV_H, g.playing_hue);
        g.now_poster = g.default_posters[g.playing_hue % ONYX_HUE_COUNT];
    }

    g.lyr_req_id = 0;
    if (!rp.lrc_orig.empty()) {
        std::string lrc_tmp = std::string(be_config_dir()) + "/stream_cache/active_online.lrc";
        std::string comb = rp.lrc_orig + (!rp.lrc_trans.empty() ? ("\n" + rp.lrc_trans) : "");
        if (FILE* lf = plat_fopen(lrc_tmp.c_str(), "wb")) {
            fwrite(comb.data(), 1, comb.size(), lf); fclose(lf);
            g.lyr.reset(lyrics_load_file(lrc_tmp.c_str()));
        }
    }
    if (!g.lyr) {
        g.lyr_req_id = lyrics_start_online(rp.audio_path.c_str(), g.p_title.c_str(), g.p_artist.c_str(),
                                           rp.track.dur > 1.0 ? rp.track.dur : audio_duration());
    }
}

void load_track(int idx, bool open_focus_if_video = false) {
    if (idx < 0 || idx >= static_cast<int>(g.tracks.size())) return;
    g.playing_online = 0;
    g.online_dur = 0.0; g.online_can_save = false; g.online_saved_ok = false;
    g.scrub_drag = 0; g.scrub_sec = 0.0;
    g.lyr_cam_valid = 0; g.lyr_manual_timer = 0.0f; g.lyr_last_cur = -1;
    g.lyr_wrap_ptr = nullptr; g.lyr_wrapped.clear();
    g.playing_idx = idx;
    Track& tr = g.tracks[idx];
    if (g.cinema_fullscreen && !tr.is_video) {
        g.cinema_fullscreen = 0;
        if (g.cinema_entered_os_fs && be_is_fullscreen()) be_toggle_fullscreen();
        g.cinema_entered_os_fs = 0;
    }
    tr.played_cnt++;
    g.total_sessions++;
    g.playing_hue = tr.hue_idx;
    g.playing_is_video = tr.is_video;

    video_close();
    audio_play(tr.path.c_str());
    if (tr.is_video) {
        if (video_open(tr.path.c_str()) != 0) {
            /* Audio-only MP4/container fallback */
            g.playing_is_video = 0;
        } else if (video_duration() > 0.1 && tr.dur <= 0.1) {
            tr.dur = video_duration();
        }
    }

    ensure_track_meta(idx, 1);
    g.meta.clear(); g.lyr.reset();
    if (!tr.is_video) meta_load(tr.path.c_str(), &g.meta.m);

    if (g.meta.m.title[0]) g.p_title = g.meta.m.title;
    else g.p_title = tr.title;
    g.p_artist = g.meta.m.artist[0] ? g.meta.m.artist : tr.artist;
    g.p_album  = g.meta.m.album[0]  ? g.meta.m.album  : tr.album;
    track_format_tag(tr.path.c_str(), g.p_fmt, sizeof(g.p_fmt));

    if (!tr.is_video && g.meta.m.art && g.meta.m.art_w > 8 && g.meta.m.art_h > 8) {
        onyx_fit_16x9(reinterpret_cast<const uint32_t*>(g.meta.m.art), g.meta.m.art_w, g.meta.m.art_h,
                      g.stage_poster.data(), STAGE_COV_W, STAGE_COV_H, 1);
        onyx_fit_16x9(reinterpret_cast<const uint32_t*>(g.meta.m.art), g.meta.m.art_w, g.meta.m.art_h,
                      g.now_poster.data(), POSTER_W, POSTER_H, 1);
    } else if (!tr.poster.empty()) {
        resample_bilinear(tr.poster.data(), POSTER_W, POSTER_H, g.stage_poster.data(), STAGE_COV_W, STAGE_COV_H);
        g.now_poster = tr.poster;
    } else {
        onyx_render_poster(g.stage_poster.data(), STAGE_COV_W, STAGE_COV_H, tr.hue_idx);
        g.now_poster = g.default_posters[tr.hue_idx % ONYX_HUE_COUNT];
    }

    g.lyr_req_id = 0;
    g.lyr.reset(lyrics_load_ex(tr.path.c_str(), g.p_title.c_str(), g.p_artist.c_str()));
    if (!g.lyr && !tr.is_video) {
        g.lyr_req_id = lyrics_start_online(tr.path.c_str(), g.p_title.c_str(), g.p_artist.c_str(),
                                           tr.dur > 1.0 ? tr.dur : audio_duration());
    }

    if (open_focus_if_video && g.playing_is_video && g.page != PAGE_FOCUS) {
        capture_fade();
        g.page = PAGE_FOCUS;
        g.focus_show_lyrics = 0;
    }
}

int pick_next(int cur, int manual) {
    const int nvis = static_cast<int>(g.vis_idx.size());
    if (nvis > 0) {
        if (!manual && g.play_mode == MODE_LOOP_ONE && cur >= 0) return cur;
        if (g.play_mode == MODE_SHUFFLE && nvis > 1) {
            for (int tries = 0; tries < 8; ++tries) {
                const int idx = g.vis_idx[static_cast<int>(next_rand() % static_cast<uint32_t>(nvis))];
                if (idx != cur) return idx;
            }
        }
        for (int i = 0; i < nvis; ++i) if (g.vis_idx[i] == cur) return g.vis_idx[(i + 1) % nvis];
        return g.vis_idx[0];
    }
    if (g.tracks.size() <= 1) return 0;
    return (cur + 1) % static_cast<int>(g.tracks.size());
}

int pick_prev(int cur) {
    const int nvis = static_cast<int>(g.vis_idx.size());
    if (nvis > 0) {
        if (g.play_mode == MODE_SHUFFLE && nvis > 1) {
            const int idx = g.vis_idx[static_cast<int>(next_rand() % static_cast<uint32_t>(nvis))];
            if (idx != cur) return idx;
        }
        for (int i = 0; i < nvis; ++i) if (g.vis_idx[i] == cur) return g.vis_idx[(i - 1 + nvis) % nvis];
        return g.vis_idx[0];
    }
    if (g.tracks.size() <= 1) return 0;
    return (cur - 1 + static_cast<int>(g.tracks.size())) % static_cast<int>(g.tracks.size());
}

void toggle_play_pause_action() {
    if (has_active_track()) {
        if (audio_paused()) audio_resume();
        else audio_pause();
    } else if (!g.vis_idx.empty()) {
        load_track(g.vis_idx[0], true);
    } else if (!g.tracks.empty()) {
        load_track(0, true);
    }
}

void open_import_media_dialog() {
    static char picked[32][600];
    const int n = be_pick_media(picked, 32);
    if (n <= 0) return;
    int first_idx = -1;
    int vid_cnt = 0;
    for (int i = 0; i < n; ++i) {
        if (!dec_is_media(picked[i])) continue;
        const int idx = add_track_path(picked[i], -1, true);
        if (idx >= 0) {
            if (first_idx < 0) first_idx = idx;
            if (g.tracks[idx].is_video) ++vid_cnt;
        }
    }
    rebuild_visible();
    if (first_idx >= 0) {
        load_track(first_idx, true);
        char msg[96]{};
        if (vid_cnt > 0) snprintf(msg, sizeof(msg), "已导入 %d 个媒体（含 %d 个视频）", n, vid_cnt);
        else             snprintf(msg, sizeof(msg), "已导入 %d 个音频文件", n);
        show_toast(msg);
    } else {
        show_toast("未发现支持的音视频格式");
    }
}

void open_folder_dialog() {
    char picked[600]{};
    if (!be_pick_folder(picked, sizeof(picked))) return;
    const int idx = add_scan_dir(picked);
    if (idx >= 0) g.active_dir = idx;
    scan_library(1);
}

void handle_dropped(const char* raw) {
    if (!raw || !*raw) return;
    std::string path(raw);
    std::replace(path.begin(), path.end(), '\\', '/');

    if (ci_ends_with(path.c_str(), ".lua")) {
        std::string perr;
        if (plugin_import_file(path, &perr)) {
            g.plg_list = plugin_list();
            if (g.active_plugin_id.empty()) g.active_plugin_id = plugin_default_id();
            capture_fade();
            g.page = PAGE_STATS; g.stats_cloud_mode = 1; g.plg_subtab = 1;
            g.scroll_px = g.scroll_target = g.scroll_vel = 0.0f;
            show_toast("已导入并加载扩展插件");
        } else {
            show_toast(!perr.empty() ? perr.c_str() : "扩展插件导入失败");
        }
        return;
    }

    if (ci_ends_with(path.c_str(), ".lrc") || ci_ends_with(path.c_str(), ".srt") ||
        ci_ends_with(path.c_str(), ".vtt") || ci_ends_with(path.c_str(), ".txt")) {
        LyricsPtr ext(lyrics_load_file(path.c_str()));
        if (ext) {
            g.lyr = std::move(ext);
            g.lyr_req_id = 0; g.lyr_wrap_ptr = nullptr; g.lyr_wrapped.clear();
            show_toast("已加载外部歌词 / 字幕");
        } else {
            show_toast("外部字幕 / 歌词解析失败");
        }
        return;
    }

    int is_d = 0, is_r = 0;
    if (plat_stat_type(path.c_str(), &is_d, &is_r) == 0 && is_d) {
        const int di = add_scan_dir(path.c_str());
        if (di >= 0) g.active_dir = di;
        scan_library(1);
        return;
    }

    if (dec_is_media(path.c_str())) {
        const int idx = add_track_path(path.c_str(), -1, true);
        if (idx >= 0) {
            rebuild_visible();
            load_track(idx, true);
            show_toast(g.tracks[idx].is_video ? "已导入视频并开始播放" : "已导入音频并开始播放");
        }
    } else {
        show_toast("不支持的文件格式");
    }
}

void pop_utf8_cp(std::string& s) {
    while (!s.empty() && ((static_cast<unsigned char>(s.back()) & 0xC0u) == 0x80u)) s.pop_back();
    if (!s.empty()) s.pop_back();
}

std::vector<std::string> wrap_utf8_lines(const char* s, float px, int max_w, int max_lines, int bold = 1) {
    std::vector<std::string> out;
    if (!s || !*s || max_lines <= 0) return out;
    const char* p = s;
    while (*p && static_cast<int>(out.size()) < max_lines) {
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        const char* cur = p, *last_sp = nullptr, *best = p;
        while (*cur) {
            const unsigned char c = static_cast<unsigned char>(*cur);
            const int clen = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1;
            const char* nxt = cur;
            for (int k = 0; k < clen && *nxt; ++k) ++nxt;
            if (*cur == '\n') { best = cur; break; }
            if (*cur == ' ') last_sp = cur;
            const size_t slen = static_cast<size_t>(nxt - p);
            if (slen >= 255) break;
            std::string tmp(p, slen);
            const int w = bold ? text_width_bold(g.font.get(), px, tmp.c_str())
                               : text_width(g.font.get(), px, tmp.c_str());
            if (w > max_w && cur > p) {
                best = (last_sp && last_sp > p && clen == 1 && *cur != ' ') ? last_sp : cur;
                break;
            }
            best = nxt; cur = nxt;
        }
        size_t cp = static_cast<size_t>(best - p);
        if (cp == 0) {
            const unsigned char c = static_cast<unsigned char>(*p);
            const int clen = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1;
            while (cp < static_cast<size_t>(clen) && p[cp]) ++cp;
        }
        out.emplace_back(p, std::min<size_t>(cp, 255));
        p += cp;
        if (*p == '\n' || *p == ' ') ++p;
    }
    return out;
}

inline float quintic_eval(float t) {
    t = clampf(t, 0.0f, 1.0f);
    const float t3 = t * t * t;
    return t3 * (10.0f + t * (-15.0f + 6.0f * t));
}

inline void spring_step(float& pos, float& vel, float target, float dt, float omega = 11.2f, float zeta = 0.80f) {
    const float rel = pos - target;
    if (std::fabs(rel) < 0.08f && std::fabs(vel) < 0.4f) { pos = target; vel = 0.0f; return; }
    const float wd = omega * std::sqrt(std::max(0.01f, 1.0f - zeta * zeta));
    const float e  = std::exp(-zeta * omega * dt);
    const float cs = std::cos(wd * dt), sn = std::sin(wd * dt);
    const float c1 = rel, c2 = (vel + zeta * omega * rel) / wd;
    pos = target + e * (c1 * cs + c2 * sn);
    vel = e * ((c2 * wd - zeta * omega * c1) * cs - (c1 * wd + zeta * omega * c2) * sn);
}

void draw_morph_play_pause(Canvas* c, float cx, float cy, float size, float morph_t, uint32_t col) {
    if (morph_t < 0.35f) onyx_ico_play(c, static_cast<int>(cx), static_cast<int>(cy), static_cast<int>(size * 0.62f), col);
    else                 onyx_ico_pause(c, static_cast<int>(cx), static_cast<int>(cy), static_cast<int>(size * 0.56f), col);
}

/* ============================================================================
 * Shared Onyx Chrome Components (Now Bar, Tab Capsule, Lyrics Panel)
 * ============================================================================ */
int draw_now_bar(int x, int y, int w, int mx, int my) {
    Canvas* s = g.screen.get();
    Font* f = g.font.get();
    const OnyxPalette& pal = g.pal;
    constexpr int bh = 74;
    const Rect bar{ x, y, w, bh };
    fill_round_rect_aa(s, bar.x, bar.y, bar.w, bar.h, ONYX_R_NOW_BAR, pal.sheet);

    const bool has = has_active_track();
    const bool playing = has && !is_media_paused();
    const int tx = bar.x + 12, ty = bar.y + 10;
    const uint32_t* thumb = !g.now_poster.empty() ? g.now_poster.data()
                                                  : g.default_posters[g.playing_hue % ONYX_HUE_COUNT].data();
    /* Live mini video preview in Now Bar if video is active! */
    const uint32_t* vpx = nullptr;
    int vw = 0, vh = 0;
    if (g.playing_is_video && video_lock_frame(&vpx, &vw, &vh)) {
        blit_rgb_round_fit(s, tx, ty, ONYX_THM_NOW_W, ONYX_THM_NOW_H, vpx, vw, vh, ONYX_R_THUMB_SM);
        video_unlock_frame();
    } else {
        blit_rgb_round_fit(s, tx, ty, ONYX_THM_NOW_W, ONYX_THM_NOW_H, thumb, POSTER_W, POSTER_H, ONYX_R_THUMB_SM);
    }

    const int btn_d = ONYX_DISC_SM;
    const Rect pbtn{ bar.x + bar.w - 12 - btn_d, bar.y + 13, btn_d, btn_d };
    fill_ellipse_aa(s, pbtn.x + btn_d / 2, pbtn.y + btn_d / 2, btn_d / 2, btn_d / 2, pal.accent);
    draw_morph_play_pause(s, static_cast<float>(pbtn.x + btn_d / 2), static_cast<float>(pbtn.y + btn_d / 2),
                          20.0f, playing ? 1.0f : 0.0f, pal.on_accent);
    reg_hit(pbtn, HIT_NOW_PLAY);

    const int info_x = tx + ONYX_THM_NOW_W + 12;
    const int info_w = std::max(60, pbtn.x - info_x - 10);
    const char* title = has ? g.p_title.c_str() : "Orpheus";
    char sub[192]{};
    if (has) {
        if (g.playing_is_video && video_src_height() > 0) {
            snprintf(sub, sizeof(sub), "%s · %dp · %.1fx", g.p_fmt, video_src_height(), static_cast<double>(g.play_speed));
        } else {
            snprintf(sub, sizeof(sub), "%s · %s · %.1fx",
                     !g.p_artist.empty() ? g.p_artist.c_str() : "Local Media", g.p_fmt, static_cast<double>(g.play_speed));
        }
    } else {
        snprintf(sub, sizeof(sub), "导入多格式视频或音频开始播放");
    }
    draw_text_max_bold(s, f, ONYX_FS_COMPACT_TITLE, info_x, bar.y + 13, pal.ink, title, info_w);
    draw_text_max(s, f, ONYX_FS_NOW_SUB, info_x, bar.y + 34, pal.ink2, sub, info_w);

    /* 3pt mini Notched Rail across the full inner width */
    const double dur = active_track_dur();
    const double pos = active_track_pos();
    const float frac = (dur > 0.1) ? clampf(static_cast<float>(pos / dur), 0.0f, 1.0f) : 0.0f;
    onyx_draw_notched_rail(s, bar.x + 12, bar.y + bh - 10, bar.w - 24,
                           ONYX_MINI_RAIL_H, ONYX_MINI_RAIL_GAP, 6, nullptr, frac, 0,
                           pal.accent, pal.lift);

    /* Tap anywhere on Now Bar (except play disc) to enter Focus Deck */
    reg_hit(Rect{ bar.x, bar.y, pbtn.x - bar.x - 4, bar.h }, HIT_NOW_BAR);
    (void)mx; (void)my;
    return bh;
}

void draw_floating_tab_capsule(int mx, int my, int short_fade = 0) {
    Canvas* s = g.screen.get();
    const OnyxPalette& pal = g.pal;

    /* 144pt bottom fade so scrolling rows never peek beside/below capsule (DESIGN.md §4) */
    const int fade_h = short_fade ? 84 : std::min(ONYX_TAB_FADE_H, g.H / 4);
    onyx_draw_bottom_fade(s, 0, g.H - fade_h, g.W, fade_h, pal.page);

    constexpr int ntabs = 4;
    const int slot_w = is_compact_ui() ? ONYX_TAB_SLOT_W4 : ONYX_TAB_SLOT_W;
    constexpr int slot_h = ONYX_TAB_SLOT_H;
    constexpr int pad = ONYX_TAB_PAD;
    constexpr int gap = 6;
    const int cap_w = pad * 2 + ntabs * slot_w + (ntabs - 1) * gap;
    const int cap_h = pad * 2 + slot_h;
    const int bot_off = (g.H >= 740) ? 22 : 14;
    const int cx = (g.W - cap_w) / 2;
    const int cy = g.H - bot_off - cap_h;

    fill_round_rect_aa(s, cx, cy, cap_w, cap_h, cap_h / 2, pal.sheet);
    /* The single 1pt white-8% stroke in the Onyx Chapters system */
    stroke_round_rect_aa(s, cx, cy, cap_w, cap_h, cap_h / 2, 1, pal.tab_stroke, pal.tab_stroke_a);

    const int ids[ntabs] = { HIT_TAB_FOCUS, HIT_TAB_QUEUE, HIT_TAB_STATS, HIT_TAB_STUDIO };
    for (int i = 0; i < ntabs; ++i) {
        const Rect sr{ cx + pad + i * (slot_w + gap), cy + pad, slot_w, slot_h };
        const bool sel = (g.page == i);
        const bool hov = in_rc(mx, my, sr);
        if (sel) {
            fill_round_rect_aa(s, sr.x, sr.y, sr.w, sr.h, sr.h / 2, pal.lift);
        } else if (hov) {
            fill_round_rect_aa(s, sr.x, sr.y, sr.w, sr.h, sr.h / 2, pal.key);
        }
        const uint32_t ic = sel ? pal.ink : (hov ? pal.ink2 : pal.ink3);
        const int ix = sr.x + sr.w / 2, iy = sr.y + sr.h / 2;
        if (i == 0)      onyx_ico_disc_stage(s, ix, iy, 18, ic);
        else if (i == 1) onyx_ico_queue(s, ix, iy, 17, ic);
        else if (i == 2) onyx_ico_bars(s, ix, iy, 17, ic);
        else             onyx_ico_sliders(s, ix, iy, 17, ic);
        reg_hit(sr, ids[i]);
    }
}

void draw_lyrics_column(int x, int y, int w, int h, int mx, int my) {
    Canvas* s = g.screen.get();
    Font* f = g.font.get();
    const OnyxPalette& pal = g.pal;
    g.rc_lyr_area = Rect{ x, y, w, h };
    g.lyr_springs_busy = 0;

    canvas_set_clip(s, x, y, x + w, y + h);
    if (!g.lyr || g.lyr->n <= 0) {
        g.lyr_max_scroll = 0.0f;
        const char* msg = lyrics_online_busy(g.lyr_req_id) ? "正在匹配同步歌词..."
                        : (g.playing_is_video ? "暂无外挂字幕（可拖入 .srt / .vtt / .lrc）"
                                              : "暂无同步歌词（可拖入 .lrc 或自动在线匹配）");
        draw_text_max_bold(s, f, 16.0f, x + 8, y + h / 2 - 14, pal.ink3, msg, w - 16);
        canvas_reset_clip(s);
        return;
    }

    const double pos = active_track_pos();
    const int max_n = g.lyr->n;
    const int cur_idx = std::clamp(lyrics_index(g.lyr.get(), pos), 0, max_n - 1);
    const float orig_px = clampf(static_cast<float>(w) * 0.048f, 18.0f, 26.0f);
    const float cur_px  = std::round(orig_px * 1.12f);
    const float sub_px  = std::round(orig_px * 0.66f);

    if (g.lyr_wrap_ptr != g.lyr.get() || g.lyr_wrap_w != (w - 20) ||
        std::fabs(g.lyr_wrap_opx - cur_px) > 0.25f || static_cast<int>(g.lyr_wrapped.size()) != max_n) {
        g.lyr_wrapped.resize(static_cast<size_t>(max_n));
        int acc = 0;
        for (int i = 0; i < max_n; ++i) {
            auto& wl = g.lyr_wrapped[i];
            const char* os = g.lyr->lines[i].orig[0] ? g.lyr->lines[i].orig : g.lyr->lines[i].text;
            wl.o_lines = wrap_utf8_lines(os, cur_px, w - 20, 4, 1);
            if (wl.o_lines.empty()) wl.o_lines.emplace_back(os);
            if (g.lyr->lines[i].sub[0]) wl.s_lines = wrap_utf8_lines(g.lyr->lines[i].sub, sub_px, w - 20, 3, 0);
            else wl.s_lines.clear();
            wl.h = static_cast<int>(wl.o_lines.size()) * static_cast<int>(orig_px * 1.32f) +
                   (!wl.s_lines.empty() ? static_cast<int>(wl.s_lines.size()) * static_cast<int>(sub_px * 1.32f) + 6 : 0) + 26;
            wl.y = acc;
            wl.anim_init = 0;
            acc += wl.h;
        }
        g.lyr_wrap_ptr = g.lyr.get();
        g.lyr_wrap_w = w - 20;
        g.lyr_wrap_opx = cur_px;
        g.lyr_last_cur = -1;
        g.lyr_max_scroll = static_cast<float>(g.lyr_wrapped[max_n - 1].y + g.lyr_wrapped[max_n - 1].h);
    }

    if (g.lyr_manual_timer > 0.0f) {
        g.lyr_manual_timer -= static_cast<float>(g.dt);
    } else {
        const float tgt = static_cast<float>(g.lyr_wrapped[cur_idx].y) + static_cast<float>(g.lyr_wrapped[cur_idx].h) * 0.35f;
        if (!g.lyr_cam_valid) { g.lyr_cam_y = tgt; g.lyr_cam_valid = 1; }
        else g.lyr_cam_y += (tgt - g.lyr_cam_y) * (1.0f - std::exp(-7.5f * static_cast<float>(g.dt)));
    }
    g.lyr_cam_y = clampf(g.lyr_cam_y, 0.0f, std::max(0.0f, g.lyr_max_scroll));

    const int anchor_y = y + static_cast<int>(h * 0.36f);
    const bool switched = (cur_idx != g.lyr_last_cur);
    const bool manual_snap = (g.drag_mode == DRAG_LYRICS) || (std::fabs(g.lyr_scroll_vel) > 5.0f);
    const float dt_f = clampf(static_cast<float>(g.dt), 0.002f, 0.05f);
    if (switched) g.lyr_last_cur = cur_idx;

    for (int i = 0; i < max_n; ++i) {
        auto& wl = g.lyr_wrapped[i];
        const float tgt_y = static_cast<float>(anchor_y + wl.y) - g.lyr_cam_y;
        const bool is_cur = (i == cur_idx);
        const int dist = std::abs(i - cur_idx);
        const float tgt_sc = is_cur ? 1.12f : 1.0f;
        const float tgt_al = is_cur ? 1.0f : clampf(0.45f - static_cast<float>(std::max(0, dist - 1)) * 0.06f, 0.20f, 0.45f);

        if (!wl.anim_init) {
            wl.spring_y = tgt_y; wl.spring_vy = 0.0f;
            wl.cur_scale = wl.scale_from = wl.scale_to = tgt_sc;
            wl.cur_alpha = wl.alpha_from = wl.alpha_to = tgt_al;
            wl.scale_t0 = wl.anim_dur = 0.36f;
            wl.anim_init = 1;
        } else if (switched && dist <= 10) {
            wl.scale_from = wl.cur_scale; wl.scale_to = tgt_sc;
            wl.alpha_from = wl.cur_alpha; wl.alpha_to = tgt_al;
            wl.scale_t0 = -0.018f * static_cast<float>(std::min(dist, 6));
            wl.anim_dur = is_cur ? 0.38f : 0.32f;
        }
        if (wl.scale_t0 < wl.anim_dur) {
            wl.scale_t0 += dt_f;
            g.lyr_springs_busy = 1;
            if (wl.scale_t0 >= 0.0f) {
                const float e = quintic_eval(wl.scale_t0 / wl.anim_dur);
                wl.cur_scale = wl.scale_from + (wl.scale_to - wl.scale_from) * e;
                wl.cur_alpha = wl.alpha_from + (wl.alpha_to - wl.alpha_from) * e;
            }
        }
        if (manual_snap || dist > 12) { wl.spring_y = tgt_y; wl.spring_vy = 0.0f; }
        else if (wl.scale_t0 >= 0.0f) {
            spring_step(wl.spring_y, wl.spring_vy, tgt_y, dt_f);
            if (std::fabs(wl.spring_y - tgt_y) > 0.3f) g.lyr_springs_busy = 1;
        }

        const int ly = static_cast<int>(std::round(wl.spring_y));
        if (ly + wl.h < y - 30 || ly > y + h + 30) continue;
        const Rect lr{ x + 2, ly - 4, w - 4, wl.h - 8 };
        const bool hov = in_rc(mx, my, lr);
        if (is_cur) {
            fill_round_rect_aa(s, lr.x, lr.y, lr.w, lr.h, ONYX_R_STEP_ROW, pal.sheet);
        }
        const uint32_t oc = is_cur ? pal.ink : (hov ? pal.ink2 : pal.ink3);
        const uint32_t sc = is_cur ? pal.ink2 : pal.ink3;
        const float dpx = std::round(orig_px * wl.cur_scale);
        int cy = ly + 4;
        for (const auto& ln : wl.o_lines) {
            draw_text_bold(s, f, dpx, x + 14, cy, oc, ln.c_str());
            cy += static_cast<int>(dpx * 1.24f);
        }
        for (const auto& ln : wl.s_lines) {
            draw_text(s, f, sub_px, x + 14, cy + 2, sc, ln.c_str());
            cy += static_cast<int>(sub_px * 1.28f);
        }
        if (static_cast<int>(g.lyr_hits.size()) < LYRIC_MAX_HITS) {
            g.lyr_hits.push_back(LyrHit{ lr, g.lyr->lines[i].t });
        }
    }
    canvas_reset_clip(s);
}

/* ============================================================================
 * SCREEN 1: FOCUS DECK (Live 16:9 Video/Poster Stage + Notched Rail + Dotted Slider + 88pt White Disc)
 * ============================================================================ */
void set_cinema_fullscreen(int on) {
    if (on) {
        g.page = PAGE_FOCUS;
        g.cinema_fullscreen = 1;
        g.cinema_hud_timer = 3.2f;
        if (!be_is_fullscreen()) {
            be_toggle_fullscreen();
            g.cinema_entered_os_fs = 1;
        }
    } else {
        g.cinema_fullscreen = 0;
        if (g.cinema_entered_os_fs && be_is_fullscreen()) {
            be_toggle_fullscreen();
        }
        g.cinema_entered_os_fs = 0;
    }
}

void draw_cinema_fullscreen(int mx, int my) {
    Canvas* s = g.screen.get();
    Font* f = g.font.get();
    const OnyxPalette& pal = g.pal;
    canvas_clear(s, ONYX_COL_PAGE);

    /* Moving the mouse wakes up the auto-hiding HUD */
    if (mx >= 0 && my >= 0 &&
        (std::abs(mx - g.cinema_last_mx) > 3 || std::abs(my - g.cinema_last_my) > 3)) {
        g.cinema_last_mx = mx;
        g.cinema_last_my = my;
        g.cinema_hud_timer = 3.0f;
    }
    g.rc_stage = Rect{ 0, 0, g.W, g.H };

    const uint32_t* vpx = nullptr;
    int vw = 0, vh = 0;
    if (g.playing_is_video && video_lock_frame(&vpx, &vw, &vh)) {
        const float ar = static_cast<float>(vw) / static_cast<float>(vh);
        int dw = g.W, dh = static_cast<int>(static_cast<float>(g.W) / ar + 0.5f);
        if (dh > g.H) { dh = g.H; dw = static_cast<int>(static_cast<float>(g.H) * ar + 0.5f); }
        blit_rgb_round_fit(s, (g.W - dw) / 2, (g.H - dh) / 2, dw, dh, vpx, vw, vh, 0);
        video_unlock_frame();
    } else {
        const float ar = 16.0f / 9.0f;
        int dw = g.W, dh = static_cast<int>(static_cast<float>(g.W) / ar + 0.5f);
        if (dh > g.H) { dh = g.H; dw = static_cast<int>(static_cast<float>(g.H) * ar + 0.5f); }
        blit_rgb_round_fit(s, (g.W - dw) / 2, (g.H - dh) / 2, dw, dh,
                           g.stage_poster.data(), STAGE_COV_W, STAGE_COV_H, 0);
    }

    /* Live subtitle overlay at bottom of cinema screen */
    const double pos = active_track_pos(), dur = active_track_dur();
    if (g.lyr && g.lyr->n > 0) {
        const int ci = std::clamp(lyrics_index(g.lyr.get(), pos), 0, g.lyr->n - 1);
        const char* sub_t = g.lyr->lines[ci].text;
        if (sub_t[0]) {
            const int sw = std::min(g.W - 80, text_width_bold(f, 20.0f, sub_t) + 32);
            const int sx = (g.W - sw) / 2;
            const int sy = g.H - 134;
            fill_round_rect_aa_a(s, sx, sy, sw, 38, 12, COL(0, 0, 0, 255), 184);
            draw_text_centered_bold(s, f, 20.0f, sx + 12, sx + sw - 12, sy + 7, ONYX_COL_WHITE, sub_t);
        }
    }

    /* Auto-hiding minimal Onyx HUD */
    if (g.cinema_hud_timer > 0.0f || is_media_paused() || g.scrub_drag) {
        const Rect ex_btn{ g.W - 58, 18, 40, 40 };
        fill_round_rect_aa_a(s, ex_btn.x, ex_btn.y, 40, 40, ONYX_R_STAGE_KEY, COL(0, 0, 0, 255), 150);
        onyx_ico_close(s, ex_btn.x + 20, ex_btn.y + 20, 14, ONYX_COL_WHITE);
        reg_hit(ex_btn, HIT_CINEMA_EXIT);

        const int hud_w = std::min(g.W - 40, 720);
        const int hx = (g.W - hud_w) / 2, hy = g.H - 86;
        fill_round_rect_aa_a(s, hx, hy, hud_w, 68, ONYX_R_NOW_BAR, COL(23, 23, 26, 255), 220);

        const Rect pb{ hx + 14, hy + 15, 38, 38 };
        fill_ellipse_aa(s, pb.x + 19, pb.y + 19, 19, 19, ONYX_COL_WHITE);
        draw_morph_play_pause(s, static_cast<float>(pb.x + 19), static_cast<float>(pb.y + 19),
                              20.0f, is_media_paused() ? 0.0f : 1.0f, ONYX_COL_ON_WHITE);
        reg_hit(pb, HIT_PLAY_PAUSE);

        const int rx0 = hx + 66, rx1 = hx + hud_w - 20;
        g.ui_rail_x0 = rx0; g.ui_rail_x1 = rx1;
        g.rc_rail = Rect{ rx0 - 8, hy + 20, (rx1 - rx0) + 16, 36 };
        char t1[20]{}, t2[20]{};
        fmt_time(pos, t1, sizeof(t1)); fmt_time(dur, t2, sizeof(t2));
        draw_text_bold(s, f, 11.5f, rx0, hy + 14, ONYX_COL_INK_2, t1);
        draw_text_right_bold(s, f, 11.5f, rx1, hy + 14, ONYX_COL_INK_2, t2);
        const float frac = (dur > 0.1) ? clampf(static_cast<float>(pos / dur), 0.0f, 1.0f) : 0.0f;
        onyx_draw_notched_rail(s, rx0, hy + 38, rx1 - rx0, ONYX_RAIL_H, ONYX_RAIL_GAP, 8, nullptr,
                               frac, 1, ONYX_COL_WHITE, ONYX_COL_LIFT);
    }
    (void)pal; (void)mx; (void)my;
}

void draw_focus_deck(int mx, int my) {
    if (g.cinema_fullscreen) { draw_cinema_fullscreen(mx, my); return; }

    Canvas* s = g.screen.get();
    Font* f = g.font.get();
    const OnyxPalette& pal = g.pal;
    canvas_clear(s, pal.page);

    const bool compact = is_compact_ui();
    const int deck_w = compact ? std::min(g.W, 480) : std::clamp(static_cast<int>(g.W * 0.50f), 420, 620);
    const int deck_x = compact ? (g.W - deck_w) / 2 : std::max(20, (g.W - std::min(g.W - 40, 1140)) / 2);

    /* ---- 16:9 Stage Poster / Live Video Viewport (24pt radius) ---- */
    const int st_x = deck_x + ONYX_INSET_STAGE;
    const int st_w = deck_w - ONYX_INSET_STAGE * 2;
    const int max_st_h = compact ? std::min((st_w * 9) / 16, static_cast<int>(g.H * 0.30f))
                                 : std::min({ (st_w * 9) / 16, static_cast<int>(g.H * 0.42f), std::max(180, g.H - 472) });
    const int st_h = std::max(140, max_st_h);
    const int st_y = 14;
    g.rc_stage = Rect{ st_x, st_y, st_w, st_h };

    if (compact && g.focus_show_lyrics) {
        fill_round_rect_aa(s, st_x, st_y, st_w, st_h, ONYX_R_STAGE, pal.sheet);
        draw_lyrics_column(st_x + 8, st_y + 8, st_w - 16, st_h - 16, mx, my);
    } else {
        const uint32_t* vpx = nullptr;
        int vw = 0, vh = 0;
        if (g.playing_is_video && video_lock_frame(&vpx, &vw, &vh)) {
            fill_round_rect_aa(s, st_x, st_y, st_w, st_h, ONYX_R_STAGE, ONYX_COL_PAGE);
            const float var = static_cast<float>(vw) / static_cast<float>(vh);
            const float sar = static_cast<float>(st_w) / static_cast<float>(st_h);
            int dw = st_w, dh = st_h;
            if (var > sar) dh = std::max(1, static_cast<int>(static_cast<float>(st_w) / var + 0.5f));
            else           dw = std::max(1, static_cast<int>(static_cast<float>(st_h) * var + 0.5f));
            blit_rgb_round_fit(s, st_x + (st_w - dw) / 2, st_y + (st_h - dh) / 2, dw, dh, vpx, vw, vh, ONYX_R_STAGE);
            video_unlock_frame();
        } else {
            blit_rgb_round_fit(s, st_x, st_y, st_w, st_h,
                               g.stage_poster.data(), STAGE_COV_W, STAGE_COV_H, ONYX_R_STAGE);
        }

        /* Bottom-left black-48% live status capsule (DESIGN.md §4 Stage Poster) */
        char pill[64]{};
        if (g.playing_is_video && video_src_height() > 0) {
            snprintf(pill, sizeof(pill), "%s · %dp · %.0ffps", g.p_fmt, video_src_height(), static_cast<double>(video_fps()));
        } else if (has_active_track()) {
            const uint32_t sr = audio_sample_rate();
            snprintf(pill, sizeof(pill), "%s · %ukHz", g.p_fmt, sr > 0 ? (sr / 1000u) : 48u);
        } else {
            snprintf(pill, sizeof(pill), "ORPHEUS STAGE");
        }
        const int pw = text_width_bold(f, ONYX_FS_META, pill) + 20;
        const int py_pill = st_y + st_h - 32;
        fill_round_rect_aa_a(s, st_x + 12, py_pill, pw, 24, 12, COL(0, 0, 0, 255), 124);
        draw_text_centered_bold(s, f, ONYX_FS_META, st_x + 12, st_x + 12 + pw, py_pill + 5, ONYX_COL_WHITE, pill);

        /* Top-right 38pt black-42% square expand key (11pt radius) */
        const Rect exp_rc{ st_x + st_w - 50, st_y + 12, 38, 38 };
        fill_round_rect_aa_a(s, exp_rc.x, exp_rc.y, 38, 38, ONYX_R_STAGE_KEY, COL(0, 0, 0, 255), 108);
        onyx_ico_expand(s, exp_rc.x + 19, exp_rc.y + 19, 14, ONYX_COL_WHITE);
        reg_hit(exp_rc, HIT_STAGE_EXPAND);
    }

    /* ---- Centered Stage Title (26pt 800) + Caps Meta (10.5pt 700) ---- */
    int y = st_y + st_h + (compact ? 18 : 16);
    const char* title = has_active_track() ? g.p_title.c_str() : "Orpheus";
    const int title_w = deck_w - ONYX_MARGIN_TEXT * 2;
    const int tw_px = text_width_bold(f, ONYX_FS_STAGE_TITLE, title);
    if (tw_px <= title_w) {
        draw_text_centered_bold(s, f, ONYX_FS_STAGE_TITLE, deck_x + ONYX_MARGIN_TEXT,
                                deck_x + deck_w - ONYX_MARGIN_TEXT, y, pal.ink, title);
    } else {
        draw_text_max_bold(s, f, ONYX_FS_STAGE_TITLE, deck_x + ONYX_MARGIN_TEXT, y, pal.ink, title, title_w);
    }
    y += 32;

    std::string caps_meta;
    if (has_active_track()) {
        std::string aup = to_upper_ascii(!g.p_artist.empty() ? g.p_artist : (g.playing_is_video ? "LOCAL VIDEO" : "LOCAL AUDIO"));
        caps_meta = aup;
        if (g.playing_is_video && video_src_height() > 0) {
            char res_s[24]{};
            snprintf(res_s, sizeof(res_s), " · %dP", video_src_height());
            caps_meta += res_s;
        } else if (aup.find(g.p_fmt) == std::string::npos) {
            caps_meta += " · ";
            caps_meta += g.p_fmt;
        }
    } else {
        caps_meta = "MULTI-FORMAT VIDEO & LOSSLESS AUDIO";
    }
    draw_text_centered_bold(s, f, ONYX_FS_CAPS, deck_x + ONYX_MARGIN_TEXT,
                            deck_x + deck_w - ONYX_MARGIN_TEXT, y, pal.ink3, caps_meta.c_str());
    y += 26;

    /* ---- Interactive Notched Rail + Elapsed / Total Times ---- */
    const double dur = active_track_dur();
    const double pos = active_track_pos();
    const float frac = (dur > 0.1) ? clampf(static_cast<float>(pos / dur), 0.0f, 1.0f) : 0.0f;
    const int rx0 = deck_x + ONYX_MARGIN_TEXT;
    const int rx1 = deck_x + deck_w - ONYX_MARGIN_TEXT;
    char t_pos[20]{}, t_dur[20]{};
    fmt_time(pos, t_pos, sizeof(t_pos));
    fmt_time(dur, t_dur, sizeof(t_dur));
    draw_text_bold(s, f, ONYX_FS_CHART_LBL, rx0, y, pal.ink3, t_pos);
    draw_text_right_bold(s, f, ONYX_FS_CHART_LBL, rx1, y, pal.ink3, t_dur);
    y += 20;

    g.ui_rail_x0 = rx0; g.ui_rail_x1 = rx1;
    g.rc_rail = Rect{ rx0 - 8, y - 12, (rx1 - rx0) + 16, 28 };
    const int segs = (g.lyr && g.lyr->n >= 6) ? 6 : 6;
    onyx_draw_notched_rail(s, rx0, y, rx1 - rx0, ONYX_RAIL_H, ONYX_RAIL_GAP, segs, nullptr,
                           frac, 1, pal.accent, pal.lift);
    y += 26;

    /* ---- Part / Lyric Navigator («  Current Part / Lyric  ») ---- */
    const Rect pprev{ rx0, y - 2, 48, 44 };
    const Rect pnext{ rx1 - 48, y - 2, 48, 44 };
    onyx_ico_dbl_chev_l(s, pprev.x + 18, pprev.y + 14, 14, pal.ink);
    draw_text_centered_bold(s, f, ONYX_FS_CAPS, pprev.x - 4, pprev.x + 42, pprev.y + 28, pal.ink3, "-10s");
    onyx_ico_dbl_chev_r(s, pnext.x + 30, pnext.y + 14, 14, pal.ink);
    draw_text_centered_bold(s, f, ONYX_FS_CAPS, pnext.x + 6, pnext.x + 52, pnext.y + 28, pal.ink3, "+10s");
    reg_hit(pprev, HIT_PART_PREV);
    reg_hit(pnext, HIT_PART_NEXT);

    std::string part_main = "Ready";
    std::string part_sub  = "拖入或导入视频 / 音乐开始";
    if (g.lyr && g.lyr->n > 0) {
        const int ci = std::clamp(lyrics_index(g.lyr.get(), pos), 0, g.lyr->n - 1);
        part_main = g.lyr->lines[ci].orig[0] ? g.lyr->lines[ci].orig : g.lyr->lines[ci].text;
        if (g.lyr->lines[ci].sub[0]) {
            part_sub = g.lyr->lines[ci].sub;
        } else {
            char sb[64]{};
            snprintf(sb, sizeof(sb), "Line %d of %d · %s", ci + 1, g.lyr->n, g.lyr->source);
            part_sub = sb;
        }
    } else if (has_active_track()) {
        const int seg_cur = std::clamp(static_cast<int>(frac * 6.0f) + 1, 1, 6);
        char pm[48]{}, ps[80]{};
        snprintf(pm, sizeof(pm), g.playing_is_video ? "Scene %d" : "Chapter %d", seg_cur);
        snprintf(ps, sizeof(ps), "Part %d of 6 · %s", seg_cur, g.playing_is_video ? video_backend_name() : g.p_fmt);
        part_main = pm; part_sub = ps;
    }
    const int pmid_x0 = pprev.x + pprev.w + 6;
    const int pmid_x1 = pnext.x - 6;
    const int pm_w = text_width_bold(f, ONYX_FS_PART_NAME, part_main.c_str());
    if (pm_w <= pmid_x1 - pmid_x0)
        draw_text_centered_bold(s, f, ONYX_FS_PART_NAME, pmid_x0, pmid_x1, y, pal.ink, part_main.c_str());
    else
        draw_text_max_bold(s, f, ONYX_FS_PART_NAME, pmid_x0, y, pal.ink, part_main.c_str(), pmid_x1 - pmid_x0);
    draw_text_centered(s, f, ONYX_FS_META, pmid_x0, pmid_x1, y + 24, pal.ink2, part_sub.c_str());
    y += 56;

    /* ---- Dotted Slider + 3 Rounded-Square Keys (46x46, 13pt radius) ---- */
    const int keys_tot_w = ONYX_KEY_SZ * 3 + ONYX_KEY_GAP * 2;
    const int sld_x = deck_x + ONYX_INSET_SURFACE;
    const int sld_w = std::max(120, (deck_w - ONYX_INSET_SURFACE * 2) - keys_tot_w - 10);
    g.rc_slider = Rect{ sld_x, y, sld_w, ONYX_SLIDER_H };
    g.ui_sld_x0 = sld_x + 30;
    g.ui_sld_x1 = sld_x + sld_w - 30;

    char knob_lbl[16]{};
    float sld_frac = 0.5f;
    if (g.dial_is_speed) {
        sld_frac = clampf((g.play_speed - 0.5f) / 1.5f, 0.0f, 1.0f);
        snprintf(knob_lbl, sizeof(knob_lbl), "%.1f", static_cast<double>(g.play_speed));
    } else {
        sld_frac = audio_volume();
        snprintf(knob_lbl, sizeof(knob_lbl), "%d", static_cast<int>(sld_frac * 100.0f + 0.5f));
    }
    onyx_draw_dotted_slider(s, f, sld_x, y, sld_w, ONYX_SLIDER_H, sld_frac, knob_lbl, 0, 1, &pal);

    int kx = sld_x + sld_w + 10;
    /* Key 1: Toggle Speed <-> Volume Dial (charcoal key in default speed mode, white when volume active) */
    {
        const Rect kr{ kx, y, ONYX_KEY_SZ, ONYX_KEY_SZ };
        const bool vol_mode = (g.dial_is_speed == 0);
        fill_round_rect_aa(s, kr.x, kr.y, kr.w, kr.h, ONYX_R_KEY, vol_mode ? pal.accent : pal.key);
        onyx_ico_speaker(s, kr.x + kr.w / 2, kr.y + kr.h / 2, 16,
                         vol_mode ? pal.on_accent : pal.ink, audio_volume() <= 0.01f);
        reg_hit(kr, HIT_DIAL_MODE);
        kx += ONYX_KEY_SZ + ONYX_KEY_GAP;
    }
    /* Key 2: Loop / Shuffle Mode */
    {
        const Rect kr{ kx, y, ONYX_KEY_SZ, ONYX_KEY_SZ };
        const bool on = (g.play_mode != MODE_LOOP_ALL);
        fill_round_rect_aa(s, kr.x, kr.y, kr.w, kr.h, ONYX_R_KEY, on ? pal.accent : pal.key);
        const uint32_t ic = on ? pal.on_accent : pal.ink;
        if (g.play_mode == MODE_SHUFFLE) onyx_ico_shuffle(s, kr.x + kr.w / 2, kr.y + kr.h / 2, 17, ic);
        else onyx_ico_repeat(s, kr.x + kr.w / 2, kr.y + kr.h / 2, 17, ic, g.play_mode == MODE_LOOP_ONE);
        reg_hit(kr, HIT_PLAY_MODE);
        kx += ONYX_KEY_SZ + ONYX_KEY_GAP;
    }
    /* Key 3: Lyrics / Save Online / Import Video */
    {
        const Rect kr{ kx, y, ONYX_KEY_SZ, ONYX_KEY_SZ };
        if (can_save_active_online()) {
            const bool done = g.online_saved_ok;
            fill_round_rect_aa(s, kr.x, kr.y, kr.w, kr.h, ONYX_R_KEY, done ? pal.accent : pal.key);
            onyx_ico_download(s, kr.x + kr.w / 2, kr.y + kr.h / 2, 16, done ? pal.on_accent : pal.ink, done);
            reg_hit(kr, HIT_SAVE_ONLINE);
        } else {
            const bool on = compact ? (g.focus_show_lyrics != 0) : (g.playing_idx >= 0 && g.tracks[g.playing_idx].fav);
            fill_round_rect_aa(s, kr.x, kr.y, kr.w, kr.h, ONYX_R_KEY, on ? pal.accent : pal.key);
            if (compact) onyx_ico_lyrics(s, kr.x + kr.w / 2, kr.y + kr.h / 2, 17, on ? pal.on_accent : pal.ink);
            else         onyx_ico_heart(s, kr.x + kr.w / 2, kr.y + kr.h / 2, 17, on ? pal.on_accent : pal.ink, on);
            reg_hit(kr, compact ? HIT_TOGGLE_LYRICS : HIT_FAV_CUR);
        }
    }
    y += ONYX_SLIDER_H + (compact ? 22 : 24);

    /* ---- Primary Disc Row: 88pt White Circle flanked by two 58pt #2E2E31 Discs ---- */
    const int dcx = deck_x + deck_w / 2;
    const int dcy = y + ONYX_DISC_PRIMARY / 2;
    const int pr = ONYX_DISC_PRIMARY / 2;
    const int fr = ONYX_DISC_FLANK / 2;
    const int foff = pr + ONYX_DISC_GAP + fr;

    const Rect r_prev{ dcx - foff - fr, dcy - fr, ONYX_DISC_FLANK, ONYX_DISC_FLANK };
    const Rect r_play{ dcx - pr,        dcy - pr, ONYX_DISC_PRIMARY, ONYX_DISC_PRIMARY };
    const Rect r_next{ dcx + foff - fr, dcy - fr, ONYX_DISC_FLANK, ONYX_DISC_FLANK };

    fill_ellipse_aa(s, dcx - foff, dcy, fr, fr, pal.key);
    onyx_ico_prev(s, dcx - foff, dcy, 19, pal.ink);
    reg_hit(r_prev, HIT_PREV);

    fill_ellipse_aa(s, dcx, dcy, pr, pr, pal.accent);
    draw_morph_play_pause(s, static_cast<float>(dcx), static_cast<float>(dcy),
                          32.0f, (has_active_track() && !is_media_paused()) ? 1.0f : 0.0f, pal.on_accent);
    reg_hit(r_play, HIT_PLAY_PAUSE);

    fill_ellipse_aa(s, dcx + foff, dcy, fr, fr, pal.key);
    onyx_ico_next(s, dcx + foff, dcy, 19, pal.ink);
    reg_hit(r_next, HIT_NEXT);
    y = dcy + pr + 18;

    /* ---- Bottom Queue Peek Drawer (Screen 1 mobile archetype) ---- */
    if (compact) {
        const int dw_x = deck_x + ONYX_INSET_STAGE;
        const int dw_w = deck_w - ONYX_INSET_STAGE * 2;
        const int dw_y = std::min(y + 6, g.H - 122);
        const int dw_h = g.H - dw_y + 24;
        if (dw_h >= 92) {
            fill_round_rect_aa(s, dw_x, dw_y, dw_w, dw_h, ONYX_R_CARD, pal.sheet);
            fill_round_rect_aa(s, dw_x + (dw_w - 38) / 2, dw_y + 9, 38, 5, 2, pal.lift);
            onyx_ico_queue(s, dw_x + 22, dw_y + 32, 14, pal.ink3);
            draw_text_centered_bold(s, f, 15.0f, dw_x + 48, dw_x + dw_w - 48, dw_y + 23, pal.ink, "Queue");
            onyx_ico_plus(s, dw_x + dw_w - 22, dw_y + 32, 13, pal.ink3);
            reg_hit(Rect{ dw_x + dw_w - 42, dw_y + 14, 38, 36 }, HIT_IMPORT_MEDIA);
            reg_hit(Rect{ dw_x, dw_y, dw_w - 44, 46 }, HIT_DRAWER_QUEUE);

            const int nxt_idx = !g.tracks.empty() ? pick_next(g.playing_idx, 1) : -1;
            if (nxt_idx >= 0 && nxt_idx < static_cast<int>(g.tracks.size())) {
                const Track& nt = g.tracks[nxt_idx];
                const int ry = dw_y + 52;
                const Rect nr{ dw_x + 12, ry, dw_w - 24, ONYX_THM_DRAWER_H + 8 };
                blit_rgb_round_fit(s, nr.x, ry + 2, ONYX_THM_DRAWER_W, ONYX_THM_DRAWER_H,
                                   track_poster_px(nt), POSTER_W, POSTER_H, ONYX_R_THUMB_SM);
                char db[16] = "--:--";
                if (nt.dur > 0.5) fmt_time(nt.dur, db, sizeof(db));
                onyx_draw_thumb_badge(s, f, nr.x, ry + 2, ONYX_THM_DRAWER_W, ONYX_THM_DRAWER_H, db);

                const int rem = std::max(0, static_cast<int>(g.vis_idx.size()) - 1);
                char cb[16]{}; snprintf(cb, sizeof(cb), "+%d", rem);
                onyx_draw_count_pill(s, f, nr.x + nr.w - 42, ry + 14, 42, 30, cb, &pal);

                const int ix = nr.x + ONYX_THM_DRAWER_W + 12;
                const int iw = std::max(40, (nr.x + nr.w - 50) - ix);
                draw_text_max_bold(s, f, ONYX_FS_COMPACT_TITLE, ix, ry + 8, pal.ink, nt.title.c_str(), iw);
                std::string up = "UP NEXT · " + to_upper_ascii(!nt.artist.empty() ? nt.artist : nt.fmt);
                draw_text_max_bold(s, f, ONYX_FS_CAPS, ix, ry + 30, pal.ink3, up.c_str(), iw);
                reg_hit(nr, HIT_DRAWER_NEXT, nxt_idx);
            }
        }
    } else {
        /* Desktop Right Column: Live Lyrics / Subtitles OR Queue Step Rows on true black */
        const int rx = deck_x + deck_w + 28;
        const int rw = std::max(260, (g.W - deck_x) - rx);
        const int ry = 18;
        const int rh = g.H - 120;

        /* Clean minimalist header row */
        const char* rhead = g.focus_right_queue ? "播放队列" : (g.playing_is_video ? "视频字幕 · 章节" : "同步歌词");
        draw_text_bold(s, f, ONYX_FS_SECTION, rx, ry + 6, pal.ink, rhead);
        const Rect sw_r{ rx + rw - 118, ry, 118, 34 };
        fill_round_rect_aa(s, sw_r.x, sw_r.y, sw_r.w, sw_r.h, 17, pal.key);
        draw_text_centered_bold(s, f, 12.5f, sw_r.x, sw_r.x + sw_r.w, sw_r.y + 8, pal.ink,
                                g.focus_right_queue ? "查看歌词" : "查看队列");
        reg_hit(sw_r, HIT_TOGGLE_LYRICS);

        if (g.focus_right_queue) {
            const int qy0 = ry + 48;
            int qy = qy0;
            const int nvis = static_cast<int>(g.vis_idx.size());
            int start_p = 0;
            for (int p = 0; p < nvis; ++p) if (g.vis_idx[p] == g.playing_idx) { start_p = p; break; }
            for (int k = 0; k < 10 && start_p + k < nvis && qy + ONYX_STEP_ROW_H < ry + rh; ++k) {
                const int ti = g.vis_idx[start_p + k];
                const Track& tr = g.tracks[ti];
                const bool is_cur = (ti == g.playing_idx);
                const Rect sr{ rx, qy, rw, ONYX_STEP_ROW_H };
                if (is_cur) fill_round_rect_aa(s, sr.x, sr.y, sr.w, sr.h, ONYX_R_STEP_ROW, pal.sheet);
                onyx_draw_status_disc(s, f, sr.x + 22, sr.y + 25, is_cur ? 1 : (tr.played_cnt > 0 ? 2 : 0),
                                      start_p + k + 1, &pal);
                draw_text_max_bold(s, f, ONYX_FS_STEP_TITLE, sr.x + 48, sr.y + 7,
                                   is_cur ? pal.ink : pal.ink2, tr.title.c_str(), rw - 116);
                std::string meta_s = std::string(tr.is_video ? "VIDEO · " : "") + tr.fmt +
                                     (!tr.artist.empty() ? (" · " + tr.artist) : "");
                draw_text_max_bold(s, f, ONYX_FS_CAPS, sr.x + 48, sr.y + 29, pal.ink3, meta_s.c_str(), rw - 116);
                char db[16] = "--:--";
                if (tr.dur > 0.5) fmt_time(tr.dur, db, sizeof(db));
                draw_text_right_bold(s, f, ONYX_FS_TRAILING, sr.x + rw - 14, sr.y + 16,
                                     is_cur ? pal.ink : pal.ink3, db);
                g.media_hits.push_back(MediaRowHit{ sr, Rect{}, ti });
                qy += ONYX_STEP_ROW_H + 2;
            }
        } else {
            draw_lyrics_column(rx, ry + 48, rw, rh - 52, mx, my);
        }
        draw_floating_tab_capsule(mx, my, 1);
    }
}

/* ============================================================================
 * SCREEN 2: QUEUE & MEDIA LIBRARY (Pinned Now Bar + Media Rows + 16:9 Posters)
 * ============================================================================ */
void draw_queue_screen(int mx, int my) {
    Canvas* s = g.screen.get();
    Font* f = g.font.get();
    const OnyxPalette& pal = g.pal;
    canvas_clear(s, pal.page);

    const bool compact = is_compact_ui();
    const int col_w = compact ? g.W : std::min(g.W - 40, 1040);
    const int col_x = (g.W - col_w) / 2;

    /* 1. Pinned Now Bar at very top (12pt inset) */
    const int now_h = draw_now_bar(col_x + ONYX_INSET_SURFACE, 10, col_w - ONYX_INSET_SURFACE * 2, mx, my);

    /* 2. Centered Header with 38pt small discs: Import Video/Media (+) left, Rescan/Folder right */
    const int hdr_y = 10 + now_h + 14;
    const Rect b_imp{ col_x + 16, hdr_y, ONYX_DISC_SM, ONYX_DISC_SM };
    const Rect b_dir{ col_x + 16 + ONYX_DISC_SM + 8, hdr_y, ONYX_DISC_SM, ONYX_DISC_SM };
    const Rect b_ref{ col_x + col_w - 16 - ONYX_DISC_SM, hdr_y, ONYX_DISC_SM, ONYX_DISC_SM };
    const Rect b_view{ b_ref.x - 8 - ONYX_DISC_SM, hdr_y, ONYX_DISC_SM, ONYX_DISC_SM };

    fill_ellipse_aa(s, b_imp.x + 19, b_imp.y + 19, 19, 19, pal.key);
    onyx_ico_plus(s, b_imp.x + 19, b_imp.y + 19, 15, pal.ink);
    reg_hit(b_imp, HIT_IMPORT_MEDIA);

    fill_ellipse_aa(s, b_dir.x + 19, b_dir.y + 19, 19, 19, pal.key);
    onyx_ico_folder(s, b_dir.x + 19, b_dir.y + 19, 16, pal.ink);
    reg_hit(b_dir, HIT_ADD_DIR);

    fill_ellipse_aa(s, b_ref.x + 19, b_ref.y + 19, 19, 19, pal.key);
    onyx_ico_refresh(s, b_ref.x + 19, b_ref.y + 19, 7, pal.ink);
    reg_hit(b_ref, HIT_RESCAN);

    if (!compact) {
        fill_ellipse_aa(s, b_view.x + 19, b_view.y + 19, 19, 19, pal.key);
        if (g.view_grid) onyx_ico_queue(s, b_view.x + 19, b_view.y + 19, 15, pal.ink);
        else             onyx_ico_video(s, b_view.x + 19, b_view.y + 19, 16, pal.ink);
        reg_hit(b_view, HIT_VIEW_TOGGLE);
    }

    double tot_dur = 0.0;
    int vid_cnt = 0;
    for (int idx : g.vis_idx) {
        if (g.tracks[idx].dur > 0.0) tot_dur += g.tracks[idx].dur;
        if (g.tracks[idx].is_video) ++vid_cnt;
    }
    char qsub[96]{};
    const int tot_min = static_cast<int>(tot_dur / 60.0);
    const int tot_sec = static_cast<int>(tot_dur) % 60;
    snprintf(qsub, sizeof(qsub), "%d items · %d video · %d min %d s",
             static_cast<int>(g.vis_idx.size()), vid_cnt, tot_min, tot_sec);
    draw_text_centered_bold(s, f, 18.0f, b_dir.x + b_dir.w + 8, (compact ? b_ref.x : b_view.x) - 8,
                            hdr_y + 1, pal.ink, "Queue");
    draw_text_centered(s, f, ONYX_FS_META, b_dir.x + b_dir.w + 8, (compact ? b_ref.x : b_view.x) - 8,
                       hdr_y + 23, pal.ink3, qsub);

    /* 3. Scrollable Media Area (Search Capsule + Filter Pills + Media Rows) */
    const int list_y0 = hdr_y + ONYX_DISC_SM + 12;
    const int list_h = std::max(120, g.H - list_y0);
    g.rc_list_area = Rect{ col_x, list_y0, col_w, list_h };
    canvas_set_clip(s, col_x, list_y0, col_x + col_w, g.H);

    const int start_y = list_y0 - static_cast<int>(g.scroll_px);
    int y = start_y;

    /* 46pt #17171A Search Capsule (no border, DESIGN.md §4) */
    const Rect sb{ col_x + ONYX_INSET_SURFACE, y, col_w - ONYX_INSET_SURFACE * 2, 42 };
    fill_round_rect_aa(s, sb.x, sb.y, sb.w, sb.h, sb.h / 2, pal.sheet);
    onyx_ico_search(s, sb.x + 20, sb.y + 21, 6, g.search_focused ? pal.ink : pal.ink3);
    if (!g.search_q.empty()) {
        draw_text_max_bold(s, f, 14.5f, sb.x + 38, sb.y + 12, pal.ink, g.search_q.c_str(), sb.w - 76);
        const Rect clr{ sb.x + sb.w - 34, sb.y + 7, 28, 28 };
        fill_ellipse_aa(s, clr.x + 14, clr.y + 14, 12, 12, pal.key);
        onyx_ico_close(s, clr.x + 14, clr.y + 14, 8, pal.ink);
        reg_hit(clr, HIT_SEARCH_CLR);
    } else {
        draw_text_max(s, f, 14.5f, sb.x + 38, sb.y + 12, pal.ink3, "搜索视频、歌曲或艺人...", sb.w - 50);
    }
    reg_hit(Rect{ sb.x, sb.y, sb.w - (g.search_q.empty() ? 0 : 38), sb.h }, HIT_SEARCH_BOX);
    y += 50;

    /* Monochrome Filter & Action Capsules (#2E2E31 resting, #FFFFFF black-label active) */
    {
        static constexpr const char* kFlts[5] = { "全部", "视频", "音频", "喜欢", "无损" };
        int fx = col_x + ONYX_INSET_SURFACE;
        for (int i = 0; i < 5; ++i) {
            const int fw = text_width_bold(f, 12.5f, kFlts[i]) + 22;
            if (fx + fw > col_x + col_w - 12) break;
            const Rect fr{ fx, y, fw, 30 };
            const bool act = (g.fmt_filter == i);
            fill_round_rect_aa(s, fr.x, fr.y, fr.w, fr.h, 15, act ? pal.accent : pal.key);
            draw_text_centered_bold(s, f, 12.5f, fr.x, fr.x + fr.w, fr.y + 7,
                                    act ? pal.on_accent : pal.ink2, kFlts[i]);
            if (fr.y + fr.h > list_y0 && fr.y < g.H) reg_hit(fr, HIT_FILTER, i);
            fx += fw + 6;
        }
        /* Import Video capsule on trailing edge when space permits */
        static constexpr const char* kSorts[4] = { "默认", "名称", "艺人", "格式" };
        const int sw = text_width_bold(f, 12.0f, kSorts[g.sort_mode & 3]) + 20;
        if (col_x + col_w - ONYX_INSET_SURFACE - sw > fx + 6) {
            const Rect sr{ col_x + col_w - ONYX_INSET_SURFACE - sw, y, sw, 30 };
            fill_round_rect_aa(s, sr.x, sr.y, sr.w, sr.h, 15, pal.key);
            draw_text_centered_bold(s, f, 12.0f, sr.x, sr.x + sr.w, sr.y + 7, pal.ink2, kSorts[g.sort_mode & 3]);
            if (sr.y + sr.h > list_y0 && sr.y < g.H) reg_hit(sr, HIT_SORT);
        }
        y += 40;
    }

    const int nvis = static_cast<int>(g.vis_idx.size());
    if (nvis == 0) {
        /* Empty state with Hue Card invite to import video/folder */
        const int cw = std::min(col_w - 24, 480);
        const int cx0 = col_x + (col_w - cw) / 2;
        onyx_draw_hue_card(s, cx0, y + 12, cw, 176, ONYX_R_CARD, ONYX_HUE_NAVY);
        draw_text_bold(s, f, ONYX_FS_CAPS, cx0 + 20, y + 32, onyx_with_a(ONYX_COL_WHITE, ONYX_HUE_LABEL_A), "ORPHEUS MEDIA");
        draw_text_bold(s, f, 26.0f, cx0 + 20, y + 52, ONYX_COL_WHITE, "导入视频或音乐");
        draw_text_max(s, f, 13.0f, cx0 + 20, y + 86, onyx_with_a(ONYX_COL_WHITE, ONYX_HUE_SUB_A),
                      "支持 MP4 / MKV / MOV / AVI / WebM / FLV 及 FLAC / WAV / MP3", cw - 40);
        const Rect cta{ cx0 + 20, y + 122, 136, ONYX_CAPSULE_H };
        fill_round_rect_aa(s, cta.x, cta.y, cta.w, cta.h, cta.h / 2, ONYX_COL_WHITE);
        onyx_ico_plus(s, cta.x + 22, cta.y + cta.h / 2, 13, ONYX_COL_ON_WHITE);
        draw_text_bold(s, f, ONYX_FS_BTN, cta.x + 36, cta.y + 13, ONYX_COL_ON_WHITE, "导入视频");
        reg_hit(cta, HIT_IMPORT_MEDIA);

        const Rect dir_k{ cta.x + cta.w + 10, y + 122, ONYX_KEY_SZ, ONYX_KEY_SZ };
        fill_round_rect_aa_a(s, dir_k.x, dir_k.y, dir_k.w, dir_k.h, ONYX_R_KEY, COL(0, 0, 0, 255), 78);
        onyx_ico_folder(s, dir_k.x + 23, dir_k.y + 23, 17, ONYX_COL_WHITE);
        reg_hit(dir_k, HIT_ADD_DIR);
        y += 208;
    } else if (!compact && g.view_grid) {
        /* Desktop 16:9 Poster Grid mode */
        const int pad = ONYX_INSET_SURFACE;
        const int avail = col_w - pad * 2;
        constexpr int gap = 16;
        const int cols = std::clamp((avail + gap) / (220 + gap), 2, 4);
        const int cw = (avail - gap * (cols - 1)) / cols;
        const int th = (cw * 9) / 16;
        const int ch = th + 62;

        for (int p = 0; p < nvis; ++p) {
            const int row = p / cols, col = p % cols;
            const int rx = col_x + pad + col * (cw + gap);
            const int ry = y + row * (ch + gap);
            if (ry + ch < list_y0 - 20 || ry > g.H + 20) continue;
            const int idx = g.vis_idx[p];
            Track& tr = g.tracks[idx];
            const bool is_cur = (idx == g.playing_idx) || (g.playing_idx < 0 && p == 0);
            const Rect card{ rx - 6, ry - 6, cw + 12, ch + 6 };
            if (is_cur) fill_round_rect_aa(s, card.x, card.y, card.w, card.h, ONYX_R_ROW, pal.sheet);

            blit_rgb_round_fit(s, rx, ry, cw, th, track_poster_px(tr), POSTER_W, POSTER_H, ONYX_R_THUMB);
            char db[20] = "--:--";
            if (tr.dur > 0.5) fmt_time(tr.dur, db, sizeof(db));
            char badge[36]{};
            if (tr.is_video) snprintf(badge, sizeof(badge), "%s %s", tr.fmt, db);
            else             snprintf(badge, sizeof(badge), "%s", db);
            onyx_draw_thumb_badge(s, f, rx, ry, cw, th, badge);

            draw_text_max_bold(s, f, 15.5f, rx, ry + th + 8, pal.ink, tr.title.c_str(), cw - 30);
            std::string sub = to_upper_ascii(!tr.artist.empty() ? tr.artist : tr.fmt);
            draw_text_max_bold(s, f, ONYX_FS_CAPS, rx, ry + th + 31, pal.ink2, sub.c_str(), cw - 30);
            if (is_cur) onyx_draw_pill_tag(s, f, rx, ry + th + 46, (idx == g.playing_idx) ? "NOW" : "UP NEXT", &pal);

            const Rect frc{ rx + cw - 28, ry + th + 8, 28, 28 };
            onyx_ico_heart(s, frc.x + 14, frc.y + 14, 15, tr.fav ? pal.accent : pal.lift, tr.fav);
            if (card.y + card.h > list_y0 && card.y < g.H) g.media_hits.push_back(MediaRowHit{ card, frc, idx });
        }
        const int nrows = (nvis + cols - 1) / cols;
        y += nrows * (ch + gap) + 16;
    } else {
        /* Authentic Onyx Chapters Media Rows (DESIGN.md §4):
         * 132x74 16:9 poster thumb (10pt radius) + bottom-right 72% black badge,
         * ONLY active/up-next row raised on #17171A (19pt radius) with white Pill Tag;
         * all other rows BARE on #000000 with ZERO dividers! */
        constexpr int row_h = ONYX_THM_MEDIA_H + 18; /* 92pt */
        const int rx = col_x + ONYX_INSET_STAGE;
        const int rw = col_w - ONYX_INSET_STAGE * 2;

        for (int p = 0; p < nvis; ++p) {
            const int ry = y + p * row_h;
            if (ry + row_h < list_y0 - 20 || ry > g.H + 20) continue;
            const int idx = g.vis_idx[p];
            Track& tr = g.tracks[idx];
            const bool is_cur = (idx == g.playing_idx) || (g.playing_idx < 0 && p == 0);
            const Rect row_rc{ rx, ry, rw, row_h };

            if (is_cur) {
                fill_round_rect_aa(s, row_rc.x, row_rc.y, row_rc.w, row_rc.h, ONYX_R_ROW, pal.sheet);
            }

            const int tx = row_rc.x + 10, ty = row_rc.y + 9;
            blit_rgb_round_fit(s, tx, ty, ONYX_THM_MEDIA_W, ONYX_THM_MEDIA_H,
                               track_poster_px(tr), POSTER_W, POSTER_H, ONYX_R_THUMB);
            if (tr.cached_dur_val != tr.dur) {
                if (tr.dur > 0.5) fmt_time(tr.dur, tr.cached_dur_s, sizeof(tr.cached_dur_s));
                else snprintf(tr.cached_dur_s, sizeof(tr.cached_dur_s), "%s", tr.fmt);
                tr.cached_dur_val = tr.dur;
            }
            onyx_draw_thumb_badge(s, f, tx, ty, ONYX_THM_MEDIA_W, ONYX_THM_MEDIA_H, tr.cached_dur_s);

            /* Trailing favorite disc (white disc + black check/heart if fav, quiet #3D3C41 grip otherwise) */
            const Rect frc{ row_rc.x + row_rc.w - 44, row_rc.y + (row_h - 36) / 2, 36, 36 };
            if (tr.fav) {
                fill_ellipse_aa(s, frc.x + 18, frc.y + 18, 13, 13, pal.accent);
                onyx_ico_check(s, frc.x + 18, frc.y + 18, 11, pal.on_accent);
            } else {
                onyx_ico_grip(s, frc.x + 18, frc.y + 18, 14, pal.lift);
            }

            const int ix = tx + ONYX_THM_MEDIA_W + 14;
            const int iw = std::max(60, frc.x - ix - 8);
            draw_text_max_bold(s, f, ONYX_FS_ROW_TITLE, ix, ty + 4, is_cur ? pal.ink : pal.ink, tr.title.c_str(), iw);

            std::string caps_line = to_upper_ascii(!tr.artist.empty() ? tr.artist : tr.fmt);
            if (tr.is_video && caps_line.find("VIDEO") == std::string::npos) caps_line = "VIDEO · " + caps_line;
            draw_text_max_bold(s, f, ONYX_FS_CAPS, ix, ty + 28, pal.ink2, caps_line.c_str(), iw);

            int mx_line = ix;
            if (is_cur) {
                const int pw = onyx_draw_pill_tag(s, f, mx_line, ty + 46,
                                                  (idx == g.playing_idx) ? "Playing" : "Up next", &pal);
                mx_line += pw + 8;
            }
            char meta_s[96]{};
            if (tr.is_video) snprintf(meta_s, sizeof(meta_s), "%s · Video stage", tr.fmt);
            else             snprintf(meta_s, sizeof(meta_s), "%s%s%s", tr.fmt, !tr.album.empty() ? " · " : "", tr.album.c_str());
            draw_text_max(s, f, ONYX_FS_META, mx_line, ty + 47, pal.ink3, meta_s, std::max(40, frc.x - mx_line - 6));

            if (row_rc.y + row_rc.h > list_y0 && row_rc.y < g.H) {
                g.media_hits.push_back(MediaRowHit{ row_rc, frc, idx });
            }
        }
        y += nvis * row_h + 12;
    }

    g.page_content_h = static_cast<float>(y - start_y + 130);
    canvas_reset_clip(s);
    draw_floating_tab_capsule(mx, my);
}

/* ============================================================================
 * SCREEN 3: SUMMARY & CLOUD HUB (Hero Figure + 7-Bar Chart + Stat Tiles + Tally Rows / Lua Plugins)
 * ============================================================================ */
void draw_cloud_plugins_body(int col_x, int col_w, int list_y0, int& y, int mx, int my) {
    Canvas* s = g.screen.get();
    Font* f = g.font.get();
    const OnyxPalette& pal = g.pal;
    const int lx = col_x + ONYX_INSET_SURFACE;
    const int aw = col_w - ONYX_INSET_SURFACE * 2;
    auto vis_ok = [&](Rect r) { return r.y + r.h > list_y0 && r.y < g.H; };

    /* Browse / Manage Segmented Pills */
    {
        const Rect b0{ lx, y, 96, 34 }, b1{ lx + 104, y, 96, 34 };
        fill_round_rect_aa(s, b0.x, b0.y, b0.w, b0.h, 17, g.plg_subtab == 0 ? pal.accent : pal.key);
        draw_text_centered_bold(s, f, 12.5f, b0.x, b0.x + b0.w, b0.y + 9, g.plg_subtab == 0 ? pal.on_accent : pal.ink2, "浏览音源");
        fill_round_rect_aa(s, b1.x, b1.y, b1.w, b1.h, 17, g.plg_subtab == 1 ? pal.accent : pal.key);
        draw_text_centered_bold(s, f, 12.5f, b1.x, b1.x + b1.w, b1.y + 9, g.plg_subtab == 1 ? pal.on_accent : pal.ink2, "管理扩展");
        if (vis_ok(b0)) reg_hit(b0, PLG_TAB_BROWSE, 0);
        if (vis_ok(b1)) reg_hit(b1, PLG_TAB_MANAGE, 1);
        y += 46;
    }

    if (g.plg_subtab == 1 || g.plg_list.empty()) {
        fill_round_rect_aa(s, lx, y, aw, 86, ONYX_R_TILE, pal.sheet);
        draw_text_bold(s, f, 15.0f, lx + 16, y + 14, pal.ink, "扩展插件目录（直接拖入 .lua 安装）");
        draw_text_max(s, f, 12.0f, lx + 16, y + 38, pal.ink3, plugin_dir_path().c_str(), aw - 32);
        const Rect r1{ lx + 16, y + 54, 86, 26 }, r2{ lx + 110, y + 54, 86, 26 };
        fill_round_rect_aa(s, r1.x, r1.y, r1.w, r1.h, 13, pal.accent);
        draw_text_centered_bold(s, f, 11.5f, r1.x, r1.x + r1.w, r1.y + 5, pal.on_accent, "扫描插件");
        fill_round_rect_aa(s, r2.x, r2.y, r2.w, r2.h, 13, pal.key);
        draw_text_centered_bold(s, f, 11.5f, r2.x, r2.x + r2.w, r2.y + 5, pal.ink, "清理缓存");
        if (vis_ok(r1)) reg_hit(r1, PLG_RESCAN);
        if (vis_ok(r2)) reg_hit(r2, PLG_CLEAR_CACHE);
        y += 100;

        for (int pi = 0; pi < static_cast<int>(g.plg_list.size()); ++pi) {
            const auto& plg = g.plg_list[pi];
            const int ch = 82 + static_cast<int>(plg.config_fields.size()) * 42;
            fill_round_rect_aa(s, lx, y, aw, ch, ONYX_R_TILE, pal.sheet);
            draw_text_max_bold(s, f, 15.5f, lx + 16, y + 14, pal.ink, plg.name.c_str(), aw - 160);
            draw_text_max(s, f, 12.0f, lx + 16, y + 38, pal.ink3, plg.description.c_str(), aw - 32);
            const Rect tb{ lx + aw - 134, y + 12, 58, 28 }, rb{ lx + aw - 70, y + 12, 54, 28 };
            fill_round_rect_aa(s, tb.x, tb.y, tb.w, tb.h, 14, plg.enabled ? pal.accent : pal.key);
            draw_text_centered_bold(s, f, 11.5f, tb.x, tb.x + tb.w, tb.y + 6, plg.enabled ? pal.on_accent : pal.ink2,
                                    plg.enabled ? "已启用" : "停用");
            fill_round_rect_aa(s, rb.x, rb.y, rb.w, rb.h, 14, pal.key);
            draw_text_centered_bold(s, f, 11.5f, rb.x, rb.x + rb.w, rb.y + 6, pal.ink2, "移除");
            if (vis_ok(tb)) reg_hit(tb, PLG_TOGGLE, pi, plg.id);
            if (vis_ok(rb)) reg_hit(rb, PLG_REMOVE, pi, plg.id);

            int fy = y + 66;
            for (const auto& cf : plg.config_fields) {
                const Rect cr{ lx + 16, fy, aw - 32, 34 };
                fill_round_rect_aa(s, cr.x, cr.y, cr.w, cr.h, 10, pal.key);
                const bool ed = (g.cfg_editing && g.cfg_edit_pid == plg.id && g.cfg_edit_key == cf.key);
                std::string disp = cf.label + ": " + (ed ? (g.cfg_edit_val + "|") : (!cf.value.empty() ? cf.value : cf.placeholder));
                draw_text_max(s, f, 12.0f, cr.x + 12, cr.y + 9, pal.ink, disp.c_str(), cr.w - 24);
                if (vis_ok(cr)) reg_hit(cr, PLG_CFG_EDIT, pi, plg.id + "\n" + cf.key);
                fy += 40;
            }
            y += ch + 12;
        }
        return;
    }

    /* Cloud Browse: plugin pills + login + quality + inline search + online tracks */
    const PluginInfo* cur_p = nullptr;
    int px = lx;
    for (const auto& plg : g.plg_list) {
        if (!plg.enabled || !plg.valid) continue;
        const int pw = text_width_bold(f, 12.5f, plg.name.c_str()) + 22;
        const Rect pr{ px, y, pw, 30 };
        const bool act = (plg.id == g.active_plugin_id);
        fill_round_rect_aa(s, pr.x, pr.y, pr.w, pr.h, 15, act ? pal.accent : pal.key);
        draw_text_centered_bold(s, f, 12.5f, pr.x, pr.x + pr.w, pr.y + 7, act ? pal.on_accent : pal.ink2, plg.name.c_str());
        if (vis_ok(pr)) reg_hit(pr, PLG_SELECT, 0, plg.id);
        px += pw + 8;
        if (act) cur_p = &plg;
    }
    if (cur_p) {
        int rbx = lx + aw;
        if (cur_p->supports_login || cur_p->supports_cookie_login) {
            std::string ltxt = cur_p->logged_in ? cur_p->nickname : "登录";
            const int lw = std::min(120, text_width_bold(f, 12.0f, ltxt.c_str()) + 22);
            const Rect lr{ rbx - lw, y, lw, 30 };
            fill_round_rect_aa(s, lr.x, lr.y, lr.w, lr.h, 15, cur_p->logged_in ? pal.key : pal.accent);
            draw_text_centered_bold(s, f, 12.0f, lr.x, lr.x + lr.w, lr.y + 7,
                                    cur_p->logged_in ? pal.ink : pal.on_accent, ltxt.c_str());
            if (vis_ok(lr)) reg_hit(lr, cur_p->logged_in ? PLG_LOGOUT : PLG_LOGIN, 0, cur_p->id);
            rbx = lr.x - 8;
        }
        static constexpr const char* q_ids[3] = { "standard", "exhigh", "lossless" };
        static constexpr const char* q_lbl[3] = { "标准", "极高", "无损" };
        if (rbx - px >= 132) {
            int qx = rbx - 126;
            for (int qi = 0; qi < 3; ++qi) {
                const Rect qr{ qx + qi * 42, y, 40, 30 };
                const bool act = (g.plg_quality == q_ids[qi]);
                fill_round_rect_aa(s, qr.x, qr.y, qr.w, qr.h, 15, act ? pal.accent : pal.key);
                draw_text_centered_bold(s, f, 11.0f, qr.x, qr.x + qr.w, qr.y + 8,
                                        act ? pal.on_accent : pal.ink2, q_lbl[qi]);
                if (vis_ok(qr)) reg_hit(qr, PLG_QUALITY, qi, q_ids[qi]);
            }
        }
    }
    y += 42;

    if (cur_p) {
        const Rect sb{ lx, y, aw - 78, 42 };
        g.rc_plg_search = sb;
        fill_round_rect_aa(s, sb.x, sb.y, sb.w, sb.h, 21, pal.sheet);
        onyx_ico_search(s, sb.x + 20, sb.y + 21, 6, g.plg_search_focused ? pal.ink : pal.ink3);
        const std::string& dq = !g.plg_search_q.empty() ? g.plg_search_q : g.search_q;
        draw_text_max(s, f, 14.0f, sb.x + 38, sb.y + 12, dq.empty() ? pal.ink3 : pal.ink,
                      dq.empty() ? "搜索云端曲目（回车）..." : dq.c_str(), sb.w - 50);
        const Rect go{ sb.x + sb.w + 8, y, 70, 42 };
        fill_round_rect_aa(s, go.x, go.y, go.w, go.h, 21, pal.accent);
        draw_text_centered_bold(s, f, 13.0f, go.x, go.x + go.w, go.y + 12, pal.on_accent, "搜索");
        if (vis_ok(go)) reg_hit(go, PLG_SEARCH_GO, 0, cur_p->id);
        y += 54;
    }

    if (!g.plg_snap.playlists.empty()) {
        draw_text_bold(s, f, ONYX_FS_SECTION, lx + 8, y, pal.ink, "云端歌单");
        y += 28;
        int pq = 0;
        for (int i = 0; i < static_cast<int>(g.plg_snap.playlists.size()) && i < 8; ++i) {
            auto& pl = g.plg_snap.playlists[i];
            if (pl.thumb_state == 0 && !pl.cover_url.empty() && pq < 4) {
                pl.thumb_state = 1;
                plugin_async_playlist_thumb(pl.plugin_id, static_cast<size_t>(i), pl.cover_url);
                ++pq;
            }
            const Rect pr{ lx, y, aw, 54 };
            fill_round_rect_aa(s, pr.x, pr.y, pr.w, pr.h, ONYX_R_STEP_ROW, pal.sheet);
            const uint32_t* pimg = !pl.thumb.empty() ? pl.thumb.data()
                                                     : g.default_posters[i % ONYX_HUE_COUNT].data();
            blit_rgb_round_fit(s, pr.x + 10, pr.y + 9, ONYX_THM_TALLY_W, ONYX_THM_TALLY_H,
                               pimg, !pl.thumb.empty() ? 160 : POSTER_W, !pl.thumb.empty() ? 160 : POSTER_H, ONYX_R_THUMB_XS);
            draw_text_max_bold(s, f, 15.0f, pr.x + 86, pr.y + 10, pal.ink, pl.name.c_str(), aw - 140);
            char tc[32]{}; snprintf(tc, sizeof(tc), "%d tracks", pl.track_count);
            draw_text_bold(s, f, ONYX_FS_CAPS, pr.x + 86, pr.y + 32, pal.ink3, tc);
            if (vis_ok(pr)) reg_hit(pr, PLG_PLAYLIST, i, pl.id);
            y += 60;
        }
        y += 8;
    }

    if (!g.plg_snap.tracks.empty()) {
        draw_text_bold(s, f, ONYX_FS_SECTION, lx + 8, y, pal.ink, "在线曲目");
        y += 28;
        int tq = 0;
        for (int i = 0; i < static_cast<int>(g.plg_snap.tracks.size()); ++i) {
            auto& tr = g.plg_snap.tracks[i];
            if (tr.thumb_state == 0 && !tr.cover_url.empty() && tq < 4) {
                tr.thumb_state = 1;
                plugin_async_thumb(tr.plugin_id, static_cast<size_t>(i), tr.cover_url);
                ++tq;
            }
            const Rect rr{ lx, y, aw, 64 };
            const bool is_p = (g.playing_online && tr.id == g.online_play_id && tr.plugin_id == g.online_play_pid);
            if (is_p) fill_round_rect_aa(s, rr.x, rr.y, rr.w, rr.h, ONYX_R_STEP_ROW, pal.sheet);
            const uint32_t* timg = !tr.thumb.empty() ? tr.thumb.data()
                                                     : g.default_posters[i % ONYX_HUE_COUNT].data();
            blit_rgb_round_fit(s, rr.x + 10, rr.y + 10, ONYX_THM_NOW_W, ONYX_THM_NOW_H,
                               timg, !tr.thumb.empty() ? 160 : POSTER_W, !tr.thumb.empty() ? 160 : POSTER_H, ONYX_R_THUMB_SM);
            draw_text_max_bold(s, f, 15.5f, rr.x + 100, rr.y + 12, pal.ink, tr.title.c_str(), aw - 160);
            draw_text_max_bold(s, f, ONYX_FS_CAPS, rr.x + 100, rr.y + 36, pal.ink3,
                               to_upper_ascii(tr.artist).c_str(), aw - 160);
            char ds[16] = "--:--";
            if (tr.dur > 0.5) fmt_time(tr.dur, ds, sizeof(ds));
            draw_text_right_bold(s, f, ONYX_FS_TRAILING, rr.x + rr.w - 14, rr.y + 22,
                                 is_p ? pal.ink : pal.ink3, ds);
            if (vis_ok(rr)) reg_hit(rr, PLG_TRACK, i, tr.id);
            y += 66;
        }
    }
    (void)mx; (void)my;
}

void draw_stats_screen(int mx, int my) {
    Canvas* s = g.screen.get();
    Font* f = g.font.get();
    const OnyxPalette& pal = g.pal;
    canvas_clear(s, pal.page);

    const bool compact = is_compact_ui();
    const int col_w = compact ? g.W : std::min(g.W - 40, 960);
    const int col_x = (g.W - col_w) / 2;

    /* Overview Header: 32pt 800 title + 13pt Ink-3 subtitle + trailing 40pt disc (Cloud toggle) */
    const int hx = col_x + ONYX_MARGIN_TEXT;
    const int hy = 16;
    std::time_t now_t = std::time(nullptr);
    std::tm tm_now{};
#ifdef _WIN32
    localtime_s(&tm_now, &now_t);
#else
    localtime_r(&now_t, &tm_now);
#endif
    char date_sub[96]{};
    snprintf(date_sub, sizeof(date_sub), "Last 7 days · %d/%d · %d media items",
             tm_now.tm_mon + 1, tm_now.tm_mday, static_cast<int>(g.tracks.size()));
    draw_text_bold(s, f, ONYX_FS_PAGE_TITLE, hx, hy, pal.ink, g.stats_cloud_mode ? "Cloud Hub" : "Library");
    draw_text(s, f, ONYX_FS_SUBTITLE, hx, hy + 40, pal.ink3,
              g.stats_cloud_mode ? "Lua SDK 外部音源扩展" : date_sub);

    const Rect cbtn{ col_x + col_w - ONYX_MARGIN_TEXT - ONYX_DISC_HDR, hy + 6, ONYX_DISC_HDR, ONYX_DISC_HDR };
    fill_ellipse_aa(s, cbtn.x + 20, cbtn.y + 20, 20, 20, g.stats_cloud_mode ? pal.accent : pal.key);
    if (g.stats_cloud_mode) onyx_ico_bars(s, cbtn.x + 20, cbtn.y + 20, 16, pal.on_accent);
    else                    onyx_ico_cloud(s, cbtn.x + 20, cbtn.y + 20, 17, pal.ink);
    reg_hit(cbtn, g.stats_cloud_mode ? HIT_STATS_MODE_SUMMARY : HIT_STATS_MODE_CLOUD);

    const int list_y0 = hy + 68;
    g.rc_list_area = Rect{ col_x, list_y0, col_w, std::max(120, g.H - list_y0) };
    canvas_set_clip(s, col_x, list_y0, col_x + col_w, g.H);

    const int start_y = list_y0 - static_cast<int>(g.scroll_px);
    int y = start_y;

    if (g.stats_cloud_mode) {
        draw_cloud_plugins_body(col_x, col_w, list_y0, y, mx, my);
        g.page_content_h = static_cast<float>(y - start_y + 130);
        canvas_reset_clip(s);
        draw_floating_tab_capsule(mx, my);
        return;
    }

    /* 1. Hero Figure: 64pt 800 white numerals + 24pt 800 Ink-2 units on same baseline */
    int total_mins = 0;
    for (int v : g.week_mins) total_mins += v;
    const int hrs = total_mins / 60;
    const int mns = total_mins % 60;
    char h_s[16]{}, m_s[16]{};
    snprintf(h_s, sizeof(h_s), "%d", hrs);
    snprintf(m_s, sizeof(m_s), "%d", mns);
    int fx = hx;
    draw_text_bold(s, f, ONYX_FS_HERO, fx, y, pal.ink, h_s);
    fx += text_width_bold(f, ONYX_FS_HERO, h_s) + 5;
    draw_text_bold(s, f, ONYX_FS_HERO_UNIT, fx, y + 34, pal.ink2, "h");
    fx += text_width_bold(f, ONYX_FS_HERO_UNIT, "h") + 10;
    draw_text_bold(s, f, ONYX_FS_HERO, fx, y, pal.ink, m_s);
    fx += text_width_bold(f, ONYX_FS_HERO, m_s) + 5;
    draw_text_bold(s, f, ONYX_FS_HERO_UNIT, fx, y + 34, pal.ink2, "min");
    y += 78;

    /* 2. 7-Bar Monochrome Chart (ONLY today's bar white!) */
    static const char* kDays[7] = { "S", "M", "T", "W", "T", "F", "S" };
    const int today_idx = (tm_now.tm_wday >= 0 && tm_now.tm_wday < 7) ? tm_now.tm_wday : 6;
    const int max_bar_h = compact ? 114 : 138;
    onyx_draw_bar_chart(s, f, hx, y, col_w - ONYX_MARGIN_TEXT * 2, max_bar_h,
                        7, g.week_mins.data(), kDays, today_idx, &pal);
    y += max_bar_h + 52;

    /* 3. Two #17171A Stat Tiles (22pt radius, 116pt tall, 10pt apart) */
    int vid_n = 0, fav_n = 0, los_n = 0;
    for (const auto& t : g.tracks) {
        if (t.is_video) ++vid_n;
        if (t.fav) ++fav_n;
        if (!t.is_video && (std::strcmp(t.fmt, "FLAC") == 0 || std::strcmp(t.fmt, "WAV") == 0 || std::strcmp(t.fmt, "AIFF") == 0))
            ++los_n;
    }
    const int tile_x = col_x + ONYX_INSET_SURFACE;
    const int tile_w = (col_w - ONYX_INSET_SURFACE * 2 - 10) / 2;
    {
        /* Left Tile: VIDEOS & MEDIA */
        const Rect t1{ tile_x, y, tile_w, ONYX_STAT_TILE_H };
        fill_round_rect_aa(s, t1.x, t1.y, t1.w, t1.h, ONYX_R_TILE, pal.sheet);
        draw_text_bold(s, f, ONYX_FS_CAPS, t1.x + 14, t1.y + 14, pal.ink3, "VIDEOS & AUDIO");
        char vn[16]{}; snprintf(vn, sizeof(vn), "%d", static_cast<int>(g.tracks.size()));
        draw_text_bold(s, f, ONYX_FS_TILE_FIG, t1.x + 14, t1.y + 34, pal.ink, vn);
        const int vw = text_width_bold(f, ONYX_FS_TILE_FIG, vn);
        char vu[24]{}; snprintf(vu, sizeof(vu), "%d video", vid_n);
        draw_text_bold(s, f, ONYX_FS_TILE_UNIT, t1.x + 18 + vw, t1.y + 47, pal.ink2, vu);
        /* 7 dots indicator (white = active day/bucket, #3D3C41 = rest) */
        for (int d = 0; d < 7; ++d) {
            fill_ellipse_aa(s, t1.x + 18 + d * 14, t1.y + t1.h - 20, 4, 4,
                            g.week_mins[d] > 0 ? pal.accent : pal.lift);
        }

        /* Right Tile: SPEED DIAL (compact Dotted Slider inside tile!) */
        const Rect t2{ tile_x + tile_w + 10, y, tile_w, ONYX_STAT_TILE_H };
        fill_round_rect_aa(s, t2.x, t2.y, t2.w, t2.h, ONYX_R_TILE, pal.sheet);
        draw_text_bold(s, f, ONYX_FS_CAPS, t2.x + 14, t2.y + 14, pal.ink3, "USUAL SPEED");
        char sp_s[16]{}; snprintf(sp_s, sizeof(sp_s), "%.1f", static_cast<double>(g.play_speed));
        draw_text_bold(s, f, ONYX_FS_TILE_FIG, t2.x + 14, t2.y + 34, pal.ink, sp_s);
        const int sw = text_width_bold(f, ONYX_FS_TILE_FIG, sp_s);
        draw_text_bold(s, f, ONYX_FS_TILE_UNIT, t2.x + 18 + sw, t2.y + 47, pal.ink2, "x speed");

        const Rect cs{ t2.x + 12, t2.y + t2.h - 40, t2.w - 24, ONYX_SLIDER_MINI_H };
        g.rc_tile_slider = cs;
        g.ui_tsld_x0 = cs.x + 14;
        g.ui_tsld_x1 = cs.x + cs.w - 14;
        const float sf = clampf((g.play_speed - 0.5f) / 1.5f, 0.0f, 1.0f);
        onyx_draw_dotted_slider(s, f, cs.x, cs.y, cs.w, cs.h, sf, sp_s, 1, 0, &pal);
    }
    y += ONYX_STAT_TILE_H + 26;

    /* 4. Section Head + Tally Rows (64x36 16:9 poster + title + X of Y + notched tally rail) */
    const int tot_t = std::max(1, static_cast<int>(g.tracks.size()));
    draw_text_bold(s, f, ONYX_FS_SECTION, hx, y, pal.ink, "Media breakdown");
    char tright[32]{};
    snprintf(tright, sizeof(tright), "%d of %d", vid_n + fav_n, tot_t);
    draw_text_right_bold(s, f, ONYX_FS_TRAILING, col_x + col_w - ONYX_MARGIN_TEXT, y + 3, pal.ink3, tright);
    y += 30;

    struct TallyItem { const char* name; int done; int total; int hue; int filt; };
    const int aud_n = std::max(0, static_cast<int>(g.tracks.size()) - vid_n);
    const TallyItem items[4] = {
        { "Imported Videos",  std::min(5, vid_n > 0 ? std::max(1, (vid_n * 5 + tot_t - 1) / tot_t) : 0), 5, ONYX_HUE_SUN,       FILT_VIDEO },
        { "Lossless Audio",   std::min(5, los_n > 0 ? std::max(1, (los_n * 5 + tot_t - 1) / tot_t) : 0), 5, ONYX_HUE_NAVY,      FILT_LOSSLESS },
        { "Favorites",        std::min(6, fav_n > 0 ? std::max(1, (fav_n * 6 + tot_t - 1) / tot_t) : 0), 6, ONYX_HUE_VERMILION, FILT_FAV },
        { "All Audio Tracks", std::min(5, aud_n > 0 ? std::max(1, (aud_n * 5 + tot_t - 1) / tot_t) : 0), 5, ONYX_HUE_PINK,      FILT_AUDIO }
    };
    const int counts[4] = { vid_n, los_n, fav_n, aud_n };
    for (int i = 0; i < 4; ++i) {
        const Rect trc{ hx, y, col_w - ONYX_MARGIN_TEXT * 2, 42 };
        blit_rgb_round_fit(s, trc.x, trc.y + 3, ONYX_THM_TALLY_W, ONYX_THM_TALLY_H,
                           g.default_posters[items[i].hue].data(), POSTER_W, POSTER_H, ONYX_R_THUMB_XS);
        const int tx = trc.x + ONYX_THM_TALLY_W + 12;
        const int tw = trc.x + trc.w - tx;
        draw_text_max_bold(s, f, ONYX_FS_COMPACT_TITLE, tx, trc.y + 1, pal.ink, items[i].name, tw - 76);
        char cs[32]{};
        snprintf(cs, sizeof(cs), "%d %s", counts[i], counts[i] == 1 ? "item" : "items");
        draw_text_right_bold(s, f, 12.5f, trc.x + trc.w, trc.y + 3,
                             counts[i] > 0 ? pal.ink : pal.ink3, cs);
        onyx_draw_tally_rail(s, tx, trc.y + 27, tw, ONYX_RAIL_H, ONYX_RAIL_GAP,
                             items[i].done, items[i].total, pal.accent, pal.lift);
        if (trc.y + trc.h > list_y0 && trc.y < g.H) reg_hit(trc, HIT_TALLY_FILTER, items[i].filt);
        y += 56;
    }

    g.page_content_h = static_cast<float>(y - start_y + 130);
    canvas_reset_clip(s);
    draw_floating_tab_capsule(mx, my);
}

/* ============================================================================
 * SCREEN 4: STUDIO / ITEM HUE CARD & SETTINGS (Full Hue Card + 3 Setting Tiles + Step Rows)
 * ============================================================================ */
void draw_studio_screen(int mx, int my) {
    Canvas* s = g.screen.get();
    Font* f = g.font.get();
    const OnyxPalette& pal = g.pal;
    canvas_clear(s, pal.page);

    const bool compact = is_compact_ui();
    const int col_w = compact ? g.W : std::min(g.W - 40, 960);
    const int col_x = (g.W - col_w) / 2;

    /* 1. Pinned Now Bar at top */
    const int now_h = draw_now_bar(col_x + ONYX_INSET_SURFACE, 10, col_w - ONYX_INSET_SURFACE * 2, mx, my);

    const int list_y0 = 10 + now_h + 10;
    g.rc_list_area = Rect{ col_x, list_y0, col_w, std::max(120, g.H - list_y0) };
    canvas_set_clip(s, col_x, list_y0, col_x + col_w, g.H);

    const int start_y = list_y0 - static_cast<int>(g.scroll_px);
    int y = start_y;

    /* 2. Full Hue Card (30pt radius, 3-stop vertical hue ramp from active item's hue) */
    const int hcx = col_x + ONYX_INSET_SURFACE;
    const int hcw = col_w - ONYX_INSET_SURFACE * 2;
    const int hch = 326;
    onyx_draw_hue_card(s, hcx, y, hcw, hch, ONYX_R_CARD, g.playing_hue);

    /* Top row: two 38pt black-26% discs */
    const Rect b_back{ hcx + 16, y + 16, ONYX_DISC_SM, ONYX_DISC_SM };
    const Rect b_scan{ hcx + hcw - 16 - ONYX_DISC_SM, y + 16, ONYX_DISC_SM, ONYX_DISC_SM };
    fill_circle_a(s, b_back.x + 19, b_back.y + 19, 19, COL(0, 0, 0, 255), 68);
    onyx_ico_chev_l(s, b_back.x + 19, b_back.y + 19, 14, ONYX_COL_WHITE);
    fill_circle_a(s, b_scan.x + 19, b_scan.y + 19, 19, COL(0, 0, 0, 255), 68);
    onyx_ico_refresh(s, b_scan.x + 19, b_scan.y + 19, 7, ONYX_COL_WHITE);
    if (b_back.y + b_back.h > list_y0) reg_hit(b_back, HIT_TAB_QUEUE);
    if (b_scan.y + b_scan.h > list_y0) reg_hit(b_scan, HIT_STUDIO_RESCAN);

    /* 36pt 800 Item Title */
    const char* card_title = has_active_track() ? g.p_title.c_str() : "Orpheus Studio";
    draw_text_max_bold(s, f, ONYX_FS_ITEM_TITLE, hcx + 16, y + 66, ONYX_COL_WHITE, card_title, hcw - 32);

    /* 46pt round mark + owner + facts line */
    int vid_n = 0;
    for (const auto& t : g.tracks) if (t.is_video) ++vid_n;
    fill_ellipse_aa(s, hcx + 39, y + 140, 23, 23, onyx_poster_theme(g.playing_hue)->m0);
    onyx_ico_video(s, hcx + 39, y + 140, 18, onyx_poster_theme(g.playing_hue)->hc1);
    draw_text_max_bold(s, f, 16.0f, hcx + 74, y + 122, ONYX_COL_WHITE,
                       has_active_track() && !g.p_artist.empty() ? g.p_artist.c_str() : "Orpheus Multi-Format", hcw - 92);
    char facts[96]{};
    snprintf(facts, sizeof(facts), "%d folders · %d videos · %d audio",
             static_cast<int>(g.scan_dirs.size()), vid_n, static_cast<int>(g.tracks.size()) - vid_n);
    draw_text_max(s, f, 12.5f, hcx + 74, y + 144, onyx_with_a(ONYX_COL_WHITE, ONYX_HUE_SUB_A), facts, hcw - 92);

    /* White 46pt Capsule Button (+ 导入视频) + two black-30% Square Keys */
    const Rect cta{ hcx + 16, y + 182, 148, ONYX_CAPSULE_H };
    fill_round_rect_aa(s, cta.x, cta.y, cta.w, cta.h, cta.h / 2, ONYX_COL_WHITE);
    onyx_ico_plus(s, cta.x + 22, cta.y + cta.h / 2, 13, ONYX_COL_ON_WHITE);
    draw_text_bold(s, f, ONYX_FS_BTN, cta.x + 38, cta.y + 13, ONYX_COL_ON_WHITE, "导入视频");
    if (cta.y + cta.h > list_y0) reg_hit(cta, HIT_STUDIO_IMPORT);

    const Rect k_dir{ cta.x + cta.w + 10, y + 182, ONYX_KEY_SZ, ONYX_KEY_SZ };
    const Rect k_thm{ k_dir.x + ONYX_KEY_SZ + 8, y + 182, ONYX_KEY_SZ, ONYX_KEY_SZ };
    fill_round_rect_aa_a(s, k_dir.x, k_dir.y, k_dir.w, k_dir.h, ONYX_R_KEY, COL(0, 0, 0, 255), 78);
    onyx_ico_folder(s, k_dir.x + 23, k_dir.y + 23, 17, ONYX_COL_WHITE);
    fill_round_rect_aa_a(s, k_thm.x, k_thm.y, k_thm.w, k_thm.h, ONYX_R_KEY, COL(0, 0, 0, 255), 78);
    fill_ellipse_aa(s, k_thm.x + 23, k_thm.y + 23, 8, 8, g.is_light ? ONYX_COL_WHITE : ONYX_COL_INK_2);
    if (k_dir.y + k_dir.h > list_y0) reg_hit(k_dir, HIT_STUDIO_ADD_DIR);
    if (k_thm.y + k_thm.h > list_y0) reg_hit(k_thm, HIT_STUDIO_THEME);

    /* Three black-30% Setting Tiles inside Hue Card */
    draw_text_bold(s, f, 11.5f, hcx + 16, y + 242, onyx_with_a(ONYX_COL_WHITE, ONYX_HUE_LABEL_A), "For this player");
    const int st_w = (hcw - 32 - 16) / 3;
    const int st_y = y + 260;
    const char* v_lbl = video_backend_name();
    if (compact && std::strcmp(v_lbl, "Media Foundation") == 0) v_lbl = "Native MF";
    const char* s_lbl[3] = { "Mode", "Theme", "Video" };
    const char* s_val[3] = {
        g.play_mode == MODE_LOOP_ONE ? "Repeat One" : (g.play_mode == MODE_SHUFFLE ? "Shuffle" : "Loop All"),
        g.is_light ? "Onyx Light" : "Onyx Dark",
        v_lbl
    };
    const int s_hit[3] = { HIT_STUDIO_MODE, HIT_STUDIO_THEME, HIT_STUDIO_IMPORT };
    for (int i = 0; i < 3; ++i) {
        const Rect st{ hcx + 16 + i * (st_w + 8), st_y, st_w, 52 };
        fill_round_rect_aa_a(s, st.x, st.y, st.w, st.h, ONYX_R_KEY, COL(0, 0, 0, 255), 78);
        draw_text_bold(s, f, 11.0f, st.x + 11, st.y + 9, onyx_with_a(ONYX_COL_WHITE, ONYX_HUE_LABEL_A), s_lbl[i]);
        draw_text_max_bold(s, f, ONYX_FS_SETTING_VAL, st.x + 11, st.y + 27, ONYX_COL_WHITE, s_val[i], st.w - 18);
        if (st.y + st.h > list_y0) reg_hit(st, s_hit[i]);
    }
    y += hch + 22;

    /* 3. Section Head + Notched Rail + Step Rows for Folders & Diagnostics */
    const int sx = col_x + ONYX_INSET_SURFACE;
    const int sw = col_w - ONYX_INSET_SURFACE * 2;
    draw_text_bold(s, f, ONYX_FS_SECTION, col_x + ONYX_MARGIN_TEXT, y, pal.ink, "Sources & Folders");
    char scnt[32]{}; snprintf(scnt, sizeof(scnt), "%d active", static_cast<int>(g.scan_dirs.size()) + (!g.imported_files.empty() ? 1 : 0));
    draw_text_right_bold(s, f, ONYX_FS_TRAILING, col_x + col_w - ONYX_MARGIN_TEXT, y + 3, pal.ink3, scnt);
    y += 32;
    onyx_draw_tally_rail(s, col_x + ONYX_MARGIN_TEXT, y, col_w - ONYX_MARGIN_TEXT * 2, ONYX_RAIL_H, ONYX_RAIL_GAP,
                         std::min(6, std::max(1, static_cast<int>(g.scan_dirs.size()) + (vid_n > 0 ? 1 : 0))), 6,
                         pal.accent, pal.lift);
    y += 18;

    /* Step Row 0: Imported multi-format videos collection */
    {
        const Rect sr{ sx, y, sw, ONYX_STEP_ROW_H };
        const bool act = (g.fmt_filter == FILT_VIDEO);
        if (act) fill_round_rect_aa(s, sr.x, sr.y, sr.w, sr.h, ONYX_R_STEP_ROW, pal.sheet);
        onyx_draw_status_disc(s, f, sr.x + 24, sr.y + 25, vid_n > 0 ? 2 : 0, 1, &pal);
        draw_text_max_bold(s, f, ONYX_FS_STEP_TITLE, sr.x + 52, sr.y + 7, pal.ink, "多格式视频库", sw - 140);
        draw_text_max_bold(s, f, ONYX_FS_CAPS, sr.x + 52, sr.y + 29, pal.ink3,
                           "MP4 · MKV · MOV · AVI · WEBM · FLV · TS · WMV", sw - 140);
        char vb[24]{}; snprintf(vb, sizeof(vb), "%d video", vid_n);
        draw_text_right_bold(s, f, ONYX_FS_TRAILING, sr.x + sr.w - 14, sr.y + 16,
                             vid_n > 0 ? pal.ink : pal.ink3, vb);
        if (sr.y + sr.h > list_y0 && sr.y < g.H) reg_hit(sr, HIT_TALLY_FILTER, FILT_VIDEO);
        y += ONYX_STEP_ROW_H + 2;
    }

    /* Step Rows for each scanned folder */
    for (int di = 0; di < static_cast<int>(g.scan_dirs.size()); ++di) {
        const Rect sr{ sx, y, sw, ONYX_STEP_ROW_H };
        const bool act = (g.active_dir == di);
        if (act) fill_round_rect_aa(s, sr.x, sr.y, sr.w, sr.h, ONYX_R_STEP_ROW, pal.sheet);
        onyx_draw_status_disc(s, f, sr.x + 24, sr.y + 25, act ? 1 : 2, di + 2, &pal);
        std::string nm = basename_str(g.scan_dirs[di]);
        if (nm.empty()) nm = g.scan_dirs[di];
        draw_text_max_bold(s, f, ONYX_FS_STEP_TITLE, sr.x + 52, sr.y + 7, pal.ink, nm.c_str(), sw - 140);
        draw_text_max(s, f, ONYX_FS_CAPS, sr.x + 52, sr.y + 29, pal.ink3, g.scan_dirs[di].c_str(), sw - 140);
        const Rect rm{ sr.x + sr.w - 64, sr.y + 11, 52, 28 };
        fill_round_rect_aa(s, rm.x, rm.y, rm.w, rm.h, 14, pal.key);
        draw_text_centered_bold(s, f, 11.5f, rm.x, rm.x + rm.w, rm.y + 6, pal.ink2, "移除");
        if (sr.y + sr.h > list_y0 && sr.y < g.H) {
            reg_hit(rm, HIT_DIR_REMOVE, di);
            reg_hit(Rect{ sr.x, sr.y, rm.x - sr.x - 6, sr.h }, HIT_DIR_SELECT, di);
        }
        y += ONYX_STEP_ROW_H + 2;
    }

    /* Diagnostics Step Row */
    y += 14;
    draw_text_bold(s, f, ONYX_FS_SECTION, col_x + ONYX_MARGIN_TEXT, y, pal.ink, "Engine Diagnostics");
    y += 28;
    {
        char adiag[256]{}, vdiag[192]{};
        audio_get_diag(adiag, sizeof(adiag));
        for (int i = 0; adiag[i]; ++i) if (adiag[i] == '\n' || adiag[i] == '\r') adiag[i] = ' ';
        video_get_diag(vdiag, sizeof(vdiag));

        fill_round_rect_aa(s, sx, y, sw, 96, ONYX_R_TILE, pal.sheet);
        draw_text_bold(s, f, 14.5f, sx + 16, y + 12, pal.ink, "Orpheus v2.0 · Onyx Chapters");
        draw_text_max(s, f, 12.0f, sx + 16, y + 36, pal.ink2, vdiag, sw - 32);
        draw_text_max(s, f, 11.5f, sx + 16, y + 56, pal.ink3, adiag, sw - 32);
        draw_text_max(s, f, 11.5f, sx + 16, y + 74, pal.ink3, lyrics_last_diag(), sw - 32);
        y += 110;
    }

    g.page_content_h = static_cast<float>(y - start_y + 130);
    canvas_reset_clip(s);
    draw_floating_tab_capsule(mx, my);
}

/* ============================================================================
 * QR / Cookie Login Modal (Onyx #17171A 30pt Sheet over 50% black scrim)
 * ============================================================================ */
void draw_qr_modal(int mx, int my) {
    PluginQrState qr = plugin_get_qr_state();
    if (!qr.active) return;
    Canvas* s = g.screen.get();
    Font* f = g.font.get();
    const OnyxPalette& pal = g.pal;
    const PluginInfo* qr_plg = nullptr;
    for (const auto& p : g.plg_list) if (p.id == qr.plugin_id) { qr_plg = &p; break; }
    const bool has_cookie = (qr_plg && qr_plg->supports_cookie_login);
    if (!has_cookie && g.qr_tab != 0) g.qr_tab = 0;

    fill_rect_a(s, 0, 0, g.W, g.H, COL(0, 0, 0, 255), 140);
    const int mw = std::min(g.W - 24, 380), mh = 446;
    const int x = (g.W - mw) / 2, y = (g.H - mh) / 2;
    fill_round_rect_aa(s, x, y, mw, mh, ONYX_R_CARD, pal.sheet);
    draw_text_centered_bold(s, f, 17.0f, x + 16, x + mw - 16, y + 18, pal.ink,
                            qr_plg ? qr_plg->name.c_str() : "账号连接");

    int cy = y + 52;
    if (has_cookie) {
        const char* tn[2] = { "扫码登录", "Cookie" };
        for (int i = 0; i < 2; ++i) {
            Rect tr{ x + mw / 2 - 104 + i * 108, cy, 100, 30 };
            g.rc_plg_qr_tab[i] = tr;
            fill_round_rect_aa(s, tr.x, tr.y, tr.w, tr.h, 15, g.qr_tab == i ? pal.accent : pal.key);
            draw_text_centered_bold(s, f, 12.0f, tr.x, tr.x + tr.w, tr.y + 7,
                                    g.qr_tab == i ? pal.on_accent : pal.ink2, tn[i]);
        }
        cy += 42;
    }

    if (g.qr_tab == 1 && has_cookie) {
        g.rc_plg_qr_input = Rect{ x + 22, cy + 16, mw - 44, 88 };
        fill_round_rect_aa(s, g.rc_plg_qr_input.x, g.rc_plg_qr_input.y, g.rc_plg_qr_input.w, g.rc_plg_qr_input.h,
                           ONYX_R_KEY, pal.key);
        draw_text_max(s, f, 12.5f, g.rc_plg_qr_input.x + 12, g.rc_plg_qr_input.y + 18, pal.ink,
                      g.qr_cookie_val.empty() ? "点击粘贴 Cookie (Ctrl+V)" : g.qr_cookie_val.c_str(),
                      g.rc_plg_qr_input.w - 24);
        g.rc_plg_qr_submit = Rect{ x + 24, y + mh - 56, 136, 40 };
        fill_round_rect_aa(s, g.rc_plg_qr_submit.x, g.rc_plg_qr_submit.y, g.rc_plg_qr_submit.w, 40, 20, pal.accent);
        draw_text_centered_bold(s, f, 13.0f, g.rc_plg_qr_submit.x, g.rc_plg_qr_submit.x + 136,
                                g.rc_plg_qr_submit.y + 11, pal.on_accent, "验证连接");
    } else {
        constexpr int bsz = 196;
        const int bx = x + (mw - bsz) / 2, by = cy + 6;
        fill_round_rect_aa(s, bx, by, bsz, bsz, 14, ONYX_COL_WHITE);
        if (qr.qr_size > 0 && static_cast<int>(qr.modules.size()) == qr.qr_size * qr.qr_size) {
            const int cell = std::max(2, (bsz - 20) / qr.qr_size);
            const int tot = cell * qr.qr_size;
            const int qx = bx + (bsz - tot) / 2, qy = by + (bsz - tot) / 2;
            for (int r = 0; r < qr.qr_size; ++r)
                for (int c = 0; c < qr.qr_size; ++c)
                    if (qr.modules[static_cast<size_t>(r) * qr.qr_size + c])
                        fill_rect(s, qx + c * cell, qy + r * cell, cell, cell, ONYX_COL_ON_WHITE);
        }
        draw_text_centered(s, f, 12.5f, x + 20, x + mw - 20, by + bsz + 14, pal.ink2, qr.message.c_str());
        g.rc_plg_qr_refresh = Rect{ x + 24, y + mh - 56, 120, 40 };
        fill_round_rect_aa(s, g.rc_plg_qr_refresh.x, g.rc_plg_qr_refresh.y, 120, 40, 20, pal.key);
        draw_text_centered_bold(s, f, 12.5f, g.rc_plg_qr_refresh.x, g.rc_plg_qr_refresh.x + 120,
                                g.rc_plg_qr_refresh.y + 11, pal.ink, "刷新二维码");
    }

    g.rc_plg_qr_close = Rect{ x + mw - 124, y + mh - 56, 100, 40 };
    fill_round_rect_aa(s, g.rc_plg_qr_close.x, g.rc_plg_qr_close.y, 100, 40, 20, pal.key);
    draw_text_centered_bold(s, f, 13.0f, g.rc_plg_qr_close.x, g.rc_plg_qr_close.x + 100,
                            g.rc_plg_qr_close.y + 11, pal.ink, "关闭");
    (void)mx; (void)my;
}

/* ============================================================================
 * Input Handling & Main Event Loop
 * ============================================================================ */
float max_scroll_px() {
    if (g.page == PAGE_FOCUS) return 0.0f;
    const float vh = static_cast<float>(std::max(120, g.rc_list_area.h));
    return (g.page_content_h > vh) ? (g.page_content_h - vh) : 0.0f;
}

void handle_text_input() {
    char ch[32]{};
    int act = 0;
    bool q_changed = false, plg_go = false;
    while (be_poll_text_char(ch, sizeof(ch), &act)) {
        if (g.qr_cookie_focused) {
            if (act == 1 && !g.qr_cookie_val.empty()) pop_utf8_cp(g.qr_cookie_val);
            else if (act == 2) {
                g.qr_cookie_focused = 0; be_text_input(0);
                PluginQrState qr = plugin_get_qr_state();
                if (qr.active && !g.qr_cookie_val.empty()) plugin_login_with_cookie(qr.plugin_id, g.qr_cookie_val);
            } else if (act == 3) { g.qr_cookie_focused = 0; be_text_input(0); }
            else if (act == 0 && ch[0] && g.qr_cookie_val.size() < 4000) g.qr_cookie_val += ch;
            continue;
        }
        if (g.cfg_editing) {
            if (act == 1 && !g.cfg_edit_val.empty()) pop_utf8_cp(g.cfg_edit_val);
            else if (act == 2) {
                plugin_set_config(g.cfg_edit_pid, g.cfg_edit_key, g.cfg_edit_val);
                g.cfg_editing = 0; g.plg_list = plugin_list(); be_text_input(0);
                show_toast("已保存扩展配置");
            } else if (act == 3) { g.cfg_editing = 0; be_text_input(0); }
            else if (act == 0 && ch[0] && g.cfg_edit_val.size() < 250) g.cfg_edit_val += ch;
            continue;
        }
        if (g.plg_search_focused) {
            if (act == 1 && !g.plg_search_q.empty()) pop_utf8_cp(g.plg_search_q);
            else if (act == 2) { plg_go = true; g.plg_search_focused = 0; be_text_input(0); }
            else if (act == 3) { g.plg_search_focused = 0; be_text_input(0); }
            else if (act == 0 && ch[0] && g.plg_search_q.size() < 150) g.plg_search_q += ch;
            continue;
        }
        if (act == 1 && !g.search_q.empty()) { pop_utf8_cp(g.search_q); q_changed = true; }
        else if (act == 2 || act == 3) { g.search_focused = 0; be_text_input(0); }
        else if (act == 0 && ch[0] && g.search_q.size() < 150) { g.search_q += ch; q_changed = true; }
    }
    if (q_changed) { rebuild_visible(); g.scroll_px = g.scroll_target = 0.0f; }
    if (plg_go && !g.active_plugin_id.empty()) plugin_async_search(g.active_plugin_id, g.plg_search_q, 1);
}

void trigger_hit(const HitBox& h) {
    switch (h.id) {
    case HIT_TAB_FOCUS:  capture_fade(); if (g.cinema_fullscreen) set_cinema_fullscreen(0); g.page = PAGE_FOCUS; break;
    case HIT_TAB_QUEUE:  capture_fade(); if (g.cinema_fullscreen) set_cinema_fullscreen(0); g.page = PAGE_QUEUE;  g.scroll_px = g.scroll_target = 0.0f; break;
    case HIT_TAB_STATS:  capture_fade(); if (g.cinema_fullscreen) set_cinema_fullscreen(0); g.page = PAGE_STATS;  g.scroll_px = g.scroll_target = 0.0f; break;
    case HIT_TAB_STUDIO: capture_fade(); if (g.cinema_fullscreen) set_cinema_fullscreen(0); g.page = PAGE_STUDIO; g.scroll_px = g.scroll_target = 0.0f; break;
    case HIT_NOW_BAR:    capture_fade(); g.page = PAGE_FOCUS;  g.focus_show_lyrics = 0; break;
    case HIT_NOW_PLAY:
    case HIT_PLAY_PAUSE: toggle_play_pause_action(); break;
    case HIT_PREV:
        if (g.playing_online && !g.plg_snap.tracks.empty()) play_online_step(-1, true);
        else if (!g.tracks.empty()) load_track(pick_prev(g.playing_idx), false);
        break;
    case HIT_NEXT:
        if (g.playing_online && !g.plg_snap.tracks.empty()) play_online_step(1, true);
        else if (!g.tracks.empty()) load_track(pick_next(g.playing_idx, 1), false);
        break;
    case HIT_PART_PREV:  if (has_active_track()) seek_active_media(std::max(0.0, active_track_pos() - 10.0)); break;
    case HIT_PART_NEXT:  if (has_active_track()) seek_active_media(active_track_pos() + 10.0); break;
    case HIT_STAGE_EXPAND:
        set_cinema_fullscreen(!g.cinema_fullscreen);
        break;
    case HIT_CINEMA_EXIT:
        set_cinema_fullscreen(0);
        break;
    case HIT_DIAL_MODE:
        g.dial_is_speed = !g.dial_is_speed;
        show_toast(g.dial_is_speed ? "旋钮已切换为播放倍速 (0.5x–2.0x)" : "旋钮已切换为音量控制");
        break;
    case HIT_PLAY_MODE:
    case HIT_STUDIO_MODE:
        g.play_mode = (g.play_mode + 1) % 3;
        save_settings();
        show_toast(g.play_mode == MODE_LOOP_ONE ? "单曲循环" : (g.play_mode == MODE_SHUFFLE ? "随机播放" : "列表循环"));
        break;
    case HIT_FAV_CUR:
        if (g.playing_idx >= 0) toggle_fav(g.playing_idx);
        break;
    case HIT_TOGGLE_LYRICS:
        if (is_compact_ui()) g.focus_show_lyrics = !g.focus_show_lyrics;
        else                 g.focus_right_queue = !g.focus_right_queue;
        break;
    case HIT_SAVE_ONLINE: save_current_online_track(); break;
    case HIT_DRAWER_NEXT: if (h.arg >= 0) load_track(h.arg, false); break;
    case HIT_DRAWER_QUEUE: capture_fade(); g.page = PAGE_QUEUE; g.scroll_px = g.scroll_target = 0.0f; break;
    case HIT_IMPORT_MEDIA:
    case HIT_STUDIO_IMPORT: open_import_media_dialog(); break;
    case HIT_ADD_DIR:
    case HIT_STUDIO_ADD_DIR: open_folder_dialog(); break;
    case HIT_RESCAN:
    case HIT_STUDIO_RESCAN: scan_library(1); break;
    case HIT_SEARCH_BOX: g.search_focused = 1; be_text_input(1); break;
    case HIT_SEARCH_CLR: g.search_q.clear(); rebuild_visible(); g.scroll_px = g.scroll_target = 0.0f; break;
    case HIT_FILTER:
        g.fmt_filter = h.arg; g.active_dir = -1;
        rebuild_visible(); g.scroll_px = g.scroll_target = 0.0f;
        break;
    case HIT_SORT:
        g.sort_mode = (g.sort_mode + 1) % 4;
        rebuild_visible(); save_settings();
        break;
    case HIT_VIEW_TOGGLE:
        capture_fade(); g.view_grid = !g.view_grid; save_settings(); g.scroll_px = g.scroll_target = 0.0f;
        break;
    case HIT_STATS_MODE_SUMMARY: g.stats_cloud_mode = 0; g.scroll_px = g.scroll_target = 0.0f; break;
    case HIT_STATS_MODE_CLOUD:
        g.stats_cloud_mode = 1;
        g.plg_list = plugin_list();
        if (g.active_plugin_id.empty()) g.active_plugin_id = plugin_default_id();
        if (!g.active_plugin_id.empty() && g.plg_snap.playlists.empty()) plugin_async_home(g.active_plugin_id);
        g.scroll_px = g.scroll_target = 0.0f;
        break;
    case HIT_TALLY_FILTER:
        capture_fade(); g.page = PAGE_QUEUE; g.fmt_filter = h.arg; g.active_dir = -1;
        rebuild_visible(); g.scroll_px = g.scroll_target = 0.0f;
        break;
    case HIT_STUDIO_THEME:
        g.is_light = !g.is_light;
        g.pal = onyx_palette(g.is_light);
        be_set_dark_titlebar(!g.is_light);
        save_settings();
        show_toast(g.is_light ? "已切换 · Onyx Light" : "已切换 · Onyx Dark");
        break;
    case HIT_DIR_SELECT:
        capture_fade(); g.page = PAGE_QUEUE; g.active_dir = h.arg; g.fmt_filter = FILT_ALL;
        rebuild_visible(); g.scroll_px = g.scroll_target = 0.0f;
        break;
    case HIT_DIR_REMOVE:
        if (h.arg >= 0 && h.arg < static_cast<int>(g.scan_dirs.size())) {
            g.scan_dirs.erase(g.scan_dirs.begin() + h.arg);
            if (g.active_dir == h.arg) g.active_dir = -1;
            save_dirs_cfg(); scan_library(1);
        }
        break;
    /* Cloud Plugins */
    case PLG_TAB_BROWSE: g.plg_subtab = 0; g.scroll_px = g.scroll_target = 0.0f; break;
    case PLG_TAB_MANAGE: g.plg_list = plugin_list(); g.plg_subtab = 1; g.scroll_px = g.scroll_target = 0.0f; break;
    case PLG_RESCAN: plugin_rescan(); g.plg_list = plugin_list(); show_toast("已重新扫描插件目录"); break;
    case PLG_CLEAR_CACHE: plugin_clear_cache(); show_toast("已清理在线缓存"); break;
    case PLG_SELECT: g.active_plugin_id = h.key; plugin_async_home(h.key); break;
    case PLG_TOGGLE:
        if (h.arg >= 0 && h.arg < static_cast<int>(g.plg_list.size())) {
            plugin_set_enabled(h.key, !g.plg_list[h.arg].enabled);
            g.plg_list = plugin_list();
        }
        break;
    case PLG_REMOVE:
        if (plugin_remove(h.key)) { g.plg_list = plugin_list(); show_toast("已移除扩展"); }
        break;
    case PLG_LOGIN:
        g.qr_tab = 0; g.qr_cookie_val.clear();
        plugin_qr_start(h.key, "");
        g.qr_poll_timer = 1.0f;
        break;
    case PLG_LOGOUT: plugin_logout(h.key); g.plg_list = plugin_list(); show_toast("已退出扩展账号"); break;
    case PLG_QUALITY: g.plg_quality = h.key; show_toast("已切换在线音质"); break;
    case PLG_SEARCH_GO:
        if (!g.plg_search_q.empty()) plugin_async_search(h.key, g.plg_search_q, 1);
        else { g.plg_search_focused = 1; be_text_input(1); }
        break;
    case PLG_PLAYLIST: plugin_async_playlist_tracks(g.active_plugin_id, h.key); break;
    case PLG_TRACK:
        if (h.arg >= 0 && h.arg < static_cast<int>(g.plg_snap.tracks.size())) {
            g.online_play_pos = h.arg;
            plugin_async_play_track(g.plg_snap.tracks[h.arg].plugin_id, g.plg_snap.tracks[h.arg], g.plg_quality);
            show_toast("正在缓冲云端音轨...");
        }
        break;
    case PLG_CFG_EDIT: {
        auto nl = h.key.find('\n');
        if (nl != std::string::npos) {
            g.cfg_edit_pid = h.key.substr(0, nl);
            g.cfg_edit_key = h.key.substr(nl + 1);
            g.cfg_edit_val.clear();
            g.cfg_editing = 1; be_text_input(1);
        }
        break;
    }
    default: break;
    }
}

void handle_input() {
    int mcmd = 0;
    while ((mcmd = be_poll_media_cmd()) != 0) {
        if (mcmd == 1) toggle_play_pause_action();
        else if (mcmd == 2 && !g.tracks.empty()) load_track(pick_prev(g.playing_idx), false);
        else if (mcmd == 3 && !g.tracks.empty()) load_track(pick_next(g.playing_idx, 1), false);
        else if (mcmd == 4 && has_active_track() && !audio_paused()) audio_pause();
    }

    const char* dp = nullptr;
    while ((dp = be_poll_dropped_path()) != nullptr) handle_dropped(dp);
    handle_text_input();

    const int wh = be_wheel_delta();
    if (wh != 0) {
        if (g.page == PAGE_FOCUS && !g.focus_right_queue) {
            g.lyr_cam_y = clampf(g.lyr_cam_y - static_cast<float>(wh) * 56.0f, 0.0f, std::max(0.0f, g.lyr_max_scroll));
            g.lyr_manual_timer = 4.5f;
        } else {
            g.scroll_vel = 0.0f;
            g.scroll_target = clampf(g.scroll_target - static_cast<float>(wh) * 86.0f, 0.0f, max_scroll_px());
        }
    }

    const int hk = be_poll_hotkey();
    if (!(g.search_focused || g.plg_search_focused || g.qr_cookie_focused || g.cfg_editing)) {
        if (hk == 'i') open_import_media_dialog();
        else if (hk == 'f') open_folder_dialog();
        else if (hk == 's') { g.page = PAGE_QUEUE; g.search_focused = 1; be_text_input(1); }
        else if (hk == 'm') { HitBox h{}; h.id = HIT_PLAY_MODE; trigger_hit(h); }
        else if (hk == 'c') { HitBox h{}; h.id = HIT_STUDIO_THEME; trigger_hit(h); }
        else if (hk == 'v') { HitBox h{}; h.id = HIT_VIEW_TOGGLE; trigger_hit(h); }
    }

    TouchInfo ti{};
    be_touch_update(&ti);
    if (ti.down) {
        g.cinema_hud_timer = 3.0f;
        g.scroll_vel = 0.0f; g.lyr_scroll_vel = 0.0f;

        if (plugin_get_qr_state().active) {
            PluginQrState qr = plugin_get_qr_state();
            if (in_rc(ti.x, ti.y, g.rc_plg_qr_close)) { plugin_qr_close(); g.qr_cookie_focused = 0; be_text_input(0); return; }
            if (in_rc(ti.x, ti.y, g.rc_plg_qr_tab[0])) { g.qr_tab = 0; g.qr_cookie_focused = 0; be_text_input(0); return; }
            if (in_rc(ti.x, ti.y, g.rc_plg_qr_tab[1])) { g.qr_tab = 1; g.qr_cookie_focused = 1; be_text_input(1); return; }
            if (g.qr_tab == 1 && in_rc(ti.x, ti.y, g.rc_plg_qr_input)) { g.qr_cookie_focused = 1; be_text_input(1); return; }
            if (g.qr_tab == 1 && in_rc(ti.x, ti.y, g.rc_plg_qr_submit)) {
                g.qr_cookie_focused = 0; be_text_input(0);
                if (!g.qr_cookie_val.empty()) plugin_login_with_cookie(qr.plugin_id, g.qr_cookie_val);
                return;
            }
            if (g.qr_tab == 0 && in_rc(ti.x, ti.y, g.rc_plg_qr_refresh)) { plugin_qr_start(qr.plugin_id, qr.mode); return; }
            return;
        }

        if (g.search_focused) { g.search_focused = 0; be_text_input(0); }
        if (g.plg_search_focused) { g.plg_search_focused = 0; be_text_input(0); }
        if (g.cfg_editing) { plugin_set_config(g.cfg_edit_pid, g.cfg_edit_key, g.cfg_edit_val); g.cfg_editing = 0; be_text_input(0); }

        if (g.page == PAGE_STATS && g.stats_cloud_mode && in_rc(ti.x, ti.y, g.rc_plg_search)) {
            g.plg_search_focused = 1; be_text_input(1); return;
        }

        /* 1. Continuous interactive controls: Notched Rail, Dotted Slider, Compact Tile Slider */
        if (in_rc(ti.x, ti.y, g.rc_rail) && has_active_track() && g.ui_rail_x1 > g.ui_rail_x0) {
            const double dur = active_track_dur();
            if (dur > 0.1) {
                g.scrub_drag = 1; g.drag_mode = DRAG_RAIL;
                const float f = clampf(static_cast<float>(ti.x - g.ui_rail_x0) / static_cast<float>(g.ui_rail_x1 - g.ui_rail_x0), 0.0f, 1.0f);
                g.scrub_sec = static_cast<double>(f) * dur;
                return;
            }
        }
        if (in_rc(ti.x, ti.y, g.rc_slider) && g.ui_sld_x1 > g.ui_sld_x0) {
            g.drag_mode = DRAG_SLIDER;
            const float f = clampf(static_cast<float>(ti.x - g.ui_sld_x0) / static_cast<float>(g.ui_sld_x1 - g.ui_sld_x0), 0.0f, 1.0f);
            if (g.dial_is_speed) set_playback_speed(0.5f + f * 1.5f);
            else { audio_set_volume(f); if (f > 0.02f) g.saved_vol = f; }
            return;
        }
        if (in_rc(ti.x, ti.y, g.rc_tile_slider) && g.ui_tsld_x1 > g.ui_tsld_x0) {
            g.drag_mode = DRAG_TILE_SLIDER;
            const float f = clampf(static_cast<float>(ti.x - g.ui_tsld_x0) / static_cast<float>(g.ui_tsld_x1 - g.ui_tsld_x0), 0.0f, 1.0f);
            set_playback_speed(0.5f + f * 1.5f);
            return;
        }

        /* 2. Check top-priority hitboxes (reverse order so floating Tab Capsule wins over scrolled items) */
        for (int i = static_cast<int>(g.hits.size()) - 1; i >= 0; --i) {
            if (in_rc(ti.x, ti.y, g.hits[i].rc)) {
                trigger_hit(g.hits[i]);
                return;
            }
        }

        /* 2b. Double-click video/stage to toggle true monitor fullscreen; single-click in cinema toggles play/pause */
        if (g.page == PAGE_FOCUS && in_rc(ti.x, ti.y, g.rc_stage)) {
            const uint64_t now_ns = plat_ticks_ns();
            const bool is_dbl = (g.last_stage_click_ns > 0 && (now_ns - g.last_stage_click_ns) < 380000000ULL);
            g.last_stage_click_ns = is_dbl ? 0 : now_ns;
            if (is_dbl) {
                set_cinema_fullscreen(!g.cinema_fullscreen);
                return;
            }
            if (g.cinema_fullscreen) {
                toggle_play_pause_action();
                return;
            }
        }

        /* 3. Lyrics drag / click-to-seek */
        if (in_rc(ti.x, ti.y, g.rc_lyr_area)) {
            g.drag_mode = DRAG_LYRICS; g.drag_start_x = ti.x; g.drag_start_y = ti.y; g.drag_moved = 0;
            g.drag_cand_lyr_t = -1.0;
            for (const auto& lh : g.lyr_hits) {
                if (in_rc(ti.x, ti.y, lh.rc)) { g.drag_cand_lyr_t = lh.t; break; }
            }
            return;
        }

        /* 4. Scrollable media list drag / row tap */
        if (in_rc(ti.x, ti.y, g.rc_list_area) || !g.media_hits.empty()) {
            g.drag_mode = DRAG_LIST; g.drag_start_x = ti.x; g.drag_start_y = ti.y; g.drag_moved = 0;
            g.drag_cand_track = -1; g.drag_cand_fav = 0;
            g.scroll_target = g.scroll_px;
            for (const auto& mh : g.media_hits) {
                if (in_rc(ti.x, ti.y, mh.fav)) { g.drag_cand_track = mh.track_idx; g.drag_cand_fav = 1; break; }
                if (in_rc(ti.x, ti.y, mh.row)) { g.drag_cand_track = mh.track_idx; g.drag_cand_fav = 0; break; }
            }
        }
    }

    if (ti.held) {
        if (g.drag_mode == DRAG_RAIL && g.ui_rail_x1 > g.ui_rail_x0) {
            const float f = clampf(static_cast<float>(ti.x - g.ui_rail_x0) / static_cast<float>(g.ui_rail_x1 - g.ui_rail_x0), 0.0f, 1.0f);
            g.scrub_sec = static_cast<double>(f) * active_track_dur();
        } else if (g.drag_mode == DRAG_SLIDER && g.ui_sld_x1 > g.ui_sld_x0) {
            const float f = clampf(static_cast<float>(ti.x - g.ui_sld_x0) / static_cast<float>(g.ui_sld_x1 - g.ui_sld_x0), 0.0f, 1.0f);
            if (g.dial_is_speed) set_playback_speed(0.5f + f * 1.5f);
            else { audio_set_volume(f); if (f > 0.02f) g.saved_vol = f; }
        } else if (g.drag_mode == DRAG_TILE_SLIDER && g.ui_tsld_x1 > g.ui_tsld_x0) {
            const float f = clampf(static_cast<float>(ti.x - g.ui_tsld_x0) / static_cast<float>(g.ui_tsld_x1 - g.ui_tsld_x0), 0.0f, 1.0f);
            set_playback_speed(0.5f + f * 1.5f);
        } else if (g.drag_mode == DRAG_LIST) {
            if (!g.drag_moved && std::abs(ti.y - g.drag_start_y) > 9) g.drag_moved = 1;
            if (g.drag_moved && max_scroll_px() > 0.0f) {
                g.scroll_rest_timer = 0.0f;
                g.scroll_px = clampf(g.scroll_px - static_cast<float>(ti.dy), 0.0f, max_scroll_px());
                g.scroll_target = g.scroll_px;
                const float dt_s = clampf(static_cast<float>(g.dt), 0.004f, 0.05f);
                if (ti.dy != 0) g.scroll_vel = clampf(-static_cast<float>(ti.dy) / dt_s, -3000.0f, 3000.0f);
            }
        } else if (g.drag_mode == DRAG_LYRICS) {
            if (!g.drag_moved && std::abs(ti.y - g.drag_start_y) > 9) g.drag_moved = 1;
            if (g.drag_moved) {
                g.lyr_cam_y = clampf(g.lyr_cam_y - static_cast<float>(ti.dy), 0.0f, std::max(0.0f, g.lyr_max_scroll));
                g.lyr_manual_timer = 4.5f;
            }
        }
    }

    if (ti.up) {
        if (g.drag_mode == DRAG_RAIL) { seek_active_media(g.scrub_sec); g.scrub_drag = 0; }
        else if (g.drag_mode == DRAG_SLIDER || g.drag_mode == DRAG_TILE_SLIDER) { save_settings(); }
        else if (g.drag_mode == DRAG_LIST && !g.drag_moved && g.drag_cand_track >= 0) {
            if (g.drag_cand_fav) toggle_fav(g.drag_cand_track);
            else if (g.drag_cand_track == g.playing_idx) { capture_fade(); g.page = PAGE_FOCUS; }
            else load_track(g.drag_cand_track, true);
        } else if (g.drag_mode == DRAG_LYRICS && !g.drag_moved && g.drag_cand_lyr_t >= 0.0) {
            seek_active_media(g.drag_cand_lyr_t);
            if (audio_paused()) audio_resume();
            g.lyr_manual_timer = 0.0f;
        }
        g.drag_mode = DRAG_NONE; g.drag_moved = 0;
        g.drag_cand_track = -1; g.drag_cand_fav = 0; g.drag_cand_lyr_t = -1.0;
    }

    const uint64_t kd = be_btn_down();
    if (!(g.search_focused || g.plg_search_focused || g.qr_cookie_focused || g.cfg_editing) && kd) {
        if (kd & BTN_B) {
            if (g.cinema_fullscreen) set_cinema_fullscreen(0);
            else if (g.page != PAGE_QUEUE) { capture_fade(); g.page = PAGE_QUEUE; g.scroll_px = g.scroll_target = 0.0f; }
        }
        if (kd & BTN_A) toggle_play_pause_action();
        if (kd & BTN_X) {
            if (g.cinema_fullscreen || (g.playing_is_video && has_active_track())) set_cinema_fullscreen(!g.cinema_fullscreen);
            else if (g.playing_idx >= 0) toggle_fav(g.playing_idx);
        }
        if (kd & BTN_Y) { capture_fade(); g.page = (g.page == PAGE_FOCUS) ? PAGE_QUEUE : PAGE_FOCUS; }
        if (kd & BTN_LEFT)  { if (has_active_track()) seek_active_media(std::max(0.0, active_track_pos() - 5.0)); }
        if (kd & BTN_RIGHT) { if (has_active_track()) seek_active_media(active_track_pos() + 5.0); }
        if (kd & BTN_STICK_R_UP)   { audio_set_volume(clampf(audio_volume() + 0.05f, 0.0f, 1.0f)); save_settings(); }
        if (kd & BTN_STICK_R_DOWN) { audio_set_volume(clampf(audio_volume() - 0.05f, 0.0f, 1.0f)); save_settings(); }
        if (kd & BTN_UP)   g.scroll_target = clampf(g.scroll_target - 140.0f, 0.0f, max_scroll_px());
        if (kd & BTN_DOWN) g.scroll_target = clampf(g.scroll_target + 140.0f, 0.0f, max_scroll_px());
    }
}

void sync_canvas_to_window() {
    int pw = 1280, ph = 800;
    float sc = 1.0f;
    be_screen_metrics(&pw, &ph, &sc);
    pw = std::max(320, pw); ph = std::max(240, ph); sc = std::max(1.0f, sc);
    const int lw = std::max(320, static_cast<int>(static_cast<float>(pw) / sc + 0.5f));
    const int lh = std::max(400, static_cast<int>(static_cast<float>(ph) / sc + 0.5f));
    g.W = lw; g.H = lh; g.ui_scale = sc;
    if (!g.screen || g.screen->w != pw || g.screen->h != ph || g.screen->lw != lw || g.screen->lh != lh) {
        g.screen.reset(canvas_new(pw, ph));
        if (g.screen) { g.screen->lw = lw; g.screen->lh = lh; g.screen->s = sc; }
        g.trans_shot.reset(); g.fade_armed = 0;
    }
}

void update_cursor(int mx, int my) {
    bool hand = in_rc(mx, my, g.rc_rail) || in_rc(mx, my, g.rc_slider) || in_rc(mx, my, g.rc_tile_slider);
    if (!hand) for (const auto& h : g.hits) if (in_rc(mx, my, h.rc)) { hand = true; break; }
    if (!hand) for (const auto& m : g.media_hits) if (in_rc(mx, my, m.row)) { hand = true; break; }
    const int ih = hand ? 1 : 0;
    if (ih != g.ui_cursor_hand) { g.ui_cursor_hand = ih; be_set_cursor(ih); }
}

void render_frame(int mx, int my) {
    if (!g.screen) return;
    g.hits.clear();
    g.media_hits.clear();
    g.lyr_hits.clear();
    g.rc_rail = g.rc_slider = g.rc_tile_slider = g.rc_list_area = g.rc_lyr_area = g.rc_stage = {};

    if (g.page == PAGE_FOCUS)       draw_focus_deck(mx, my);
    else if (g.page == PAGE_QUEUE)  draw_queue_screen(mx, my);
    else if (g.page == PAGE_STATS)  draw_stats_screen(mx, my);
    else                            draw_studio_screen(mx, my);

    draw_qr_modal(mx, my);

    if (g.toast_timer > 0 && !g.toast_text.empty()) {
        Canvas* s = g.screen.get();
        const int tw = text_width_bold(g.font.get(), 13.0f, g.toast_text.c_str()) + 30;
        const int tx = (g.W - tw) / 2, ty = 18;
        fill_round_rect_aa(s, tx, ty, tw, 34, 17, g.pal.accent);
        draw_text_centered_bold(s, g.font.get(), 13.0f, tx, tx + tw, ty + 8, g.pal.on_accent, g.toast_text.c_str());
        --g.toast_timer;
    }

    if (g.fade_armed && g.trans_shot && g.fade_time > 0.0f &&
        g.trans_shot->w == g.screen->w && g.trans_shot->h == g.screen->h) {
        const float u = clampf(g.fade_time / FADE_DUR, 0.0f, 1.0f);
        blend_over_opaque(g.screen->px, g.trans_shot->px,
                          static_cast<size_t>(g.screen->w) * g.screen->h, static_cast<uint8_t>(u * 255.0f));
        g.fade_time -= static_cast<float>(g.dt);
        if (g.fade_time <= 0.0f) g.fade_armed = 0;
    }
}

void pump_background_meta() {
    const int nvis = static_cast<int>(g.vis_idx.size());
    if (nvis <= 0) return;
    int loaded = 0;
    const int first = std::max(0, static_cast<int>(g.scroll_px / 92.0f));
    for (int p = first; p < nvis && p < first + 12 && loaded < 1; ++p) {
        const int idx = g.vis_idx[p];
        if (g.tracks[idx].meta_state == 0) { ensure_track_meta(idx, 1); ++loaded; }
    }
    if (loaded == 0 && g.probe_cursor < nvis) {
        const int idx = g.vis_idx[g.probe_cursor++];
        if (g.tracks[idx].meta_state < 2) ensure_track_meta(idx, 1);
    }
    trim_thumbs(first);
}

void dump_rgba_shot(const char* dir, const char* name) {
    if (!dir || !*dir || !g.screen) return;
    ensure_dir_recursive(dir);
    char path[640]{};
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    if (FILE* f = plat_fopen(path, "wb")) {
        const uint32_t hdr[2] = { static_cast<uint32_t>(g.screen->w), static_cast<uint32_t>(g.screen->h) };
        fwrite(hdr, sizeof(uint32_t), 2, f);
        fwrite(g.screen->px, 4, static_cast<size_t>(g.screen->w) * g.screen->h, f);
        fclose(f);
    }
}

} // namespace sirene

int main(int argc, char** argv) {
    using namespace sirene;

    if (argc > 1) be_set_cli_path(argv[1]);
    if (be_init() != 0) return 1;
    audio_init();
    video_init();

    g.tracks.reserve(1024);
    g.font.reset(font_load(font_ttf_start, static_cast<size_t>(font_ttf_end - font_ttf_start)));
    build_default_posters();

    ensure_dir_recursive(be_config_dir());
    char lrc_cache[600]{};
    snprintf(lrc_cache, sizeof(lrc_cache), "%s/lyrics_cache", be_config_dir());
    ensure_dir_recursive(lrc_cache);
    lyrics_set_cache_dir(lrc_cache);

    load_settings();
    load_stats();
    load_dirs_cfg();
    load_imported_cfg();
    g.pal = onyx_palette(g.is_light);
    be_set_dark_titlebar(!g.is_light);

    plugin_init(be_config_dir());
    g.plg_list = plugin_list();
    g.active_plugin_id = plugin_default_id();

    scan_library(0);
    for (int i = 0; i < 8 && i < static_cast<int>(g.vis_idx.size()); ++i) {
        ensure_track_meta(g.vis_idx[i], 1);
    }

    const char* dump_dir = std::getenv("SIRENE_DUMP_DIR");
    const bool dump_mode = (dump_dir && *dump_dir && dump_dir[0] != '0');
    int dump_frame = 0;

    if (!dump_mode) {
        const int created = be_ensure_desktop_shortcut(g.shortcut_done);
        if (!g.shortcut_done) { g.shortcut_done = 1; save_settings(); }
        if (created) show_toast("已自动创建桌面快捷方式");
    }

    g.last_ns = plat_ticks_ns();
    while (be_should_run()) {
        const uint64_t now = plat_ticks_ns();
        double dt = static_cast<double>(now - g.last_ns) / 1e9;
        g.last_ns = now;
        g.dt = std::clamp(dt, 0.002, 0.08);

        be_input_update();
        sync_canvas_to_window();
        audio_pump();

        /* Synchronize video decode clock to audio clock (or internal monotonic clock for silent videos) */
        if (g.playing_is_video && video_is_active()) {
            const int aready = (audio_status() == 2) ? 1 : 0;
            video_sync(aready ? audio_position() : 0.0, aready, audio_paused(), g.play_speed);
        }

        if (audio_finished() || video_finished()) {
            if (g.playing_online && !g.plg_snap.tracks.empty()) play_online_step(1, false);
            else if (!g.tracks.empty()) load_track(pick_next(g.playing_idx, 0), false);
        }

        /* Accumulate real playback minutes into today's bar */
        if (has_active_track() && !is_media_paused()) {
            g.session_accum_sec += g.dt;
            if (g.session_accum_sec >= 60.0) {
                g.session_accum_sec -= 60.0;
                std::time_t nt = std::time(nullptr);
                std::tm tmn{};
#ifdef _WIN32
                localtime_s(&tmn, &nt);
#else
                localtime_r(&nt, &tmn);
#endif
                const int wd = (tmn.tm_wday >= 0 && tmn.tm_wday < 7) ? tmn.tm_wday : 6;
                g.week_mins[wd]++;
                save_stats();
            }
        }

        /* Poll Cloud Lua Plugins */
        {
            bool gp = false, gt = false, go = false;
            plugin_poll_updates(g.plg_snap, gp, gt, go);
            (void)gp; (void)gt;
            if (g.plg_snap.plugins_updated) {
                g.plg_list = plugin_list();
                if (g.active_plugin_id.empty()) g.active_plugin_id = plugin_default_id();
            }
            if (!g.plg_snap.status_toast.empty()) {
                show_toast(g.plg_snap.status_toast.c_str());
                g.plg_snap.status_toast.clear();
            }
            if (go) play_online_ready(g.plg_snap.ready_play);
            PluginQrState qrs = plugin_get_qr_state();
            if (qrs.active && qrs.status == "ok") {
                std::string pid = qrs.plugin_id;
                plugin_qr_close(); g.qr_cookie_focused = 0; be_text_input(0);
                g.plg_list = plugin_list();
                if (!pid.empty() && pid == g.active_plugin_id) plugin_async_home(pid);
            } else if (qrs.active && (qrs.status == "waiting" || qrs.status == "scanned")) {
                g.qr_poll_timer -= static_cast<float>(g.dt);
                if (g.qr_poll_timer <= 0.0f) { g.qr_poll_timer = 1.5f; plugin_qr_poll(); }
            }
        }

        if (g.lyr_req_id > 0) {
            Lyrics* ol = nullptr;
            if (lyrics_poll_online(g.lyr_req_id, &ol) != 0) {
                g.lyr_req_id = 0;
                if (ol) { g.lyr.reset(ol); g.lyr_cam_valid = 0; g.lyr_wrap_ptr = nullptr; g.lyr_wrapped.clear(); }
            }
        }

        if (g.cinema_fullscreen && g.cinema_hud_timer > 0.0f) g.cinema_hud_timer -= static_cast<float>(g.dt);

        /* Inertial scrolling */
        const float mscr = max_scroll_px();
        if (g.drag_mode != DRAG_LIST && std::fabs(g.scroll_vel) > 4.0f) {
            g.scroll_px = clampf(g.scroll_px + g.scroll_vel * static_cast<float>(g.dt), 0.0f, mscr);
            if (g.scroll_px <= 0.0f || g.scroll_px >= mscr) g.scroll_vel = 0.0f;
            g.scroll_vel *= std::exp(-5.5f * static_cast<float>(g.dt));
            g.scroll_target = g.scroll_px;
        } else if (g.drag_mode != DRAG_LIST) {
            g.scroll_target = clampf(g.scroll_target, 0.0f, mscr);
            g.scroll_px += (g.scroll_target - g.scroll_px) * (1.0f - std::exp(-16.0f * static_cast<float>(g.dt)));
        }

        const bool moving = (g.drag_mode != DRAG_NONE) || (std::fabs(g.scroll_vel) > 3.0f) ||
                            (std::fabs(g.scroll_target - g.scroll_px) > 1.0f);
        if (moving) g.scroll_rest_timer = 0.0f;
        else g.scroll_rest_timer += static_cast<float>(g.dt);
        if (!moving && !g.fade_armed && g.scroll_rest_timer >= 0.25f) pump_background_meta();

        const bool active_vid = (g.playing_is_video && video_is_active() && !is_media_paused());
        be_set_idle_mode((!dump_mode && !active_vid && !moving && !g.fade_armed &&
                          !g.lyr_springs_busy && g.toast_timer <= 0 && !g.plg_snap.is_busy) ? 1 : 0);

        /* Automated multi-screen verification harness */
        if (dump_mode) {
            if (dump_frame == 2) {
                g.is_light = 0; g.pal = onyx_palette(0);
                if (const char* tv = std::getenv("ORPHEUS_TEST_VIDEO")) {
                    if (*tv) {
                        int idx = add_track_path(tv, -1, false);
                        if (idx >= 0) {
                            ensure_track_meta(idx, 1);
                            rebuild_visible();
                            load_track(idx, false);
                        }
                    }
                } else if (g.playing_idx < 0 && !g.vis_idx.empty()) {
                    load_track(g.vis_idx[0], false);
                }
                audio_set_volume(0.0f);
                g.page = PAGE_FOCUS;
            }
            if (dump_frame == 24) {
                render_frame(-1, -1); dump_rgba_shot(dump_dir, "shot_focus.rgba");
                g.page = PAGE_QUEUE; g.scroll_px = g.scroll_target = 0.0f; g.fade_armed = 0;
            }
            if (dump_frame == 36) {
                render_frame(-1, -1); dump_rgba_shot(dump_dir, "shot_queue.rgba");
                g.page = PAGE_STATS; g.stats_cloud_mode = 0; g.scroll_px = g.scroll_target = 0.0f; g.fade_armed = 0;
            }
            if (dump_frame == 48) {
                render_frame(-1, -1); dump_rgba_shot(dump_dir, "shot_stats.rgba");
                g.page = PAGE_STUDIO; g.scroll_px = g.scroll_target = 0.0f; g.fade_armed = 0;
            }
            if (dump_frame == 60) {
                render_frame(-1, -1); dump_rgba_shot(dump_dir, "shot_studio.rgba");
                break;
            }
            ++dump_frame;
        }

        handle_input();
        sync_canvas_to_window();

        const double cur_dur = active_track_dur();
        const double cur_pos = active_track_pos();
        const float cur_frac = (cur_dur > 0.1) ? clampf(static_cast<float>(cur_pos / cur_dur), 0.0f, 1.0f) : 0.0f;
        be_set_media_state(has_active_track(), has_active_track() && !is_media_paused(), cur_frac,
                           g.p_title.c_str(), g.p_artist.c_str());

        if (!be_is_minimized()) {
            int mx = -1, my = -1;
            be_mouse_pos(&mx, &my);
            const int emx = (g.drag_mode != DRAG_NONE || be_input_is_touch()) ? -1 : mx;
            const int emy = (g.drag_mode != DRAG_NONE || be_input_is_touch()) ? -1 : my;
            update_cursor(emx, emy);
            render_frame(emx, emy);

            int stride = 0;
            uint32_t* fb = be_begin(&stride);
            int bw = 0, bh = 0;
            be_buffer_size(&bw, &bh);
            if (fb && g.screen && g.screen->px && stride > 0 && bw > 0 && bh > 0) {
                const int cw = std::min({ g.screen->w, stride, bw });
                const int ch = std::min(g.screen->h, bh);
                for (int y = 0; y < ch; ++y) {
                    std::memcpy(fb + static_cast<size_t>(y) * stride,
                                g.screen->px + static_cast<size_t>(y) * g.screen->w,
                                static_cast<size_t>(cw) * 4);
                }
            }
            be_end();
        } else {
            be_sleep_ms(30);
        }
    }

    save_settings();
    save_stats();
    video_exit();
    plugin_shutdown();
    lyrics_shutdown_online();
    audio_exit();
    be_exit();
    return 0;
}
