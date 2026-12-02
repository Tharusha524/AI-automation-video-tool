# 03 — Architecture

Working name: **MotionForge Studio**. The name can change; it only appears in a few places.

## 1. Big picture

```
┌──────────────────────────── UI (Qt Widgets) ────────────────────────────┐
│ Dashboard · Media Library · Timeline · Preview · Inspector · Curves ·   │
│ Effects/Transitions/Templates browsers · Audio mixer · Export queue     │
└───────────────┬───────────────────────────────────────┬─────────────────┘
                │ commands (undoable)                    │ read-only views
┌───────────────▼──────────────── CORE MODEL ───────────▼─────────────────┐
│ Project ▸ Sequences ▸ Tracks ▸ Clips/Layers ▸ Properties ▸ Keyframes    │
│ Undo stack · Time (flicks) · Easing · Parenting · Templates/Presets     │
└──────┬──────────────┬──────────────┬───────────────┬──────────────┬─────┘
       │              │              │               │              │
┌──────▼─────┐ ┌──────▼─────┐ ┌──────▼──────┐ ┌──────▼──────┐ ┌─────▼──────┐
│  MEDIA     │ │  RENDER    │ │  AUDIO      │ │ AUTOMATION  │ │  PROJECT   │
│ FFmpeg     │ │ OpenGL 3.3 │ │ mixer, FX,  │ │ composition │ │ SQLite I/O │
│ decode,    │ │ compositor,│ │ beat detect,│ │ engine,     │ │ autosave,  │
│ proxies,   │ │ effects,   │ │ playback    │ │ templates,  │ │ recovery,  │
│ thumbs,    │ │ text, 2.5D │ │ (miniaudio) │ │ beat sync   │ │ relink,    │
│ waveforms  │ │ camera     │ │             │ │             │ │ packaging  │
└──────┬─────┘ └──────┬─────┘ └─────────────┘ └─────────────┘ └────────────┘
       │              │
┌──────▼──────────────▼─────┐      ┌────────────────────────────┐
│ EXPORT: render queue →    │      │ AI (optional plugin DLL,   │
│ GL frames → FFmpeg encoder│      │ loaded only when enabled)  │
└───────────────────────────┘      └────────────────────────────┘
```

**Golden rule:** the *core model* knows nothing about Qt widgets, OpenGL or FFmpeg. That makes it fast to unit-test and safe to change.

## 2. Key decisions, in simple English

