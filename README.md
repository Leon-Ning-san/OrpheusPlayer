<div align="center">
  <img src="icon.jpg" width="120" alt="Orpheus Icon" />

  <h1>Orpheus</h1>

  <p>
    <strong><a href="README.md">English</a> | <a href="README.zh-CN.md">简体中文</a></strong>
  </p>

  <p>
    <strong>Clean-Room Open-Source Multi-Format Media &amp; Lossless Audio Player · Onyx Chapters UI (<code>v1.3.0</code>)</strong>
  </p>

  <p>
    <em>Onyx Chapters Design System × Multi-Format Video Playback &amp; Subtitles × Lossless Audio × Desktop &amp; Nintendo Switch (<code>1280×720</code> Landscape + <code>720×1280</code> Portrait) × Fixed TriPlayer Background Audio</em>
  </p>

  <p>
    <a href="https://github.com/Leon-Ning-san/OrpheusPlayer/releases/latest">
      <img src="https://img.shields.io/github/v/release/Leon-Ning-san/OrpheusPlayer?style=flat-square&color=17171A&label=Release" alt="Latest Release" />
    </a>
    <img src="https://img.shields.io/badge/Targets-Windows_x64_%7C_macOS_%7C_Linux_%7C_Switch_.nro-2E2E31?style=flat-square" alt="Targets" />
    <img src="https://img.shields.io/badge/Design-Onyx_Chapters_(DESIGN.md)-000000?style=flat-square" alt="Onyx Chapters" />
    <img src="https://img.shields.io/badge/SDK-100%25_Clean--Room_Open--Source-3D3C41?style=flat-square" alt="Clean Room" />
    <a href="LICENSE">
      <img src="https://img.shields.io/github/license/Leon-Ning-san/OrpheusPlayer?style=flat-square&color=17171A" alt="MIT License" />
    </a>
  </p>

  <p>
    <a href="#previews">Previews</a> ·
    <a href="#whats-new-onyx-chapters--multi-format-video">What's New</a> ·
    <a href="#key-features">Key Features</a> ·
    <a href="#triplayer-bug-fixes-included">TriPlayer Fixes</a> ·
    <a href="#installation">Installation</a> ·
    <a href="#controls">Controls</a> ·
    <a href="#building-from-source">Build</a> ·
    <a href="DESIGN.md">DESIGN.md</a>
  </p>
</div>

---

> [!NOTE]
> **Independent Clean-Room Notice** ([DISCLAIMER.md](DISCLAIMER.md) · [triplayer/LICENSE](triplayer/LICENSE))
> - **Orpheus** is an independent open-source project built with `MinGW / Clang / SDL2 / devkitA64 / libnx`, `dr_libs`, `stb`, `Lua 5.4`, `SQLite`, and `libtesla`, integrating a bugfixed fork of MIT-licensed **TriPlayer** (`sys-triplayer` + `ovl-TriPlayer.ovl`) for Nintendo Switch background playback.
> - Contains **no proprietary vendor SDKs, firmware modifications, keys, or copyrighted media files**.

---

## Previews

### Desktop &amp; Mobile Onyx Chapters UI (Live Multi-Format Video · Bilingual Subtitles · 4-Screen Architecture)

| Widescreen Focus Stage (`1280×800` · Live 16:9 Video + `.srt` Subtitles) |
| :---: |
| ![Desktop Focus Stage](previews/desktop_onyx_focus.png) |

| Focus Deck (`402×874`) | Queue &amp; 16:9 Posters | Library &amp; Stats / Cloud Hub | Studio Hue Card |
| :---: | :---: | :---: | :---: |
| <img src="previews/mobile_onyx_focus.png" width="210" alt="Onyx Focus Deck" /> | <img src="previews/mobile_onyx_queue.png" width="210" alt="Onyx Queue" /> | <img src="previews/mobile_onyx_stats.png" width="210" alt="Onyx Stats" /> | <img src="previews/mobile_onyx_studio.png" width="210" alt="Onyx Studio" /> |

### Nintendo Switch Handheld Mode (`1280×720` Cinema Fullscreen + Landscape &amp; `720×1280` Portrait · Onyx Chapters)

| Switch `1280×720` Cinema Fullscreen (`switch-ffmpeg` Multi-Format Video + `.srt`/`.vtt` Subtitles + Auto-Hide Onyx HUD) |
| :---: |
| ![Switch Cinema Fullscreen](previews/switch_cinema.png) |

