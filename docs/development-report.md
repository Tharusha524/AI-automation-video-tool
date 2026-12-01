# Development Report

Updated at the end of every phase. A feature is only "Completed" when its tests pass.

_Last updated: 2026-12-01 (end of Phase 2)_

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

## In progress
- None. Phase 2 is complete; waiting for approval to start Phase 3.

## Pending
- Phase 3: timeline, playback, trimming/splitting, waveforms, proxies (see [04-roadmap.md](04-roadmap.md)).

## Known issues / limitations
| Issue | Impact | Plan |
|---|---|---|
| Preview shows a **still frame** only | No playback yet | Phase 3 (by design) |
| Performance profile currently affects only import threads | Preview settings have nothing to act on yet | Phase 3 wires preview resolution and frame cache |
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
| MainWindow integration (create → import → undo → save → reopen; relink; crash recovery; responsiveness) | 4 | ✅ |
| **Total** | **48** | **✅ all pass** (≈15 s) |

Tests generate real media with FFmpeg on first run: H.264/AAC MP4, 29.97 fps, vertical, WAV, MP3, PNG, SVG, a corrupt file and a Sinhala file name.

### Manual verification on the real app
- Home screen → New Project → Import 5 files → thumbnails → select → preview + Inspector ✅
- Close with unsaved changes → Save prompt → saved, backup created, clean exit ✅
- **Force-killed the app** after an autosave → restart → "Recover Unsaved Work?" → all changes restored ✅

## Performance results
| Measurement | Result |
|---|---|
| Import 20 files (video + images) with probe and thumbnails | ~0.45 s |
| Longest UI freeze during that import | **16–33 ms** (limit in test: 100 ms) |
| Project save (small project, on the D: hard disk) | ~0.45–0.6 s incl. backup copy (measured in tests). Fine for now; will move off the UI thread when projects grow (Phase 3+) |
| App memory, idle, demo project open (6 media) | **47 MB** working set, 32 MB private, 13 threads (measured) |

## License verification status
See [02-licensing.md](02-licensing.md). New in Phase 2: GoogleTest (BSD-3, test-only, never shipped). No new runtime dependencies.
