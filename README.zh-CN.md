<div align="center">
  <img src="icon.jpg" width="120" alt="Orpheus Icon" />

  <h1>Orpheus</h1>

  <p>
    <strong><a href="README.md">English</a> | <a href="README.zh-CN.md">简体中文</a></strong>
  </p>

  <p>
    <strong>纯开源多格式影音与无损音乐播放器 · Onyx Chapters 设计体系（<code>v1.3.0</code>）</strong>
  </p>

  <p>
    <em>Onyx Chapters 纯黑精密仪表风 × 多格式视频播放与字幕 × 无损音频 × 桌面端 &amp; Switch 横竖屏双适配 × 修复版 TriPlayer 后台听歌</em>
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
    <a href="#界面预览">界面预览</a> ·
    <a href="#新增特性onyx-chapters-与多格式视频">新增特性</a> ·
    <a href="#核心特性">核心特性</a> ·
    <a href="#已修复的-triplayer-问题">TriPlayer 修复项</a> ·
    <a href="#安装与使用">安装与使用</a> ·
    <a href="#按键与触控速查">操作速查</a> ·
    <a href="#从源码构建">源码构建</a> ·
    <a href="DESIGN.md">DESIGN.md</a>
  </p>
</div>

---

> [!NOTE]
> **独立开源与合规声明**（详见 [DISCLAIMER.zh-CN.md](DISCLAIMER.zh-CN.md) · [triplayer/LICENSE](triplayer/LICENSE)）
> - **Orpheus** 基于公开开源工具链 `MinGW / Clang / SDL2 / devkitA64 / libnx`、`dr_libs`、`stb`、`Lua 5.4`、`SQLite` 与 `libtesla` 从零编写，并在 Switch 端直接接入经 Bug 修复的 MIT 开源 **TriPlayer**（`sys-triplayer` + `ovl-TriPlayer.ovl`）实现后台播放。
> - 本项目**不含任何闭源官方 SDK、密钥、系统破解或版权音视频资源**，与任何硬件厂商无官方关联。

---

## 界面预览

### 桌面端 &amp; 移动端 Onyx Chapters 界面（实时多格式视频 · 双语外挂字幕 · 四屏完整架构）

| 宽屏 Focus 舞台（`1280×800` · 16:9 实时视频播放 + `.srt` 双语字幕） |
| :---: |
| ![桌面端 Focus 舞台](previews/desktop_onyx_focus.png) |

| Focus 播放舞台 (`402×874`) | Queue 媒体库与 16:9 海报 | Library 统计与云端插件 | Studio Hue Card 设置页 |
| :---: | :---: | :---: | :---: |
| <img src="previews/mobile_onyx_focus.png" width="210" alt="Onyx Focus 舞台" /> | <img src="previews/mobile_onyx_queue.png" width="210" alt="Onyx Queue 媒体库" /> | <img src="previews/mobile_onyx_stats.png" width="210" alt="Onyx 统计与插件" /> | <img src="previews/mobile_onyx_studio.png" width="210" alt="Onyx Studio 卡片" /> |

### Nintendo Switch 掌机端（`1280×720` 视频全屏影院 + 横竖屏双模式 · Onyx Chapters）

| Switch `1280×720` 全屏视频影院（`switch-ffmpeg` 多格式视频 + `.srt`/`.vtt` 字幕 + 自动隐藏 Onyx HUD） |
| :---: |
| ![Switch 1280x720 视频全屏影院](previews/switch_cinema.png) |

| Switch 横屏曲库（`1280×720` · 16:9 海报 + 视频筛选 + Hue Card） | Switch 横屏播放页（`1280×720` · 16:9 舞台 + 点阵音量 + Up Next 队列） |
| :---: | :---: |
| ![Switch 横屏曲库](previews/list_land.png) | ![Switch 横屏播放页](previews/player_land.png) |

| Switch 竖屏曲库（`720×1280` · 六轴旋屏 / 按 `Y` 切换） | Switch 竖屏播放页（`720×1280` · 16:9 舞台 + 分段轨道） |
| :---: | :---: |
| <img src="previews/list_port.png" width="320" alt="Switch 竖屏曲库" /> | <img src="previews/player_port.png" width="320" alt="Switch 竖屏播放页" /> |

---

## 新增特性：Onyx Chapters 与多格式视频