| Switch Landscape Library (`1280×720` · 16:9 Rows + Video Filter + Short Hue Card) | Switch Landscape Player (`1280×720` · 16:9 Stage + Dotted Slider + Up Next Peek) |
| :---: | :---: |
| ![Switch Landscape Library](previews/list_land.png) | ![Switch Landscape Player](previews/player_land.png) |

| Switch Portrait Library (`720×1280` · Auto Six-Axis / `Y` Toggle) | Switch Portrait Player (`720×1280` · 16:9 Stage + Notched Rail) |
| :---: | :---: |
| <img src="previews/list_port.png" width="320" alt="Switch Portrait Library" /> | <img src="previews/player_port.png" width="320" alt="Switch Portrait Player" /> |

---

## What's New: Onyx Chapters &amp; Multi-Format Video

### 1. Onyx Chapters Design System ([DESIGN.md](DESIGN.md) · [`src/onyx_tokens.h`](src/onyx_tokens.h) · [`src/onyx_ui.c`](src/onyx_ui.c))
- **Unified Design Tokens First**: Every screen across Desktop and Switch reads from a single shared token table (`src/onyx_tokens.h`) — true-black `#000000` canvas, four-step charcoal elevation (`#000000` / `#17171A` / `#2E2E31` / `#3D3C41`), pure white `#FFFFFF` as the **sole chrome accent**, and zero drop shadows, glass blurs, or borders (except the 1pt white-8% edge on the floating Tab Capsule).
- **Color Only from Content**: Every media item carries either its real 16:9 cover/video frame or one of 7 procedural flat-saturated 16:9 geometric posters, paired with a vertical 3-stop **Hue Card** for the active item.
- **Signature Instrument Controls**: Segmented **Notched Rail** progress &amp; tally tracks, tactile **Dotted Slider** (`0.5×–2.0×` speed &amp; `0–100` volume), 88pt white **Primary Disc** flanked by 58pt charcoal discs, 46pt rounded-square keys, 7-bar monochrome chart, and a floating **Tab Capsule** over a 144pt bottom fade.
- **Purpose-Built Switch `1280×720` Landscape Layout**: Non-overlapping two-row header, full-height 16:9 poster queue on the left paired with an **Onyx Short Hue Card** on the top-right; in fullscreen Player mode, the top-right switches to an **`UP NEXT · QUEUE`** peek card while the left shows a 16:9 Stage Poster, interactive Dotted Volume Slider, full-height lyrics/spectrum, and 6-segment Notched Rail.

### 2. Multi-Format Video Import &amp; Fullscreen Playback (Desktop &amp; Switch · [`src/video.c`](src/video.c))
- **19 Video Formats Supported**: `.mp4`, `.mkv`, `.mov`, `.avi`, `.webm`, `.flv`, `.m4v`, `.wmv`, `.ts`, `.m2ts`, `.mts`, `.mpg`, `.mpeg`, `.ogv`, `.3gp`, `.asf`, `.f4v`, `.vob`, `.rmvb`.
- **Cross-Platform Decoding Engines**:
  - **Windows Hardware Path**: Native Windows **Media Foundation** (`IMFSourceReader` with `MF_MT_MINIMUM_DISPLAY_APERTURE` macroblock-clean cropping) for instant, low-CPU hardware playback.
  - **macOS / Linux / Windows Fallback**: Universal FFmpeg pipe backend with auto-detection of both full `rawvideo` builds and minimal `image2pipe` builds, plus `-f wav` audio pipe fallback.
  - **Nintendo Switch (`switch-ffmpeg`)**: Statically linked `libavformat` / `libavcodec` (3-core Tegra X1 frame+slice threading) / `libswscale` / `libswresample` decoding video directly from `sdmc:/video/` or `sdmc:/music/`, with a dedicated `视频` filter tab and real video frame thumbnails.
- **True Fullscreen Cinema Experience**:
  - **Desktop**: True OS borderless monitor fullscreen via **double-click on video**, **`F`**, or Stage **`⤢`** button (`Esc` restores window), with auto-hiding HUD (wakes on mouse move), `0.5×–2.0×` playback speed, live seek frame preview while paused, and multi-file/folder import (`I` / `+` / drag &amp; drop, persisted in `imported_media.cfg`).
  - **Nintendo Switch**: Selecting any video automatically enters **`1280×720` edge-to-edge horizontal Cinema Fullscreen** (auto-rotating out of portrait mode and restoring orientation on exit) with **`.srt` / `.vtt` subtitle rendering**, auto-hiding Onyx HUD (3.5s timer, wakes on touch or Joy-Con input), and full Joy-Con / touch seeking &amp; volume controls.

