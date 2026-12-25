<h1 align="center">
  <img src="docs/assets/img/crop_mor3_logo.png" alt="Crop Mor3 (crop_mor3)" width="440">
</h1>

**Crop Mor3** is Crop Mood for the 5D Mark III, by Özcan Çelik: a port of Bilal Fakhouri's `crop_rec` for the EOS M. 13 presets, three families: `1:1 crop` up to 3.5K, `1x3` up to 5.7K, `3x3` up to 60p. What you see on the LCD is what you record.

**Website and interactive simulator:** https://ozcancelik.github.io/crop_mor3/

Magic Lantern modules for the **Canon EOS 5D Mark III** (plus `mlv_play` and `mlv_lite` for **EOS-M**):

- **`crop_rec.mo`** (**Crop Mor3**) — Drop-in replacement for `crop_rec.mo` on 5D Mark III with EOS M-style `1:1 crop` (`1280p` / `1080p` / `816p` / `2.3K` / `3.1K` / `3.5K`), `1x3` tall anamorphic (`3.4K` / `4.5K` / `5.7K` / `5.7K 2270p`), and `3x3` High-FPS (`50/60p` / `45/48p Tall` / `2.40:1 Scope`) LiveView preview and RAW readout modes.
- **`mlv_lite.mo`** — Matching `1x3` tall anamorphic (up to `2268p`), `1:1 crop`, & `3x3` High-FPS RAW recording (`10/12/14-bit` lossless & uncompressed) with clean `RAWC` binning metadata and symmetric framing guides. **LJ92 Huffman: Optimized / Dynamic** (default Dynamic) for smaller lossless files (Optimized: about −15 to −25% at 12-bit, −30 to −45% at 10/11-bit; Dynamic adapts the table to the picture while recording, 8–14-bit).
- **`mlv_play.mo`** — Rewritten MLV player: gallery with thumbnails and clip details, real-time `.PRX` proxies with sound, LUTs and `.cube` files, 10/12/14-bit and LJ92. See [mlv_play](#mlv_play) below.
- **`lv_lut.mo`** — LiveView look from your own `.cube` files. See [LiveView LUT](#liveview-lut) below.

> [!IMPORTANT]
> **Download ready-to-use packages from the [Releases](../../releases) page.**
> These packages **never** include `ML-SETUP.FIR` and do not touch Canon ROM, NVRAM, or bootflags. Your card must already be bootable with official Magic Lantern.

> [!WARNING]
> **AI-assisted, not independently verified.** The register values, firmware addresses and hooks in these modules were found with the help of an AI model (LLM) during reverse engineering. Every mode was tested on my own cameras, but none of it has been reviewed or confirmed by Magic Lantern developers. Some values may be wrong or cause crashes in situations I haven't tested. Use at your own risk.

---

## Supported Cameras & Modes

### Canon EOS 5D Mark III (Firmware 1.1.3 & 1.2.3)
Both official Canon firmwares **1.1.3** and **1.2.3** are fully supported and verified on real hardware (same `crop_rec.mo` binary auto-detects firmware at runtime).

In the **Movie → Crop Mor3** menu, press **SET** to cycle the readout family (`OFF` → `1:1 crop` → `1x3` → `3x3`) and press **Q** to choose the **Preset**:

| Crop Mor3 Family | Preset | Raw Capture | Final Output | H FOV | V FOV | LiveView Preview |
|---|---|---|---|---|---|---|
| **1:1 crop** | `1280p (3:2)` | `1920×1280` | `1920×1280` | 33% | 33% | WYSIWYG (`x5`, pan with joystick) |
| **1:1 crop** | `1080p (16:9)` | `1920×1080` | `1920×1080` | 33% | 28% | WYSIWYG (`x5`, pan with joystick) |
| **1:1 crop** | `816p (2.35:1)` | `1920×816` | `1920×816` | 33% | 21% | WYSIWYG (`x5`, pan with joystick) |
| **1:1 crop** | `2.3K (16:9)` | `2336×1312` | `2336×1312` | 41% | 34% | WYSIWYG (`x5`, full width) |
| **1:1 crop** | `3.1K (2.35:1)` | `3104×1320` | `3104×1320` | 54% | 34% | WYSIWYG (`x5`, full width) |
| **1:1 crop** | `3.5K (2.71:1)` | `3584×1320` | `3584×1320` | 62% | 34% | WYSIWYG (`x5`, ~93% of width) |
| **1x3** | `3.4K (16:9)` | `1136×1920` (24p) | `3408×1920` | 59% | 50% | WYSIWYG |
| **1x3** | `4.5K (2.35:1)` | `1504×1920` (24p) | `4512×1920` | 78% | 50% | WYSIWYG |
| **1x3** | `5.7K (3:1 Max)` | `1920×1920` (24p) | `5760×1920` | 100% | 50% | WYSIWYG |
| **1x3** | `5.7K 2270p` | `1920×2268` (24p only) | `5760×2268` | 100% | 59% | WYSIWYG |
| **3x3** | `50/60p (HFR)` | `1920×800` (60p) / `1920×960` (50p) | `1920×800` / `1920×960` | 100% | 63% / 75% | WYSIWYG (Canon 720p mode) |
| **3x3** | `45/48p Tall` | `1920×1040` (48p) / `1920×1080` (45p) | `1920×1040` / `1920×1080` | 100% | 81% / 84% | WYSIWYG (Canon 720p mode) |
| **3x3** | `2.40:1 Scope` | `1920×800` (50/60p) | `1920×800` | 100% | 63% | WYSIWYG (Canon 720p mode) |

> [!NOTE]
> **`x5` frame rate (`29.776 fps`):** Canon's `x5` focus-zoom LiveView natively runs at `29.776 fps` regardless of the Canon menu's 24p/25p/30p setting (standard Canon 5D3 hardware behavior on both 1.1.3 and 1.2.3). To shoot `23.976 fps` in `1:1 crop` modes, enable Magic Lantern's **Movie → FPS override** (`23.976`). The `1x3` tall anamorphic modes follow Canon's selected FPS automatically (`24p`, `25p`, `30p`), and `3x3` High-FPS modes require Canon's video mode set to `720p 50/60fps`.

### MJPEG MOV (5.7K 2270p)

A smaller, ready-to-edit alternative to RAW in **1x3 → 5.7K 2270p** (Canon 24p). Turn on **Crop Mor3 → Q → MJPEG MOV**, then press REC.

- `960×2256`, 6:1 pixel aspect → `5760×2256`, 4:2:2 8-bit, about 60 Mbit/s, 48 kHz stereo sound.
- Saved as `DCIM/…/Mdd-hhmm.MOV`. The aspect ratio is stored in the file; if your editor ignores it, stretch the width ×6.
- Needs **RAW video ON** and **card spanning OFF** (it uses RAW video's memory), and the camera LCD (no HDMI).
- Sound follows Canon's sound recording setting.
- The horizontal detail is half of the RAW clip (960 instead of 1920 columns).

### Canon EOS-M (Firmware 2.0.2 — `mlv_play.mo` + `mlv_lite.mo`)
- Two modules that go on top of **Bilal's Crop mood (2023Aug19)**. His `crop_rec.mo` and all his presets stay as they are.
- `mlv_lite.mo` adds **LJ92 Huffman** (default Dynamic): smaller lossless files, so longer clips on the slow EOS-M card interface. In four 1x3 test clips (12-bit lossless, ISO 400) the frames were 24–41% smaller than the same frames would be with Canon's table. The saving depends on the scene.
- **Bit depth:** with Crop mood on, set it in **Crop mood → Bit-depth**. The 14/12/8–11-bit choice in **RAW video → Data format** does not change it there; just keep Data format on a lossless option.
- `mlv_play.mo`: same player as on the 5D3 (see below).
- Focus pixels are not removed in camera. Remove them in post (e.g. MLV App), as before.
- No ERASE key: delete from the gallery with `INFO → SET`. Touch events are ignored, and it still runs when DryOS is out of task slots.

---

## mlv_play

**Browse**
- 3×2 gallery with mode badges (`5.7K`, `1080p`…) and an SD/CF tag.
- Thumbnails saved as `.THM`: instant on the next visit.
- **INFO**: clip details. Size, date, raw → desqueezed size, bit depth, LJ92, black level, fps, frames, length, MB/s, ISO, shutter, WB, lens, audio.
- Safe delete: always starts on **Cancel**.
- Hides macOS `._` files. Plays old `.RAW` clips and the MJPEG MOV clips of Crop Mor3 too (MOV: below 24 fps, sound in sync).

**Play**
- `.PRX` proxy: built on the first play (`PRX+`), then real time at the clip's fps.
- A proxy takes 170–345 KB per frame depending on the aspect ratio (≈ 250–500 MB per minute at 24p). Delete `.PRX` files to free space; they are rebuilt when needed.
- Sound from the MLV, in sync, during proxy playback. Mute, 1–5, +6 dB, +12 dB.
- Pause, previous / next clip, back to the gallery, progress bar.
- 4-step zoom, pan with the arrows (zoom reads the raw).
- `exact`: real-time pacing. `all`: every frame.

**Look**
- Superpixel renderer (default): 10, 12 and 14-bit, uncompressed and LJ92.
- 1x3 clips desqueezed automatically (RAWC). Bayer phase detected per clip.
- Right colours: BT.709 on the 5D3, BT.601 on EOS-M.
- LUTs: Orig, Rec709, Kodak, Warm, Teal, B&W, plus your own `.cube` files in `ML/LUTS/` (up to 24).

**Controls**

| Key | Gallery | Playback |
|---|---|---|
| SET | Play clip | Show the playback bar |
| Arrows / wheel | Select clip | Wheel ◀ ▶: previous / next clip |
| PLAY | Exit | Pause / play |
| INFO | Clip details | Info text on / off |
| TRASH | Delete (starts on Cancel) | Delete |
| RATE | – | Next LUT |
| ZOOM | – | Zoom, arrows to pan |
| Q | – | Show / hide the playback bar |
| MENU | Exit | Back to the gallery |

Playback bar: Grid · ◀◀ · pause · ▶▶ · quality (color / fast / super) · LUT · volume · exact / all · Delete · Quit. Quality, LUT, volume and exact / all are remembered.

**vs. stock mlv_play**

| | Stock | Crop Mor3 |
|---|---|---|
| Bayer phase | Fixed | Detected per clip |
| Real time from SD | No | Yes, with `.PRX` |
| Sound | No | Yes (proxy playback) |
| Browsing | Next / previous | Gallery, thumbnails, clip details |
| Looks | – | 6 LUTs + your `.cube` |
| Delete | Press again within 5 s | Confirm screen, starts on Cancel |

---

## LiveView LUT

**Movie → LiveView LUT** shows a look made from a `.cube` file in LiveView. OFF by default.

- Put your `.cube` files in `ML/LUTS/` (up to 48). None are included.
- It is an approximation: the LUT's tone curve and saturation. Hue shifts (e.g. teal / orange) are not shown.
- Set the contrast of Canon's Picture Style to 0.
- **LUT made for**: Rec709, C-Log, LogC, S-Log3 or Apple Log. Auto reads it from the LUT's title or file name.
- RAW is never changed. **MJPEG MOV records the look.**

---

## Tips

- **24p in 1:1 crop:** these modes run in Canon's x5 LiveView at `29.776 fps`. Set **Movie → FPS override** to `23.976`.
- **3x3 High-FPS:** set Canon's movie mode to **720p 50/60fps** first.
- **Panning:** move the 1:1 window with the joystick in 1280p, 1080p and 816p.
- **5.7K 2270p:** Canon 24p only. In 24p it replaces 5.7K (3:1 Max) in the preset list; in 25p/30p you get 5.7K (3:1 Max) instead. It uses a longer sensor frame (timing from Danne's 5D3 `crop_rec` 1x3 preset).
- **Shutter fix** (Crop Mor3 submenu, on by default): 2270p and 3x3 change the sensor timing; this keeps the shutter speed you set in Canon's menu. Turned off, the real exposure differs from what Canon shows.
- **Card speed:** 2.3K–3.5K 1:1 crop and 5.7K need a fast card. How long you can record depends on your card.

## Limitations

- **Tall height:** 1x3 modes read 1920 lines (1728 at 25p, 1536 at 30p). Taller readouts with Canon's own sensor timing were unstable (black level drops); only 5.7K 2270p goes taller (2268 lines, 24p only), with its own timing.
- **Preview vs. recording:** the preview never shows more than the recording, but on some presets the recording is slightly larger. 3.5K preview shows ~93% of the recorded width. Other presets differ by under 1% (a few pixels at the edges).
- **1:1 crop height:** the window sits about 190 px above the centre of the sensor.
- **3.5K panning:** with Canon's zoom box at the far right, a thin black strip can appear on the right side of the clip. Keep the box centred.
- **Firmware:** 5D Mark III 1.1.3 and 1.2.3 only. EOS-M 2.0.2 gets `mlv_play` and `mlv_lite` only.
- **mlv_play:** RAW clips play sound only during proxy playback.

## Experimental / not tested

- **Cards:** all modes were tested on an SD card with an overclocked bus (`sd_uhs`). CF cards and long takes are not tested yet.
- **MJPEG MOV:** only short clips were tested. Splitting at 4 GB (FAT32) and single large files (exFAT) are not tested yet.
- **3x3 60p, 8–12-bit:** two clips of earlier test builds had one slightly darker line (left half, row 692). It did not show up in later clips, but the cause is not known.
- **LJ92 Huffman:** Dynamic is the default. On EOS-M it was tested with a few short 1x3 clips (12-bit, ISO 400) so far. Files open in MLV App and in `mlv_play`; other tools that ship their own LJ92 decoder are not tested. Set it to **Canon** if a program cannot open your files.

---

## Installation

### Canon 5D Mark III (1.1.3 or 1.2.3)
1. Ensure your SD/CF card is already bootable with Magic Lantern (`1.1.3` or `1.2.3`).
2. Download `crop_mor3-vX.Y.Z-5D3.113.zip` or `crop_mor3-vX.Y.Z-5D3.123.zip` from **Releases**.
3. Extract `autoexec.bin` and the `ML/` folder directly to the root of your card (required modules are pre-enabled via `ML/SETTINGS/*.EN`).
4. Boot the camera, open ML Menu → **Modules**, and confirm `crop_rec.mo` (**Crop Mor3**), `mlv_lite.mo`, `mlv_play.mo`, `lv_lut.mo`, and `silent.mo` are loaded. On a fresh install, **Crop Mor3** (`1:1 crop 1280p`) and **RAW video** are already on.

### Canon EOS-M (2.0.2)
1. You need a working card with Bilal's **Crop mood 2023Aug19** build. Standard Magic Lantern builds lack functions that `mlv_lite` needs. Other Crop mood builds are not tested.
2. Back up `mlv_lite.mo` and `mlv_play.mo` from `ML/modules/`.
3. Download `crop_mor3-vX.Y.Z-EOSM.202-modules.zip` from **Releases** and copy its `ML/` folder onto the card, replacing the two files.
4. Make sure `crop_rec`, `mlv_lite`, `mlv_play` and `silent` are enabled in ML Menu → **Modules**.
5. To go back, copy your two backed-up files again.

> [!TIP]
> **macOS users:** When copying files to FAT32/exFAT cards from macOS, use `cp -X` (or clean `._*` files) so DryOS does not see AppleDouble metadata files as ghost modules or clips. The release ZIPs are already packaged without `._*` files.

---

## Source Code & License

Modified module sources are included under [`src/`](src/) (`crop_rec`, `mlv_lite`, `mlv_play`, `lv_lut`, and the lossless encoder file from `silent`) for full transparency and GPLv2 compliance.

The 5D3 `autoexec.bin` also contains small changes to the Magic Lantern core (`src/gui-common.c`, `src/raw.c`). They are in [`src/core/ml-core.patch`](src/core/ml-core.patch), made against commit `5f0cda8` of the `crop_rec_4k_mlv_snd` branch in [bilalfakhouri/magiclantern_hg_02](https://github.com/bilalfakhouri/magiclantern_hg_02). Apply it with `git apply`.

© 2026 Özcan Çelik. Licensed under the **GNU General Public License v2.0** (same as Magic Lantern). See [LICENSE](LICENSE).