### 1. Onyx Chapters 设计体系（[DESIGN.md](DESIGN.md) · [`src/onyx_tokens.h`](src/onyx_tokens.h) · [`src/onyx_ui.c`](src/onyx_ui.c)）
- **统一 Token 优先**：桌面端与 Switch 端共用一套 Token 文件（`src/onyx_tokens.h`）——纯黑 `#000000` 页面底色、四阶炭灰层级（`#000000` / `#17171A` / `#2E2E31` / `#3D3C41`）、纯白 `#FFFFFF` 作为**唯一控件强调色**，全面去除多余阴影、毛玻璃与边框（仅保留底部悬浮 Tab Capsule 1pt 8% 白色细边）。
- **色彩只来自内容**：每首歌曲或视频均展示真实 16:9 封面/视频帧，无封面时自动生成 7 组高饱和几何 16:9 程序化海报，并由当前播放项驱动三段垂直 **Hue Card** 渐变卡。
- **标志性精密控件**：分段式 **Notched Rail** 进度条与计数轨、**Dotted Slider** 点阵倍速/音量滑块、88pt 纯白主圆盘 + 58pt 炭灰侧盘、46pt 圆角方键、7 列单色柱状图及底部 144pt 渐隐上的悬浮 **Tab Capsule**。
- **Switch `1280×720` 横屏专属重构**：顶栏标题与筛选胶囊独立分行零重叠；横屏曲库左侧全高展示 9 行 16:9 海报并由右上角 **Onyx Short Hue Card** 承接正在播放；横屏播放页左侧提供 16:9 舞台大海报、可拖拽点阵音量滑块、全高歌词/单色频谱与全宽分段轨道，右上角切换为 **`UP NEXT · QUEUE`** 下一首预览卡片，彻底消除重复信息。

### 2. 多格式视频导入与全屏播放（桌面端 &amp; Switch 双端 · [`src/video.c`](src/video.c)）
- **支持 19 种视频格式**：`.mp4`、`.mkv`、`.mov`、`.avi`、`.webm`、`.flv`、`.m4v`、`.wmv`、`.ts`、`.m2ts`、`.mts`、`.mpg`、`.mpeg`、`.ogv`、`.3gp`、`.asf`、`.f4v`、`.vob`、`.rmvb`。
- **全平台原生解码引擎**：
  - **Windows 硬件加速路径**：原生 **Media Foundation**（自动读取 `MF_MT_MINIMUM_DISPLAY_APERTURE` 显示视口裁剪，杜绝非 16 像素对齐视频绿边）。
  - **macOS / Linux / Windows 通用回退**：FFmpeg 管道后端，自动兼容完整版 `rawvideo` 与精简版 `image2pipe` 构建，并配合 `-f wav` 通用音频管道。
  - **Nintendo Switch（`switch-ffmpeg`）**：静态链接 `libavformat` / `libavcodec`（Tegra X1 3 核多线程软解）/ `libswscale` / `libswresample`，自动扫描 `sdmc:/video/` 与 `sdmc:/music/`，独立提供 `视频` 筛选栏与真实首帧缩略图。
- **真·全屏影院体验**：
  - **桌面端**：**双击视频画面**、按 **`F`** 或点击舞台 **`⤢`** 展开键即可一键切换系统级无边框满屏全屏（`Esc` 还原窗口），鼠标移动自动唤出悬浮 HUD；支持 `0.5×–2.0×` 倍速、暂停拖动实时预览帧、多文件/文件夹导入（`I` / `+` / 拖放，自动持久化至 `imported_media.cfg`）及同目录 **`.srt` / `.vtt` 外挂字幕**。
  - **Switch 端**：点选视频自动进入 **`1280×720` 纯黑满屏横屏影院模式**（若原本在竖屏会自动旋转至横屏，退出后还原方向），同步显示底部 **`.srt` / `.vtt` 外挂字幕**，3.5 秒自动隐藏 Onyx HUD（触屏或按任意手柄键唤醒），支持 Joy-Con 全功能快进退、调音与切集。

---

## 核心特性