---

## Key Features

- **Lossless Audio &amp; Multi-Format Video**:
  - **Desktop**: FLAC (up to 24-bit), WAV, AIFF, MP3, OGG, M4A/ALAC, AAC, OPUS, WMA, APE, WV + 19 video formats.
  - **Switch (`Orpheus.nro` + `switch-ffmpeg`)**: FLAC (up to 24-bit), WAV, AIFF / AIFC, MP3, OGG, M4A/ALAC, AAC, OPUS, WMA, APE, WV + **19 video formats** (`1280×720` Cinema Fullscreen); background `sys-triplayer` supports FLAC, WAV, AIFF, MP3, and OGG.
- **Bilingual Synced Lyrics &amp; Video Subtitles**:
  - Local `.lrc` / `.txt` / `.srt` / `.vtt`, embedded tags (`ID3v2`, FLAC/OGG, WAV, M4A, APEv2), offline cache, and native background HTTPS matching via `lrclib.net` with smooth spring scrolling.
- **Desktop Cloud Hub (Lua 5.4 Plugins)**:
  - Extensible Lua plugin sources accessible from the Library tab's Cloud toggle — supports browsing playlists, online search, QR/Cookie sign-in, quality tiers, and saving tracks locally.
- **Direct `libnx` `audout` + Fixed `sys-triplayer` Background Audio (Switch)**:
  - High-priority (`0x2B`) `libnx` `audout` foreground thread (`4 × 4096` page-aligned buffers) with seamless `"tri"` IPC handoff to **`sys-triplayer`** (`TID 4200000000000FFF`) and in-game **`ovl-TriPlayer.ovl`** control.

---

## TriPlayer Bug Fixes Included

`v1.3.0` integrates **TriPlayer** (`sys-triplayer` + `ovl-TriPlayer.ovl`) directly with its major upstream issues fixed:

- **Fixed Game Audio Crashes &amp; High RAM Usage (`#70`, `#31`, `#39`, `#80`)**: Replaced TriPlayer's permanently-held `audren` driver with on-demand `libnx` `audout` (`4 × 4096` buffers, closed immediately on pause/stop/sleep) and reduced static heap from `2 MiB` to `512 KiB` (`0x80000`).
- **Fixed Modern HOS / `npdmtool` Build &amp; Boot Issues (`#81`, `#69`)**: Updated `sys-triplayer.json` to `program_id`, 39-bit `address_space_type: 3`, and `force_debug: false`; replaced `minIni` and `mpg123`/`freetype`/`libpng` external portlib requirements with clean-room self-contained decoders + `stb_image`.
- **Fixed `R` Button Breaking in Games (`#77`)**: Removed sysmodule `padConfigureInput` hijack from `NX::Hid` and disabled intrusive combo polling by default.
- **Fixed Overlay Crashes, Empty Queue &amp; Seeking (`#71`, `#79`, `#48`, `#50`)**: Rebuilt `ovl-TriPlayer.ovl` with modern `masagrator/libtesla`, removed the hard failure when `/switch/TriPlayer/data.sqlite3` is absent, added automatic `sdmc:/music` scanning when opened empty, fixed `0/0` progress-bar NaN, added `L`/`R` ±10s seek + `ZL`/`ZR` volume, and fixed IPC shutdown hang on `Quit`.

---

## Installation

> For detailed Switch setup instructions, read [**docs/USAGE_GUIDE.md**](docs/USAGE_GUIDE.md).

### 1. Download Release (`v1.3.0`)

