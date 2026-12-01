# Development Report

Updated at the end of every phase. A feature is only "Completed" when its tests pass.

_Last updated: 2026-12-01 (end of Phase 3)_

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

## In progress
- None. Phase 3 is complete; waiting for approval to start Phase 4.

## Pending (from the original feature list, not yet built)
| Feature | Planned |
|---|---|
| Clip speed change, reverse playback, cropping | Phase 4 (needs the transform/effect pipeline) |
| Clip grouping beyond video+audio links, multi-clip rubber-band selection | Phase 4 |
| Variable-frame-rate sources: decoding is timestamp-based and works; a "conform to constant rate" option is not built yet | Phase 7 |
| Export | Phase 7 (a minimal exporter may come earlier) |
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

## Test results (2026-12-01)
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
| Compositor, mixer, audio ring, playback engine | 10 | ✅ |
| **Total** | **80** | **✅ all pass** (≈35 s) |

Tests generate real media with FFmpeg on first run: H.264/AAC MP4, 29.97 fps, vertical, WAV, MP3, PNG, SVG, a corrupt file and a Sinhala file name.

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

## License verification status
See [02-licensing.md](02-licensing.md). New in Phase 2: GoogleTest (BSD-3, test-only, never shipped). New in Phase 3: miniaudio 0.11.21 (public domain / MIT-0, vendored). FFmpeg's native MJPEG encoder (LGPL) is used for proxies.
