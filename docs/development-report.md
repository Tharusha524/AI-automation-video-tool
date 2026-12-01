# Development Report

Updated at the end of every phase. A feature is only "Completed" when its tests pass.

_Last updated: 2026-12-02 (end of Phase 6)_

## Completed

### Phase 1: Research & architecture
- Environment assessment, license review, architecture, roadmap, storage plan.

### Phase 2: Application foundation (v0.2.0)
| Feature | Where | Verified by |
|---|---|---|
| Dark professional UI (Fusion + custom theme, dark Windows title bars) | `src/app/Theme.*`, `main.cpp` | Manual run with screenshots |
| Home dashboard (new / open / recent projects) | `src/app/HomePage.*` | Manual run |
| Dockable, resizable panels: Media Library, Preview, Inspector | `src/app/MainWindow.*` | Manual run |
| Named workspace layouts (save / restore / delete / reset); layout also saved inside each project | `MainWindow`, `AppSettings` | `AppSettings.ValuesPersist` + manual |
| Keyboard shortcuts: Ctrl+N/O/S/Shift+S/I/W/Q, Ctrl+Z, Ctrl+Y / Ctrl+Shift+Z, Delete, Ctrl+, | `MainWindow::createActions` | Manual (Ctrl+N, Ctrl+I used in UI test) |
| Undo/redo for every edit (import, remove, relink; batch = one step) | `src/core/UndoStack.*`, `ProjectCommands.*` | 8 unit tests |
| Project file `.mfproj` (SQLite) with crash-safe atomic save | `src/project/ProjectStore.*` | `ProjectStore.*` (6 tests) |
| Automatic backups of the previous version on every save (keeps 5) | `ProjectStore` | `OverwriteMakesBackupsAndPrunes` + manual |
| Version check (refuses files from newer versions), corrupt-file detection | `ProjectStore::load` | `RejectsNewerFormatAndGarbage` |
| Media import: drag and drop, dialog, whole folders; background probing; duplicates skipped | `src/media/MediaImporter.*` | 3 unit tests + 20-file integration test |
| Media probe (FFmpeg): resolution, fps (incl. 29.97), duration, codecs, audio format; PNG/JPG/SVG | `src/media/MediaProbe.*` | 5 tests incl. Sinhala file name |
| Thumbnails: video poster frame, scaled photos, SVG, audio icon; memory + disk cache | `Thumbnailer.*`, `ThumbnailCache.*` | 4 tests |
| Still preview of selected media (decoded off the UI thread) | `src/app/ViewerPanel.*` | Manual |
| Inspector (project settings + technical media details) | `src/app/InspectorPanel.*` | Manual |
| Autosave (every 2 min, only when changed, keeps 10, never overwrites the project) | `src/project/AutosaveManager.*` | 2 tests + manual |
| Crash recovery (lock file per session, PID-reuse safe) | `src/project/SessionGuard.*` | 3 tests + integration test + **real force-kill test** |
| Missing-media detection, auto-relink when a project folder is moved, relink single file, find missing in folder | `ProjectStore`, `MediaRelinker.*` | 3 tests |
| Settings: folders (all default to D:), autosave/backup counts, performance profile, live monitor (CPU, RAM, app memory, GPU/OpenGL, disk) | `SettingsDialog.*`, `SystemMonitor.*` | `AppSettings.*` / `AppPaths.*` tests + manual |
| Logging to `D:\MotionForge\Logs` (rotating, 5 × 5 MB) | `src/core/Logger.*` | Manual |
| Temp files forced to D: (app sets TEMP/TMP to its own folder) | `main.cpp` | Manual |