- **无损音频与多格式视频全兼容**：
  - **桌面端**：FLAC（含 24-bit）、WAV、AIFF、MP3、OGG、M4A/ALAC、AAC、OPUS、WMA、APE、WV 以及 19 种视频封装格式。
  - **Switch 端（`Orpheus.nro` + `switch-ffmpeg`）**：前台支持 FLAC（含 24-bit）、WAV、AIFF / AIFC、MP3、OGG、M4A/ALAC、AAC、OPUS、WMA、APE、WV 与 **19 种多格式视频（`1280×720` 全屏影院）**；后台 `sys-triplayer` 支持 FLAC、WAV、AIFF、MP3、OGG。
- **多源双语歌词与外挂字幕**：
  - 支持本地 `.lrc` / `.txt` / `.srt` / `.vtt`、音频内嵌标签、离线缓存及原生 HTTPS（`lrclib.net`）在线匹配，桌面端搭载物理弹簧双语歌词滚动。
- **桌面端云端插件中心（Lua 5.4）**：
  - 位于 Library 页右上角云端切换入口，完整保留外部 Lua 音源歌单浏览、在线搜索、扫码/Cookie 登录、音质切换与一键保存到本地功能。
- **Switch 原生 `libnx` `audout` + 修复版 `sys-triplayer` 后台听歌**：
  - 前台独立高优先级（`0x2B`）`audout` 线程（`4 × 4096` 页对齐缓冲），按 `HOME` / `+` 无缝通过 `"tri"` IPC 移交 **`sys-triplayer`**（TID `4200000000000FFF`），游戏内用 **`ovl-TriPlayer.ovl`** 随时控歌。

---

## 已修复的 TriPlayer 问题

`v1.3.0` 直接接入并修复了 **`tallbl0nde/TriPlayer`** 的多项核心 Bug：

- **修复进游戏崩溃音频驱动与内存占用过高（Issue `#70`, `#31`, `#39`, `#80`）**：将长期占用的 `audren` 替换为按需申请的 `libnx` `audout`（4 × 4096 页对齐缓冲，暂停/停止/休眠时立即释放），静态堆由 `2 MiB` 压降至 **`512 KiB`**（`0x80000`）。
- **修复现代系统构建与 HOS 19/20/21+ 开机兼容性（Issue `#81`, `#69`）**：修复 `sys-triplayer.json`（`program_id`、39-bit `address_space_type: 3`、`force_debug: false`），移除外部 `minIni`/`mpg123`/`freetype`/`libpng` 依赖。
- **修复安装插件后部分场景 `R` 键失灵（Issue `#77`）**：移除后台模块中错误的 `padConfigureInput` 接管逻辑。
- **修复浮层崩溃、空歌单无法播放及无进度拖动（Issue `#71`, `#79`, `#48`, `#50`）**：基于现代 `masagrator/libtesla` 重编 `ovl-TriPlayer.ovl`，解除数据库强依赖，空队列自动扫描 `sdmc:/music`，修复进度条除零 NaN 并加入 `L`/`R` ±10 秒快进退与 `ZL`/`ZR` 调音。

---

## 安装与使用

> Switch 端完整部署与排障请看 [**docs/USAGE_GUIDE.zh-CN.md**](docs/USAGE_GUIDE.zh-CN.md)。

### 1. 下载文件（`v1.3.0`）