| # | Decision | Why |
|---|---|---|
| D1 | **Qt Widgets** for the UI, not QML | Professional docking panels (`QDockWidget`), saved layouts and keyboard shortcuts come built in. It uses less memory than QML, and the timeline is custom-drawn either way. |
| D2 | **One render engine (OpenGL 3.3 Core) for preview AND export** | What you see is exactly what you export. Iris Xe supports 4.6, but we target 3.3 so it also runs on older PCs. |
| D3 | **CPU fallback = Mesa llvmpipe** (`opengl32sw.dll`, ships with Qt) | We keep one rendering code path instead of two. If the GPU driver fails, the same shaders run on the CPU, slower but correct. |
| D4 | **Time is stored as 64-bit integer "flicks"** (1/705,600,000 s) | Every common frame rate (23.976, 24, 25, 29.97, 30, 50, 60) and audio rate divides into it exactly. No rounding drift, so edits stay frame-accurate. |
| D5 | **The project file is a single SQLite database** (`.mfproj`) | Crash-safe (transactions, WAL), one file to back up, fast partial saves for autosave. A `schema_version` table handles upgrades. |
| D6 | **Every edit is an undoable Command** | Undo and redo work everywhere, including after automatic generation. The generator only issues normal commands, so its output is always editable. |
| D7 | **Automatic generation produces a normal timeline** | Not a black box. A template plus your assets becomes ordinary tracks, clips, keyframes and effects. |
| D8 | **FFmpeg via its C libraries (DLLs)**, not by calling `ffmpeg.exe` | Frame-accurate seeking, hardware decoding and direct GPU-to-encoder export. LGPL-compliant dynamic linking. |
| D9 | **Encoder is chosen by a first-run benchmark** | Quick Sync is currently slower than OpenH264 on this machine (old driver). We measure instead of assuming. |
| D10 | **Proxy editing on by default for sources above 1080p or in heavy codecs** | D: is a hard disk and RAM is limited. Proxies are small 540p/720p files that are fast to seek. |
| D11 | **Bounded caches with hard limits** | Frame cache in RAM (default 1 GB) and disk cache (default 20 GB on D:), with least-recently-used eviction. The caches can never fill a drive. |
| D12 | **Effects are GLSL shaders with typed parameters** | Fast on Iris Xe, easy to add more, and every parameter can be keyframed. |
| D13 | **Text: Qt's HarfBuzz shaping, glyphs rendered to GPU atlases** | Correct shaping for complex scripts, including Sinhala. Per-character and per-word animation is cheap. |
| D14 | **Audio playback: miniaudio. Analysis: FFT plus spectral-flux beat detection** | Tiny, public domain, no Qt Multimedia needed (it isn't installed). |
| D15 | **AI lives in a separate optional DLL** | The main app never loads ONNX Runtime or models unless you turn AI on. |
| D16 | **All writable paths are configurable and default to D:** | `D:\MotionForge\{Projects,Cache,Proxies,Renders,Autosave,Models,Logs}` |
| D17 | **Software video decoding** (FFmpeg, 2–4 threads), no D3D11VA | Measured on this PC: 1080p H.264 at ~540 fps in software vs ~66 fps with hardware decoding (2022 driver). Re-check after a driver update. |
| D18 | **Proxies are MJPEG (540p) in Matroska** | Every frame is a keyframe, so scrubbing is instant. Cheap to decode, no codec patents. Timestamps match the original, so proxies can be switched on and off at any time. |
| D19 | **Phase 3 compositor runs on the CPU (QPainter)**, behind an interface the GPU compositor will replace in Phases 4–5 | Stacking clips needs no GPU. Measured 5 ms/frame for 1080p→540p preview. Effects and transforms will need OpenGL. |
| D20 | **Audio is the master clock** during playback (miniaudio/WASAPI; a ring buffer filled by its own thread) | Picture follows sound, so there's no lip-sync drift. The real-time callback never decodes, so no audio glitches. |
| D21 | **Timeline edits are pure functions plus before/after snapshot commands** | Overwrite, move, trim, split and ripple are easy to test, and undo always restores the exact state. |
| D22 | **The compositor stays on the CPU through Phase 4**, still behind the same interface | Measured: a 6-layer motion graphics frame (1080p video, image, two animated outlined texts, two trim-path shapes) renders in 5–10 ms at 960×540. Preview and export share this one renderer, so they match. GPU rendering is introduced where it pays off: blur, glow and other heavy effects (Phase 5). |
| D23 | **Keyframe times are stored in the clip's source time** | Moving or trimming a clip never shifts its animation relative to its content (as in After Effects). |
| D24 | **One easing model: cubic Bezier per segment** (the CSS model), plus Hold and Linear | Presets (Ease In/Out/In-Out, Back overshoot, Expo) and custom curves use the same code. Checked against the browser reference value for CSS `ease`. |
| D25 | **Generated layers (text, shapes, solids) are clips with JSON content**; animatable values live in a property map | New options can be added without changing the project format. Every property gets keyframes, undo and save/load for free. |
| D26 | **Text is laid out by grapheme cluster, word and line** (Qt/HarfBuzz) | Per-character animation never splits a Sinhala/Tamil letter from its vowel signs. |
| D27 | **Effects run on the CPU, multi-threaded, for now; no GPU renderer yet** | Measured on this PC (8 threads): blur 10 ms at preview size and 13 ms at 1080p; glow 11 / 28 ms; 5 layers + 2 effects render in 18–27 ms per frame at half resolution (target < 33 ms). Results are pixel-identical on every PC (golden-image tests) and work even if the graphics driver fails. Revisit GPU effects in Phase 9 if exports with many heavy effects are too slow. |
| D28 | **Blur = 3 box passes (Gaussian approximation) on a reduced copy for large radii** | Cost doesn't grow with the radius; above 10 px the blur works at 1/2 or 1/4 size with no visible difference. Blur is the base of glow, bloom, shadow, sharpen, depth of field and the blur transition. |
| D29 | **A layer's look (effects, masks, matte, blend, transitions, 3D, motion blur) is stored as JSON on the clip; effect/mask numbers are ordinary properties** (`fx.<uid>.<param>`, `mask.<uid>.<param>`) | Every effect parameter gets keyframes, undo, saving, Inspector rows and the curve editor with no extra code. |
| D30 | **Plain layers are drawn straight into the frame; only layers that need it are rendered separately** (effects, masks, matte, blend mode, motion blur, depth blur, transitions) | Keeps simple projects as fast as before. |
| D31 | **Transitions belong to the incoming clip** ("In", from the previous adjacent clip or from nothing) plus an optional "Out" to nothing | No overlapping clips are needed. The outgoing clip continues into its unused source (or holds its last frame). |
| D32 | **Clip timing: `sourceIn` = source time at the clip's first frame; forward clips count up, reversed clips count down** | One rule makes split, trim, overwrite and keyframes correct for any speed and direction. |
| D33 | **MSVC builds use full inlining (`/Ob2`) in RelWithDebInfo** | The default `/Ob1` made per-pixel code 2–3× slower. |
| D34 | **Templates are data (JSON), not code** | New templates need no rebuild. Users can add or override them in `D:\MotionForge\Templates`. The engine is a pure function (template + inputs + media → tracks), so it is easy to test. Format: [templates.md](templates.md). |
| D35 | **Templates are designed for one canvas and scaled by `min(W/w, H/h)`; text is wrapped, then shrunk to fit** | One template works for 16:9, 9:16, 1:1 and 4:5. Wrapping before shrinking keeps titles big and readable. |
| D36 | **Beat tracking: spectral flux → tempo by autocorrelation (with a preference around 120 BPM) → dynamic-programming beat tracker (Ellis) → refine each beat to its attack** | Robust on real music, fast (≈60 ms for 16 s), with no external library or model. Measured within ±25 ms of true beats (less than a frame). Results are cached per file. |
| D37 | **Generated scenes last a whole number of beats; the beat grid wins over the requested scene length** | Every cut lands exactly on a beat (within one frame), which is what makes edits feel "on the music". |
| D38 | **Motion presets write ordinary keyframes; applied from the Inspector they are relative to the layer's resting size, place and opacity** | Presets stay editable in the curve editor. Re-applying presets never shrinks or hides a layer. |
| D39 | **Tests run on the real Windows platform, not "offscreen"** | Offscreen has no real fonts on Windows, so text measurements were wrong. Windows are created but not shown. |
| D40 | **Export = the preview compositor + a parallel encoder thread** (bounded queue of 3 frames) | What you export is what you saw (measured: 44 dB luma PSNR vs the preview). Rendering and encoding overlap, memory stays flat. Measured 33 fps for 1080p motion graphics. |
| D41 | **Write `<file>.part`, rename only when complete** | Cancel, crashes and errors never leave a broken video, and an existing file is only replaced by a finished one. |
| D42 | **Encoder chosen by a one-time speed test, with automatic fallback** | Quick Sync is slower than software with the current driver (25 vs 52 fps). Measuring instead of assuming adapts to driver updates; the fallback means a broken hardware encoder never stops an export. |
| D43 | **All video is BT.709, tagged; decoding honours each file's colour tags** | Avoids the classic colour shift between editors and players (found and fixed in the decoder). |
| D44 | **Render queue with timeline snapshots** | Exports run one at a time in the background; you keep editing, and later edits don't change a queued export. |
| D45 | **Transparent export: ProRes 4444 or VP9 with alpha** | Logo reveals and lower thirds can be used as overlays in other editors. |
| D46 | **Audio volume, pan and fades are ordinary clip properties; automatic tools (ducking, normalize) only write those properties** | Keyframes, undo, saving and the curve editor work for audio with no extra code, and nothing the app does automatically is hidden. |
| D47 | **Soft-knee limiter instead of hard clipping** | Loud mixes never crackle; below −1 dBFS the sound is untouched. |
| D48 | **Particles are stateless (closed-form physics from seeded birth values)** | Any frame can be rendered alone, so scrubbing, reverse and export always match, with no simulation cache. |
| D49 | **Text on a path transforms each grapheme** (arc / sine wave), so Sinhala and other complex scripts stay correctly shaped | Reuses the existing per-character layout; animators and paths combine. |
| D50 | **Logo reveal styles are templates; the studio renders live previews with the user's logo in the background** | New styles need no code, user templates in the "Logo Reveal" category appear automatically, and the result is an ordinary timeline. |
| D51 | **AI lives in a separate plugin DLL with a small C interface, loaded at run time** | The app never links whisper.cpp / ONNX Runtime (verified with `dumpbin`); removing the DLL only disables the AI commands. A C interface survives compiler / runtime differences. |
| D52 | **Models are located, never bundled or downloaded; each model's license is shown and confirmed** | Keeps the app small and licensing clean (e.g. MODNet and the Sinhala Whisper fine-tune are not cleared for commercial use). |
| D53 | **Scene detection is classic (colour-histogram change), not AI** | Fast, exact to the frame on cuts, and available without the plugin. |
| D54 | **No disk flushes on the UI thread for automatic writes** (autosave = snapshot + worker; session lock file = background writer) | On the D: hard disk a flush can take seconds while it is busy; the UI must never wait for it (found by the soak test). |
| D55 | **Crash and hang reports built in** (minidump + stack via DbgHelp; a watchdog samples all threads with allocation-free unwinding if the UI stalls) | Bugs that only happen after an hour, or on someone else's PC, can be found from the report. The same tool served as a sampling profiler in Phase 9. |
| D56 | **Playback renders ahead by the measured render time and shows the newest due frame** | Heavy scenes degrade to "as fast as rendering allows" instead of collapsing to a few frames per second. |
| D57 | **Long-session and crash-safety tests are real**: the actual main window for an hour, and real process kills (TerminateProcess) | Simulated crashes miss what a real kill leaves behind (e.g. the partial export file). |

## 3. Source layout

```
d:\ai video genarator\
├── CMakeLists.txt, CMakePresets.json
├── cmake\                    toolchain helpers, dependency finders
├── src\
│   ├── core\                 time, math, easing, keyframes, model, commands (no Qt GUI)
│   ├── project\              SQLite store, autosave, recovery, relink, packaging
│   ├── media\                FFmpeg probe/decode, hw-decode, proxies, thumbnails, waveforms
│   ├── playback\             compositor, audio mixer, audio output, real-time playback engine
│   ├── effects\              CPU effects and transitions
│   ├── render\               GL context, compositor, shader effects, transitions, text, camera
│   ├── graphics\             layers, shapes, paths, masks, particles
│   ├── automation\           template engine (composition, beat sync), colour looks
│   ├── export\              exporter, encoders + speed test, render queue (progress, ETA, cancel)
│   ├── ai\                   optional plugin (ONNX Runtime / whisper.cpp)
│   └── app\                  main window, panels, workspaces, settings, performance monitor
├── resources\                templates (built into the app); later: icons, presets, fonts (OFL)
├── tests\                    GoogleTest unit and integration tests, render golden images
├── third_party\              small vendored libs (miniaudio, FFT), with licenses
├── installer\                Inno Setup script
└── docs\                     this documentation
```

## 4. Data model (simplified)

```
Project
 ├─ MediaItem (path, hash, probe info, proxy path, status: ok|missing)
 ├─ Composition (width, height, fps, duration, background)
 │   ├─ Camera (2.5D: position, rotation, zoom, perspective)  ← keyframable
 │   └─ Track (video | audio | graphics)
 │       └─ Clip / Layer
 │           ├─ source: MediaItem | Text | Shape | Solid | NestedComposition
 │           ├─ in/out/start (flicks), speed, reverse
 │           ├─ Transform: anchor, position(x,y,z), scale, rotation, opacity  ← keyframable
 │           ├─ parent (another layer), blend mode, masks[]
 │           ├─ effects[] (shader id + parameters, each keyframable)
 │           └─ transition in/out
 └─ ExportPreset[], Workspace layout
```

**Keyframes** store a value, a time, an interpolation (hold, linear or Bezier) and in/out Bezier handles. Ease In, Ease Out and so on are presets over Bezier handles.

## 5. Preview pipeline (how it stays fast)

1. Find which layers are visible at time *t*. The timeline is indexed with an interval tree.
2. Decode the needed frames on worker threads, using hardware decoding (D3D11VA) where possible and the proxy if one exists.
3. Upload them to GPU textures, reusing a fixed texture pool.
4. Composite with shaders at **preview resolution** (Full, 1/2 or 1/4).
5. Store the result in the **RAM frame cache**, keyed by a hash of everything that affects the frame. Unchanged frames are never re-rendered.
6. "Render preview" (like After Effects RAM preview) pre-fills the cache for heavy sections.

## 6. Export pipeline

```
render queue (background thread, own GL context)
  → composite at full resolution, frame by frame
  → read back via PBO (asynchronous, double-buffered)
  → libavcodec encoder (QSV / OpenH264 / SVT-AV1 / VP9)  +  mixed audio (AAC / Opus)
  → MP4 / MOV / WebM on D:
```

The queue reports progress, frames per second and ETA. It can be cancelled, and the UI stays responsive.

## 7. Performance profiles

| Setting | Performance | Balanced (default) | Quality |
|---|---|---|---|
| Preview resolution | 1/4 | 1/2 | Full |
| RAM frame cache | 512 MB | 1 GB | 2 GB |
| Proxies | Always | Above 1080p or heavy codecs | Only when needed |
| Motion blur in preview | Off | Off | On |
| Heavy effects in preview (blur, glow, particles) | Reduced samples | Reduced samples | Full |
| Decode threads | 2 | 4 | 6 |
| Export encoder preset | Fastest | Medium | Slow / high quality |

## 8. Error handling and recovery
- Autosave every 2 minutes (configurable) to `Autosave\` using a SQLite online backup. It doesn't block the UI.
- A "session lock" file is left while the app runs. After a crash, the next start offers to recover the latest autosave.
- Missing media is detected on load, and a Relink dialog searches nearby folders by file name and size.
- Logs go to `D:\MotionForge\Logs`, rotating, with a size limit.