### Phase 3: Editing foundation (v0.3.0)
| Feature | Where | Verified by |
|---|---|---|
| Timeline model: video and audio tracks, non-overlapping clips, linked video+audio pairs | `src/core/Timeline.*` | 6 edit tests |
| Edits: add (overwrite), move (incl. to another track), trim with media/neighbour limits, ripple trim, split, delete, ripple delete, snapping, lock/hide/mute, add/delete tracks; **all undoable** | `TimelineCommands.*` | 6 ops tests + UI test |
| Removing media also removes its clips (undoable) | `ProjectCommands.cpp` | `RemovingMediaRemovesItsClipsUndoably` |
| Project format 2 (tracks + clips); format-1 projects upgrade automatically | `ProjectStore.cpp` | `TimelineStore.RoundTripAndUpgradeFromFormat1` + real Phase 2 project reopened |
| Frame-accurate video decoder (seek to keyframe, decode to the exact frame; sequential playback never seeks) | `src/media/VideoDecoder.*` | 4 tests with a video whose every frame has a unique colour |
| Audio decoder: any format → 48 kHz stereo float, sample-accurate positioning | `src/media/AudioDecoder.*` | 2 tests (WAV, mono 44.1 kHz MP3) |
| Waveforms (background, cached on disk, square-root display scale) | `src/media/Waveform.*`, `TimelineWidget` | 1 test + manual |
| Proxies: 540p MJPEG, background, cancelable, automatic by profile, manual create/delete; toggle in monitor | `src/media/Proxy.*` | 3 tests (incl. frame-exact proxy) |
| Compositor (tracks stacked bottom→top, aspect fit, hidden tracks, "Media offline" frame) | `src/playback/Compositor.*` | 2 tests |
| Audio mixer (tracks summed, mute, clipping protection) | `src/playback/AudioMixer.*` | 1 test |
| Audio output (miniaudio/WASAPI, lock-free ring buffer) | `src/playback/AudioOutput.*` | ring test + null-device clock test + manual (sound heard) |
| Playback engine: render-ahead thread, frame cache (size from profile), audio master clock, frame dropping, scrub coalescing, stop at end | `src/playback/PlaybackEngine.*` | 6 tests |
| Program monitor (transport, timecode, preview resolution Full/½/¼, proxy toggle, dropped-frame counter) + Source tab | `src/app/MonitorPanel.*` | Manual |
| Timeline UI: ruler, playhead scrubbing, zoom (Ctrl+wheel, +/-, Fit), scrolling, drag from library, move/trim by mouse, context menus | `src/app/TimelineWidget.*`, `TimelinePanel.*` | Manual with real mouse input + integration test |
| Keyboard: Space, S / Ctrl+K, Del, Shift+Del, ←/→, Home/End, N, =/-, Shift+Z | `MainWindow::createActions` | Manual |