From [**GitHub Releases (v1.3.0)**](https://github.com/Leon-Ning-san/OrpheusPlayer/releases/latest):

| File | Platform | Purpose |
| :--- | :--- | :--- |
| **`Orpheus-v1.3.0-Windows-x64.exe`** | Windows 10 / 11 (x64) | Standalone zero-dependency Onyx Chapters desktop player (multi-format video + lossless audio + Lua plugins) |
| **`Orpheus-v1.3.0-Switch.nro`** | Nintendo Switch | Foreground Onyx Chapters media player (`1280×720` fullscreen multi-format video + `.srt`/`.vtt` subtitles + lossless audio + TriPlayer IPC) |
| **`TriPlayer-Fixed-v1.3.0-Switch.zip`** | Nintendo Switch | Fixed `sys-triplayer` (`4200000000000FFF/exefs.nsp`) + `ovl-TriPlayer.ovl` for HOME &amp; in-game background audio |

### 2. Deploy on Nintendo Switch

1. Rename `Orpheus-v1.3.0-Switch.nro` to `Orpheus.nro` and copy it to:
   ```text
   sdmc:/switch/Orpheus/Orpheus.nro
   ```
2. *(For background playback)* Extract **`TriPlayer-Fixed-v1.3.0-Switch.zip`** to the **root of your SD card**:
   ```text
   sdmc:/
   ├── atmosphere/contents/4200000000000FFF/
   │   ├── exefs.nsp
   │   ├── toolbox.json
   │   └── flags/boot2.flag
   └── switch/.overlays/
       └── ovl-TriPlayer.ovl
   ```
3. **Perform a full Reboot** into Atmosphère, put audio files in `sdmc:/music/` and video files (plus matching `.srt`/`.vtt` subtitles) in `sdmc:/video/` (or `sdmc:/music/`), and launch **Orpheus** from Homebrew Menu.

---

## Controls

### Desktop (Windows / macOS / Linux)

| Shortcut / Action | Function |
| :--- | :--- |
| **`I`** or **`+`** button / Drag &amp; Drop | Import multi-format videos, audio files, folders, or `.srt`/`.vtt`/`.lrc` subtitles |
| **`Space`** | Play / Pause |
| **`F`** / **Double-click video** / **`⤢`** button | Toggle true OS borderless Cinema Fullscreen (`Esc` restores window) |
| **`←` / `→`** | Previous / Next item |
| **`↑` / `↓`** | Volume ±5% |
| **Notched Rail / Dotted Slider** | Drag to scrub timeline or adjust playback speed (`0.5×–2.0×`) / volume |

### Nintendo Switch

| Input | Library View | Now Playing / Lyrics View | `1280×720` Video Cinema Fullscreen |
| :--- | :--- | :--- | :--- |
| **`↑` / `↓` / Left Stick** | Scroll media | D-Pad Volume ±5% | `↑`/`↓` Volume ±5% · Left Stick `←`/`→` Seek ±10s |
| **Right Stick `↑` / `↓`** | Volume ±5% | Volume ±5% | Volume ±5% |
| **Left Stick `←` / `→`** | — | Seek -10s / +10s | Seek -10s / +10s (D-Pad `←`/`→` also seeks) |
| **`A`** / **Tap video** | Play audio / Open video in Cinema Fullscreen | Play / Pause | Play / Pause (also wakes HUD) |
| **`L` / `R`** | Prev / Next | Prev / Next | Prev / Next item |
| **`B`** / **`X`** | `X` Open Player · `B` Exit dialog | Back to Library | Exit `1280×720` Cinema Fullscreen |
| **`Y`** | Toggle Portrait (`720×1280`) / Landscape (`1280×720`) | Toggle Portrait / Landscape | *(Locks `1280×720` horizontal; restores on exit)* |
| **`ZL` / `ZR`** | Favorite / Toggle Onyx Dark &amp; Light | Favorite / Toggle Theme | — |
| **`-`** | Search Library | Search Library | — |
| **`+` / `HOME`** | Exit / Auto Handoff to `sys-triplayer` | Exit / Auto Handoff (audio) | Pause video cleanly / Exit |

---

## Building from Source

### Desktop (Windows MinGW / macOS / Linux)

```bash
# Builds Orpheus.exe (Windows) or Orpheus (macOS / Linux)
make -f Makefile.desktop
```

### Nintendo Switch (`devkitA64`)

```bash
export DEVKITPRO=/opt/devkitpro
export PATH="$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/portlibs/switch/bin:$PATH"

# 0. Install switch-ffmpeg for Switch multi-format 1280x720 video decoding
dkp-pacman -S --needed switch-pkg-config switch-ffmpeg

# 1. Orpheus player (.nro)
make clean && make -j$(nproc)

# 2. Fixed TriPlayer Sysmodule & Overlay (requires libtesla at triplayer/Overlay/libs/libTesla)
make -C triplayer/Common/libs/SQLite -j$(nproc)
make -C triplayer/Sysmodule clean && make -C triplayer/Sysmodule -j$(nproc)
make -C triplayer/Overlay clean && make -C triplayer/Overlay -j$(nproc)
```