前往 [**GitHub Releases (v1.3.0)**](https://github.com/Leon-Ning-san/OrpheusPlayer/releases/latest)：

| 文件名 | 平台 | 用途 |
| :--- | :--- | :--- |
| **`Orpheus-v1.3.0-Windows-x64.exe`** | Windows 10 / 11 (x64) | 零依赖单文件桌面版（多格式视频导入播放 + 无损音频 + Onyx Chapters UI + Lua 插件） |
| **`Orpheus-v1.3.0-Switch.nro`** | Nintendo Switch | 掌机端 Onyx Chapters 影音播放器（`1280×720` 全屏多格式视频 + `.srt`/`.vtt` 字幕 + 无损音乐 + TriPlayer 接力） |
| **`TriPlayer-Fixed-v1.3.0-Switch.zip`** | Nintendo Switch | 修复版 `sys-triplayer`（`4200000000000FFF`）+ `ovl-TriPlayer.ovl`（仅需后台听歌时安装） |

### 2. Switch 部署到 SD 卡

1. 将 `Orpheus-v1.3.0-Switch.nro` 重命名为 `Orpheus.nro`，复制到：
   ```text
   sdmc:/switch/Orpheus/Orpheus.nro
   ```
2. *（若需后台听歌）* 将 **`TriPlayer-Fixed-v1.3.0-Switch.zip`** 直接解压并合并到 **SD 卡根目录**：
   ```text
   sdmc:/
   ├── atmosphere/contents/4200000000000FFF/
   │   ├── exefs.nsp
   │   ├── toolbox.json
   │   └── flags/boot2.flag
   └── switch/.overlays/
       └── ovl-TriPlayer.ovl
   ```
3. **完全重启 Switch 进入 Atmosphère**，将音乐放入 `sdmc:/music/`，将视频（及同名 `.srt`/`.vtt` 字幕）放入 `sdmc:/video/`（或 `sdmc:/music/`），在 Homebrew Menu 启动 **Orpheus** 即可。

---

## 按键与触控速查

### 桌面端（Windows / macOS / Linux）

| 快捷键 / 操作 | 功能 |
| :--- | :--- |
| **`I`** 或点击 **`+` / 导入视频** / 拖放文件 | 导入多格式视频、音频、目录或 `.srt`/`.vtt`/`.lrc` 字幕歌词 |
| **`Space`** | 播放 / 暂停 |
| **`F`** / **双击视频画面** / **`⤢`** 展开键 | 一键切换系统级无边框满屏影院全屏（`Esc` 还原窗口） |
| **`←` / `→`** | 上一首 / 下一首 |
| **`↑` / `↓`** | 音量 ±5% |
| **拖动分段轨道 / 点阵滑块** | 快进定位，或调节播放倍速（`0.5×–2.0×`）/ 音量 |

### Nintendo Switch 端

| 按键 | 曲库列表页 | 沉浸播放 / 歌词页 | `1280×720` 视频全屏影院 |
| :--- | :--- | :--- | :--- |
| **`↑` / `↓` 或 左摇杆** | 上下选媒体 | 十字键调节音量（±5%） | `↑`/`↓` 音量 ±5% · 左摇杆 `←`/`→` 快进退 ±10 秒 |
| **右摇杆 `↑` / `↓`** | 音量 ±5% | 音量 ±5% | 音量 ±5% |
| **左摇杆 `←` / `→`** | — | 快退 -10 秒 / 快进 +10 秒 | 快退 -10 秒 / 快进 +10 秒（十字键 `←`/`→` 同效） |
| **`A`** / **触屏点按** | 播放音频 / 视频直进全屏影院 | 播放 / 暂停（视频点画面进全屏） | 播放 / 暂停（同时唤醒 HUD） |
| **`L` / `R`** | 上一项 / 下一项 | 上一项 / 下一项 | 上一集 / 下一集 |
| **`B`** / **`X`** | `X` 进播放页 · `B` 退出弹窗 | 返回曲库 | 退出 `1280×720` 视频全屏 |
| **`Y`** | 切换竖屏（`720×1280`）/ 横屏（`1280×720`） | 切换横竖屏 | *（自动锁定 `1280×720` 横屏，退出还原）* |
| **`ZL` / `ZR`** | 收藏 / 切换 Onyx Dark &amp; Light 主题 | 收藏 / 切换主题 | — |
| **`-`** | 软键盘搜索 | 搜索曲库 | — |
| **`+` / `HOME`** | 退出 / 音频自动移交 `sys-triplayer` | 同左（仅音频） | 自动暂停视频 / 退出 |

---

## 从源码构建

### 桌面端（Windows MinGW / macOS / Linux）

```bash
# 生成 Orpheus.exe (Windows) 或 Orpheus (macOS / Linux)
make -f Makefile.desktop
```

### Nintendo Switch（`devkitA64`）

```bash
export DEVKITPRO=/opt/devkitpro
export PATH="$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$DEVKITPRO/portlibs/switch/bin:$PATH"

# 0. 安装 switch-ffmpeg（开启 Switch 多格式 1280x720 全屏视频解码）
dkp-pacman -S --needed switch-pkg-config switch-ffmpeg

# 1. Orpheus 主程序 (.nro)
make clean && make -j$(nproc)

# 2. 修复版 TriPlayer 后台模块与浮层（需将 libtesla 置于 triplayer/Overlay/libs/libTesla）
make -C triplayer/Common/libs/SQLite -j$(nproc)
make -C triplayer/Sysmodule clean && make -C triplayer/Sysmodule -j$(nproc)
make -C triplayer/Overlay clean && make -C triplayer/Overlay -j$(nproc)
```