### Phase 4: Motion graphics engine (v0.4.0)
| Feature | Where | Verified by |
|---|---|---|
| Keyframes with easing: Linear, Hold, cubic Bezier (Ease In/Out/In-Out, Back overshoot, Expo, custom) | `src/core/Animation.*` | 3 tests (incl. CSS reference value) |
| Animatable properties: anchor, position, scale, rotation, opacity, crop (4 sides), text tracking, shape trim start/end | `Animation.h` (`prop::`) | render tests |
| Keyframes follow the content when a clip is moved or trimmed | `Clip::sourceTime` | `KeyframesStayWithContentWhenMovedOrTrimmed` |
| Layer types: media, text, shape (rectangle with rounded corners, ellipse, polygon, star), solid colour | `LayerContent.*`, `Layers.*` | render tests |
| Parenting (child follows parent's move/scale/rotate) with cycle protection | `timeline_ops::setParent`, `evaluateLayers` | 2 tests |
| Text: any installed font, size, weight, italic, fill, outline, line spacing, alignment, multi-line, tracking | `Layers.cpp` | 3 tests |
| Text animators (in and out): Fade, Slide Up/Down, Pop, Typewriter, Tracking; by character, word or line; forward, backward, from centre, random; duration, stagger, easing | `evaluateTextAnimation`, `drawText` | 2 tests |
| Shape trim paths (draw-on effect) | `trimPath` | 1 test |
| Undo merging: dragging a value = one undo step | `UndoStack` merge | 2 tests |
| Project format 3 (layers, keyframes, parents); older projects still open | `ProjectStore` | round-trip test |
| Inspector for layers (all properties, ◆ keyframe buttons, text/shape/solid editors, animation presets, parent) | `ClipInspector.*` | manual |
| Curve editor (value graph, drag keyframes, Bezier handles, easing presets) | `KeyframeEditor.*` | manual |
| On-canvas handles in the Program monitor: click to select, drag to move, corners to scale, handle to rotate (Shift snaps 15°); respects parents | `MonitorPanel.*`, `MainWindow::onTransformDrag` | integration test + manual |
| Layer menu: Add Text (T), Shapes, Solid Colour; keyframe markers on timeline clips | `MainWindow`, `TimelineWidget` | manual |

### Phase 5: Visual effects (v0.5.0)
| Feature | Where | Verified by |
|---|---|---|
| Clip speed 10 %–1000 % and reverse (video and audio; audio pitch follows speed); split/trim/overwrite/keyframes correct at any speed and direction | `Timeline.*`, `AudioMixer.cpp` | 7 tests (exact frames at 2× and reversed) |
| 15 effects: Gaussian blur, directional blur, sharpen, glow, bloom, light rays, vignette, film grain, noise, RGB split, gradient overlay, drop shadow, colour correction (exposure, contrast, brightness, gamma, saturation, temperature, tint, hue), .cube LUT, wave warp. All parameters keyframeable | `src/effects/*` | golden image per effect + behaviour tests |
| 12 transitions: cross dissolve, dip to black, flash (white), zoom, slide, push, wipe, blur, spin, glitch, light leak, iris; In (from the previous clip or from nothing) and Out | `Transitions.cpp`, `Compositor.cpp` | golden images, start/end checks, compositing test |
| Blend modes (13) | `Compositor.cpp` | pixel test |
| Masks: rectangle/ellipse, add/subtract/intersect, feather, invert, opacity; all keyframeable | `Compositor::buildMask` | pixel tests |
| Track mattes: alpha / luma, normal / inverted (layer above) | `Compositor.cpp` | pixel test |
| Adjustment layers (effects on everything below, maskable) | `Compositor.cpp` | pixel test |
| Layer motion blur (shutter-sampled transform) | `Compositor::renderLayer` | test |
| 2.5D camera: pan, dolly, zoom, depth (Z) on 3D layers, parallax, depth of field | `Layers.cpp` (`evaluateClip`) | test (half size at double depth, parallax, focus blur) |
| Effects & Transitions panel (categories, search, descriptions, double-click/Apply, drag onto a timeline clip) | `EffectsPanel.*` | manual |
| Inspector: Time, Compositing, Transitions, Masks, Effects (enable/reorder/remove, colours, LUT file, choices), Camera | `ClipInspectorFx.cpp` | integration test + manual |
| Timeline: fx badge, transition markers, speed label; Layer → Add Adjustment Layer / Add Camera | `TimelineWidget.cpp`, `MainWindow.cpp` | manual |
| Project format 4 (speed, reverse, look) | `ProjectStore.cpp` | round-trip tests |

### Phase 6: Automatic video generation (v0.6.0)
| Feature | Where | Verified by |
|---|---|---|
| Beat detection: tempo, beat positions and downbeats from any music file (spectral-flux onsets, tempo by autocorrelation, beat tracking by dynamic programming, each beat refined to its attack within 1 ms); cached on disk | `src/media/BeatDetector.*` | 5 tests: 97/120/140 BPM synthetic tracks, beats within ±25 ms (less than 1 frame), downbeats, silence, real MP3 |
| Template format (JSON): inputs, fixed and per-media sections, overlays, keyframes, effects, transitions, motion presets, colour looks; user templates in `D:\MotionForge\Templates` override built-ins | `src/automation/TemplateEngine.*`, [templates.md](templates.md) | load / override / bad-file tests |
| Composition engine: lays out intro → one scene per photo/clip → outro; cuts and entrances snapped to the beat; media fitted (cover / box / contain); long text wrapped onto balanced lines, then shrunk to fit; scales to any canvas (16:9, 9:16, 1:1, 4:5); music on A1 | `generateVideo` | 9 tests (cuts on beats within 1 frame, no-music length, missing inputs, other canvases + text fitting, real rendered frames of every template) |
| Result is an ordinary editable timeline, applied as **one undo step** | `applyGenerated` (`ReplaceTracksCommand`) | test |
| 5 built-in templates: Logo Reveal, Product Ad, Social Media Ad (vertical 9:16), YouTube Intro, Event / Photo Slideshow | `resources/templates/` | every template renders real frames (test) + screenshots |
| 13 one-click motion presets (Ken Burns in/out, pans, pop, slides, rise, fade, spin, float, zoom punch) that write normal keyframes; Inspector → Transform → Motion applies them relative to the layer's own size and place, with a strength setting | `src/core/MotionPresets.*`, `ClipInspector.cpp` | 2 tests |
| **Create Video from Template** wizard (Home page button, File menu, Ctrl+Shift+N): template gallery, form built from the template's inputs (texts, captions, colour pickers, file or library pickers, ordered photo list with drag-to-reorder and drop from Explorer), options (new project or current project, canvas, beat sync, scene length, colour look) | `src/app/TemplateWizard.*` | integration test + screenshots |
| Generation runs with a progress dialog (Cancel) and never blocks the UI: missing files are imported in parallel, music is analysed in the background; then plays from the start | `MainWindow::createFromTemplate` | integration test (import → beats → timeline → undo/redo → regenerate without duplicate imports → missing-file error) |
| Beat markers on music clips (downbeats highlighted) and **snapping to beats**; Timeline → Detect Beats in Music | `TimelineWidget.cpp`, `MainWindow::detectBeatsInTimeline` | integration test |

## In progress
- None. Phase 6 is complete; waiting for approval to start Phase 7 (rendering / export).

## Pending (from the original feature list, not yet built)
| Feature | Planned |
|---|---|
| Clip grouping beyond video+audio links, rubber-band multi-selection | Phase 9 (polish) |
| Free-form (Bezier) masks; masks drawn directly in the monitor | Phase 8 |
| Motion paths, particles | Phase 8, as planned |
| Speed ramps (animated speed); audio time-stretch without pitch change | Later (speed is constant per clip; audio pitch follows speed) |
| 3D layers are drawn in track order, not sorted by depth | By design for now; arrange tracks front-to-back |
| GPU-accelerated effects | Phase 9, only if exports with many heavy effects prove too slow |
| Advanced typography: gradient fill, shadow, glow, 3D look, glitch, text on a path, animatable line spacing | Phase 8, as planned |
| Confirming that text animation renders identically in preview and **export** | Preview and export share one compositor, so they will match by design. The export check happens when export exists (Phase 7). |
| Variable-frame-rate sources: decoding is timestamp-based and works; a "conform to constant rate" option is not built yet | Phase 7 |
| Export | Phase 7 (a minimal exporter may come earlier) |
| Music fade-out at the end of generated videos (no audio volume keyframes yet) | Audio studio (Phase 8) |
| Template gallery previews (thumbnails / animated previews of each template) | Phase 9 (polish) |
| Visual template editor (templates are JSON files for now; format documented in [templates.md](templates.md)) | Later, if needed |
| Beat detection for music with tempo changes (one steady tempo is assumed; downbeats assume 4/4) | Later |
| Hardware decoding | Only if a driver update makes it faster than software |

## Known issues / limitations
| Issue | Impact | Plan |
|---|---|---|
| Compositor is CPU-based | Fine for stacking clips (5 ms/frame); effects will need the GPU | GPU compositor in Phases 4–5 |
| Proxies are created one at a time at low priority | Large 4K batches take a while | By design (keeps the editor responsive) |
| Changing the Cache folder needs a restart | Minor | Stated in Settings |
| `windeployqt` copies `Qt6Network.dll` + tls/network plugins although the app never loads them (verified with `dumpbin`) | ~5 MB of unused files in the build folder | Exclude in the Phase 10 installer |
| One-time ~130 ms UI settle after creating/opening a project (layout and style setup) | Barely noticeable | Revisit in Phase 9 profiling |
| C: drive still full | Not used by the app | Free space when convenient |
| Intel GPU driver from 2022 | Slow Quick Sync | Update before Phase 7 |

## Bugs found and fixed during Phase 2
1. `Time.h` clashed with the system `<time.h>` (Windows file names are case-insensitive). Renamed to `Flicks.h`.
2. When a project folder was moved, relative media paths were resolved against the old location. Fixed; a test covers it.
3. A settings group named `general` collided with Qt's reserved INI `[General]` section. Renamed to `autosave/…` and `backup/…`.
4. First-launch window could be larger than the screen. It now opens maximized and remembers its size.

### Bugs found and fixed during Phase 3
1. A clip cut in two by an overwrite needed a new id for its right piece (two clips can't share an id). Caught by a test.
2. Audio decoder: a stream starting later than the requested time could re-seek forever. Now backs off once.
3. Timeline corner timecode didn't repaint during playback (seen in a real-app screenshot).
4. Waveforms of quiet audio looked flat (linear scale). Switched to a square-root scale.
5. Transport buttons rendered as colour emoji. Replaced with drawn icons.

### Bugs found and fixed during Phase 4
1. Touching a property that had never been set created it with value 0. For Scale, that would make a layer vanish. Caught in code review; regression test added.
2. **Saving a project with any text or shape layer failed** (database column didn't allow empty media ids). Caught by a test.
3. On-canvas dragging treated every mouse move as a new drag (jumpy, many undo steps). Caught by a test.
4. Rotating with the handle was off by 360° (angle wrap-around). Now accumulates small steps, so multi-turn drags work.
5. **Starting playback froze the UI for ~0.3 s** while audio files opened (seen in a real-app test). The audio clock now waits for real audio instead of blocking.
6. Scrolling the Inspector with the mouse wheel changed values under the cursor (seen in a real-app test). The wheel now scrolls unless a field was clicked.
7. Inspector content was cut off (font list too wide), and the curve editor resized itself when its hint text changed. Both fixed.

### Bugs found and fixed during Phase 6
1. Detected beats were ~30 ms early (onset curve peaks before the audible hit). Each beat is now moved to the steepest energy rise nearby (1 ms steps). Errors are now within ±25 ms, less than one frame at 30 fps.
2. Text fitting could end up a few pixels too wide (font sizes are whole numbers, so one shrink step could overshoot). Now re-measured until it fits; long titles are wrapped onto balanced lines before shrinking.
3. The tests used Qt's "offscreen" platform, which has no real fonts on Windows and measures every character as a square. Text layout results were unrealistic. Tests now use the real Windows platform (windows are created but never shown).
4. **Playback did not start after "Create Video"**: the player learned the new length only after a short timer, so seeking and playing right after generation were clamped to 0 s. Found by the screenshot test; the player is now updated immediately (regression check added).
5. Applying a motion preset after an entrance preset (which starts at opacity 0 or scale 0) would have made the layer invisible, because the old first frame was used as the base. The layer's resting values are now remembered when a preset is applied.
6. A Qt macro named `slots` broke a struct member of that name (renamed to `inputs`).

### Bugs found and fixed during Phase 5
1. **Crash in parallel effects:** Qt images share pixel data until written (copy-on-write); writing the same image from 8 threads made them all un-share at once. Found by the golden-image test; every parallel write now un-shares first.
2. Reversed clips showed each frame one frame late. Caught by a frame-exact test.
3. Masks never became fully opaque (254 instead of 255 from rounding), so layers under masks showed through slightly.
4. Out-transitions moved in the opposite direction from the one chosen.
5. Effects ran 2–3× slower than necessary: MSVC's RelWithDebInfo default `/Ob1` blocks inlining. Now `/Ob2`.
6. New panels (Effects, Animation Curves) were missing or badly placed when an older saved layout (in settings or inside a project) was restored, and showed on the home screen.
7. Inspector rows were wider than the panel (cut off). Drop-downs now shrink to fit; transition settings use two lines.

## Test results (2026-12-02)
| Suite | Tests | Result |
|---|---|---|
| Time (flicks, timecode, fps) | 6 | ✅ |
| UndoStack / ProjectCommands / Project | 8 | ✅ |
| ProjectStore | 6 | ✅ |
| SessionGuard / Autosave | 5 | ✅ |
| AppPaths / AppSettings | 6 | ✅ |
| MediaProbe / Thumbnailer / ThumbnailCache / MediaImporter | 13 | ✅ |
| MediaRelinker | 1 | ✅ |
| MainWindow integration (create → import → undo → save → reopen; relink; crash recovery; responsiveness; timeline edit → seek → split → save → reopen) | 5 | ✅ |
| Timeline edits / ops / storage | 11 | ✅ |
| Video & audio decoders, waveform, proxy | 10 | ✅ |
| Compositor, mixer, audio ring, playback engine | 11 | ✅ |
| Easing, keyframes, layer operations, format 3, layer rendering, text, shapes | 15 | ✅ |
| MainWindow layers + on-canvas handles | 1 | ✅ |
| Speed & reverse | 7 | ✅ |
| Effects & transitions (golden images, behaviour, LUT, speed) | 6 | ✅ |
| Compositing (blend, masks, adjustment, matte, transitions, motion blur, camera, speed criterion) | 8 | ✅ |
| MainWindow effects/masks/transitions/camera through the UI | 1 | ✅ |
| Beat detection (FFT, tempos, downbeats, silence, real file + cache) | 5 | ✅ |
| Templates (loading, overrides, beat-cut product ad, no-music, missing inputs, other canvases + text fit, one undo step, every template renders) | 8 | ✅ |
| Motion presets (keyframes, relative to the layer) | 2 | ✅ |
| Wizard → MainWindow full flow (import, beats, timeline, undo, regenerate, errors, < 10 s) | 1 | ✅ |
| Screenshots (opt-in: `MF_SCREENSHOTS=<folder>`) | 1 | skipped by default |
| **Total** | **135 + 1 opt-in** | **✅ all pass** (≈65 s) |

Golden images live in `tests/golden/` (26 files). They were reviewed visually as a contact sheet before being committed. To re-create them after an intended change: run the tests with `MF_UPDATE_GOLDEN=1`, review, commit.

Tests generate real media with FFmpeg on first run: H.264/AAC MP4, 29.97 fps, vertical, WAV, MP3, PNG, SVG, a corrupt file and a Sinhala file name.

### Verification on the real app (Phase 6)
- Started `MotionForge.exe` → Home page shows **Create Video from Template…**; Ctrl+Shift+N opened the wizard with the gallery and the Logo Reveal form ✅
- Screenshot test on the real Windows platform (dark theme): wizard filled in (4 photos, logo, music, headline, captions, offer) → Create → 16.9 s Product Ad, 4 scenes cut at 128 BPM, captions, logo outro, colour-look layer, music on A1 with beat markers; headline rendering at 1.2 s and caption scene at 5 s in the Program monitor ✅
- App closed normally (log: "exited normally") ✅

### Manual verification on the real app (Phase 5)
- Effects panel tabbed next to the Media Library; double-clicked Vignette and RGB Split onto a clip → visible in the monitor, "fx" badge on the clip ✅
- Inspector shows Time, Compositing, Transitions, Masks and the effect stack (On, reorder, remove, keyframeable parameters) ✅
- Searched "dissolve", dragged Cross Dissolve onto the clip → "set as In transition", marker on the clip, picture fading in at 0.32 s ✅

### Manual verification on the real app (Phase 4)
- T → text layer with slide-up animation; played back; dragged it in the monitor ✅
- Layer → Add Shape → Star; ◇ on Rotation; seek to 2 s; rotated with the on-canvas handle → second keyframe created automatically ✅
- Curve editor showed "Rotation (2 keys)"; applied **Back** easing → visible overshoot (98° at 1.4 s, settling at 90°) ✅
- Keyframe diamonds shown on the timeline clip ✅

### Manual verification on the real app (Phase 3)
- Opened the Phase 2 project → upgraded to format 2 automatically ✅
- Dragged a video and an MP3 from the library onto V1/A2 with real mouse input → linked audio created on A1 ✅
- Space → playback with sound, picture in sync, 0 dropped ✅
- Clicked ruler to seek; dragged a clip edge to trim → linked audio trimmed too ✅
- Save, close, reopen → timeline intact ✅

### Manual verification on the real app (Phase 2)
- Home screen → New Project → Import 5 files → thumbnails → select → preview + Inspector ✅
- Close with unsaved changes → Save prompt → saved, backup created, clean exit ✅
- **Force-killed the app** after an autosave → restart → "Recover Unsaved Work?" → all changes restored ✅

## Performance results
| Measurement | Result |
|---|---|
| Import 20 files (video + images) with probe and thumbnails | ~0.45 s |
| Longest UI freeze during that import | **16–33 ms** (limit in test: 100 ms) |
| Project save (small project, on the D: hard disk) | ~0.45–0.6 s incl. backup copy (measured in tests). Fine for now; will move off the UI thread when projects grow (Phase 3+) |
| App memory, idle, demo project open (6 media) | **47 MB** working set, 32 MB private, 13 threads (Phase 2, measured) |
| 1080p H.264 decode + scale to 960×540 (one decoder) | **340–460 fps** (varies with system load) |
| **1080p30 timeline playback at ½ preview** (Phase 3 exit criterion: ≥ 25 fps) | **30 fps shown, 0 dropped**, 5 ms render/frame |
| 25 fps playback, small clip | 25/25 frames shown, 0 dropped |
| 6-layer motion graphics frame at 960×540 (video + image + 2 animated outlined texts + 2 trim-path shapes) | **5–10 ms** (limit 33 ms) |
| Time for `play()` to return (UI responsiveness) | < 1 ms (was ~300 ms before fix 5) |
| Gaussian blur (10 px) / glow, 8 threads | 10 / 11 ms at 960×540 · 13 / 28 ms at 1920×1080 |
| **5 layers + 2 effects at ½ preview** (Phase 5 criterion: responsive) | **18–27 ms per frame** (varies with system load) |
| Beat analysis of 16 s of music | **55–72 ms** (cached afterwards) |
| **Template + assets → editable timeline** (Phase 6 criterion: < 10 s), including import of 4 files and analysis of 40 s of music | **1.26 s** |
| Building the timeline itself (generator only) | a few ms |
| Generated templates rendering at ¼ size | 3–12 ms per frame |

## License verification status
See [02-licensing.md](02-licensing.md). Phase 6 adds no new dependencies (beat detection and the FFT are our own code). New in Phase 2: GoogleTest (BSD-3, test-only, never shipped). New in Phase 3: miniaudio 0.11.21 (public domain / MIT-0, vendored). FFmpeg's native MJPEG encoder (LGPL) is used for proxies.
