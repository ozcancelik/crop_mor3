# Changelog

## v0.6.0
**New**
- **MJPEG MOV (`1x3`, 5.7K 2270p, 24p):** Crop Mor3 submenu → **MJPEG MOV**. REC then records a `.MOV` in `DCIM` instead of a RAW MLV: `960×2256` with 6:1 pixel aspect (`5760×2256` desqueezed), 4:2:2, about 60 Mbit/s, with 48 kHz stereo sound (Canon sound recording must be on). Needs **RAW video ON** (it borrows its memory) and the camera LCD, not HDMI. OFF by default.
- **`5.7K 2270p` (`1x3`, `1920×2268` → `5760×2268`, 24p only):** taller 1x3 readout with its own sensor timing (from Danne's 5D3 `crop_rec` 1x3 preset). In 24p it takes the place of 5.7K (3:1 Max) in the preset list; 25p/30p keep 5.7K (3:1 Max).
- **Shutter fix** (on by default) keeps Canon's shutter speed in 2270p and 3x3.
- **LiveView LUT (`lv_lut.mo`):** shows a look made from your own `.cube` files (`ML/LUTS/`) in LiveView. It is an approximation (tone curve + saturation, no hue shifts). RAW is never changed, but the look **is** recorded in MJPEG MOV. OFF by default; no LUTs included.
- **EOS-M: `mlv_lite.mo` with LJ92 Huffman** joins `mlv_play` in the EOS-M package. It goes on top of Bilal's Crop mood (2023Aug19); his `crop_rec` stays. In four 1x3 test clips (12-bit lossless, ISO 400) the frames were 24–41% smaller than the same frames would be with Canon's table; the saving depends on the scene. The table also follows the picture while recording. Focus pixels are not removed in camera.
- **LJ92 Huffman is now `Dynamic` by default** (5D3 and EOS-M). If you never changed this setting, you get Dynamic after the update; choose **Canon** for the old behaviour.
- **`mlv_play`** lists and plays the MJPEG MOV clips, with sound. Playback is below 24 fps (frames are skipped, sound stays in sync).

**Fixed**
- **1:1 crop framing:** all 1:1 presets are now centred horizontally (within ~30 px). Before, 1280p/1080p/816p sat about 1100 px to the left.
- **1x3 framing:** recording and preview centred better in 24p, and the preview now shows the recorded rows.
- **2.3K / 3.1K / 3.5K:** vertical stripe noise in the centred window roughly halved (Canon's column correction now matches the window).
- **3x3:** orange right edge gone.
- **60p → 24p:** LiveView no longer stays black after switching from 720p back to 1080p.
- **REC right after a preset or frame rate change** now waits until LiveView is ready, instead of `Raw detect error` or an empty clip.
- **Cleaner mode changes:** no more wrong colours, stale image or white bands when switching between 1:1, 1x3 and Canon frame rates; no pink line at the bottom of the 1x3 preview.

**Removed**
- **5.4K (2040p):** a saved 5.4K setting opens as 5.7K 2270p (24p) or 5.7K (25p/30p).

## v0.5.0
- **2.3K / 3.1K / 3.5K full-width preview:** LiveView now shows the recorded width (two Eeko passes per frame, 30 fps) instead of the centre 1920 px (2.3K/3.1K ~99%, 3.5K ~93% of the width), on 1.1.3 and 1.2.3. The preview stays live and untorn while recording, and comes back after recording. Canon's bottom info bar is hidden in all 1:1 crop presets. The letterbox bars stay in place while a Canon dialog (e.g. ISO) is open.
- **Hi-res stop handshake:** after a recording in 2.3K/3.1K/3.5K, `mlv_lite` waits for `crop_rec` to finish the preview pass before pausing LiveView. Fixes `Err 70` when stopping (or when the card fills up) in these presets.
- **LJ92 Huffman: Dynamic (experimental):** new third choice next to Canon / Optimized. The table is measured from the picture at record start and re-measured about every 8 frames, then switched between frames. Works for 8–14-bit. Measured on 5D3: about −5% vs Optimized on a moving 12-bit clip, −14% vs Canon at 14-bit ISO 100, −18% vs Optimized at 11-bit ISO 100. 14-bit can now be smaller too. Canon's table is still restored after every recording.
- **LJ92 Huffman setting is now saved** (before, it went back to Canon after every restart). The table status moved to the bottom help line.
- **1x3 + PAL 25p freeze fixed:** 1x3 presets with Canon 1080p25 froze the camera (red LED, battery pull). 24p/30p were not affected.
- **FPS override off in 3x3 / 5.4K:** turning FPS override off could freeze LiveView in the 3x3 presets and 5.4K 2040p; the preset's own frame timing is now put back.
- **1x3 preset switch:** no more stale garbage in the preview when switching into 5.4K / 5.7K.
- **`mlv_play`:** no more flicker of the bottom bar and the delete prompt (also in the EOS-M drop-in).
- **Source clean-up:** unused experiment tables (`cm_wr_f1.h`, `cm_wr_f2.h`, `cm_wr_tables.h`), debug logs and test code removed. No change in behaviour.

## v0.4.0
- **Smaller lossless files (experimental):** new `mlv_lite` option **Movie → RAW video → LJ92 Huffman: Canon / Optimized** (default Canon). With Optimized, lossless 8–12-bit clips use a Huffman table made for their bit depth instead of Canon's 14-bit table. Tested on 5D3 1.1.3 and 1.2.3: about −15 to −25% at 12-bit and −30 to −45% at 10/11-bit (larger gains at low ISO). 14-bit stays on Canon's table. Canon's table is put back after every recording, so CR2 photos are not affected. The module only switches tables when the camera's table passes a CRC32 check; Canon's table is not stored in the source.
- **1x3 line at row 1288 fixed (all tall modes):** in 8–12-bit lossless, a dark line could appear on the left half of row 1288. The module now uses a fixed copy of Canon's HIV correction table for the full frame height.
- **5.4K (2040p) 8–12-bit fixed:** prepro/HIV height now matches the 2070-line raw frame. Fixes the 12 Hz flicker, frozen frames and garbage bottom lines in 12-bit (and the `ASSERT` on stop). The LiveView preview sits ~120 raw lines lower in this mode.
- **1:1 crop joystick pan:** the pan window is now set inside Canon's LiveView path, every frame, instead of being corrected afterwards. Fixes pink/frozen LiveView and `Compression error` when recording after panning.
- **RAW video on by default:** a fresh install now starts with both Crop Mor3 (`1:1 crop 1280p`) and RAW video enabled. Existing settings are kept.
- **`mlv_play` bit depth:** clip info, the bottom line and new thumbnails show the real bit depth (10/12/14) instead of always 14-bit. 10/12-bit clips use the full tone table (less banding). Old `.THM` thumbnails may still show the old value. Also in the EOS-M drop-in.

## v0.3.1
- **`mlv_play` colours:** the superpixel renderer now uses the same YUV matrix as the camera's core (BT.709 on the 5D Mark III, BT.601 on EOS-M), so colours match the stock `color` preview. The tone table is now 11-bit (2048 levels): smoother shadows, less banding.
- **`mlv_play` speed:**
  - Info text over the video is repainted only when it changes (frame counter every 5 frames, full repaint on INFO / menu close / new clip / every 150 frames), instead of on every frame.
  - Superpixel and `.PRX` playback write each line straight into every duplicated LCD line, instead of copying the finished line back from uncached LCD memory.
- **Module descriptions** in the ML Modules menu updated for `mlv_lite`, `mlv_play` and `crop_rec` (Crop Mor3), with author and summary.
- **`crop_rec`:** removed a leftover debug log (`ML/LOGS/CMLIVE.LOG`).

## v0.3.0
- **EOS M-Style Menu Structure (`OFF` / `1:1 crop` / `1x3` / `3x3`):**
  - Top-level menu cycles between `OFF`, `1:1 crop`, `1x3`, and `3x3` (automatically matching Canon's active `1080p` vs `720p 50/60fps` video mode), with a `Q` submenu for `Preset:`, `Aspect ratio:`, and `Output:`.
- **New `5.4K (2040p)` (`1808×2040` → `5424×2040 @ 24p`) `1x3` Anamorphic Mode & Shadow Color Shift Fix:**
  - Exceeded 1920 vertical lines in `1x3` mode (24p) with real-time hardware WYSIWYG LiveView preview.
  - Clamped `prepro_yd` to `662` (`1949` total lines) for `HIV` (`EDMAC ch 0x18` darkframe reference table) and `SSLT` while keeping a 293-line end-of-frame OB clamp window (`TimerB = 2395, TimerA = 418, CMOS[1] = 0x348`), eliminating dynamic blue ↔ pink shadow color shifts when panning across scenes.
- **Hi-Res `1:1 crop` (`2.3K`, `3.1K`, `3.5K`) Horizontal Centering Fix:**
  - Locked the `x5` LiveView preview window (`S4_WIN_S` / `S4_WIN_E`) to the exact center of the 3744-pixel `x5` RAW buffer for `2.3K (2336×1312)`, `3.1K (3104×1320)`, and `3.5K (3584×1320)` while preserving joystick panning in `1280p` / `1080p` / `816p`.
- **`3x3` Full-Frame High-FPS Modes (`50/60p HFR`, `45/48p Tall`, `2.40:1 Scope`):**
  - Added `3x3` family for full-frame high-framerate recording (`1920×800 @ 60p`, `1920×960 @ 50p`, `1920×1040 @ 48p`, `1920×1080 @ 45p`) in Canon 720p mode.
- **Safe LiveView Disarm:**
  - Pauses LiveView cleanly before unpatching `L0..L4`, SSLT margins, and Eeko tables when turning off or switching families so DMA never sees mismatched tables mid-frame.

## v0.2.0
- **5D Mark III (Firmware 1.2.3) — Full Support Verified on Hardware:**
  - Single binary auto-detects Firmware `1.1.3` and `1.2.3` at runtime (`cm_fw_113` / `cm_fw_123`).
  - Fixed `Eeko` `0x402` mode-5 2nd-scaler vertical ratios (`w[20]/w[21]`) for 1272-line `x5` output, preventing `VGAIMG_VRAM1..3` overflow into `EXMEM3_AREA1` (`PackHeap`) on 1.2.3 (eliminates both horizontal scanline flicker and `MENU` / `RAW` crashes).
  - Fixed `0x302` `f4_modify()` preserving `w[11] = 0` (L0 C-plane chroma phase matching `x5` `C0F38458 = 0x8DD80000`), giving full vivid accurate colors across all ISOs.
  - Verified on real 5D Mark III running Canon 1.2.3.
- **Release Packaging:**
  - Included pre-enabled `ML/SETTINGS/*.EN` flags in release ZIPs.

## v0.1.0
- **5D Mark III (1.1.3) — `crop_rec.mo` & `mlv_lite.mo`:**
  - Full WYSIWYG LiveView preview + clean RAW recording for `1x3` tall anamorphic modes (`3.4K 16:9`, `4.5K 2.35:1`, `5.7K 3:1`) and `x5` 3x crop modes (`Full`, `1080p`, `Scope`).
  - Eliminated 12-second OB drift / pink gradient (`ADTG PowerSaveTiming = 0`).
  - Safe `L0..L4` buffer layout, proper `RAWC` binning metadata, and symmetric framing bars.
- **5D Mark III & EOS-M — `mlv_play.mo`:**
  - 3×2 thumbnail gallery with `.THM` v2 disk cache and dynamic resolution badges (`3.4K`, `4.5K`, `5.7K`, etc.).
  - Automatic Bayer phase detection (corrects magenta tint on EOS-M `1x3` tall clips).
  - Safe delete confirmation (defaults to `[ Cancel ]`, also accessible via `INFO → SET` for cameras without a `TRASH` key).
  - Touchscreen event protection on EOS-M and macOS `._*` junk file filtering.
  - Inline render + HUD + OSD fallback when DryOS task pool is full on EOS-M.
  - `.PRX` realtime proxy playback (auto-built during first sequential pass, played at exact source FPS afterwards; auto-cleans incomplete `.PRX` files; falls back to RAW when zoomed).
