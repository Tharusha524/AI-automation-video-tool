# MotionForge Studio

Offline motion graphics and automated video creation studio for Windows.
C++20 · Qt 6 · FFmpeg (LGPL) · OpenGL · SQLite. No cloud, no accounts, no telemetry.

**Status:** Phase 9 of 10 complete, plus the remaining features (speed ramps, audio EQ/compressor, motion paths, pen masks, Save Timeline as Template, AI subtitle translation, Sinhala voice-over, video background removal, smart clip choice: best moments and smart order). Next: the installer (Phase 10). See [docs/development-report.md](docs/development-report.md).

## Build & run

Requirements (already installed on the development PC, all on D:):
- Visual Studio Build Tools 2022 (MSVC, CMake, Ninja): `D:\devtools\VSBuildTools`
- Qt 6.8.3 (msvc2022_64): `D:\devtools\Qt\6.8.3`
- FFmpeg 8.1 LGPL shared build: `D:\devtools\ffmpeg\...`

```bat
scripts\build.bat          :: configure + build (RelWithDebInfo)
scripts\build.bat test     :: build + run the test suite
scripts\build.bat run      :: build + start the app
scripts\build.bat clean    :: full rebuild
```

The app is `build\bin\MotionForge.exe`. It stores everything in `D:\MotionForge`
(projects, autosaves, backups, cache, logs); every folder can be changed in **Edit → Settings**.

## Source layout

| Folder | Contents |
|---|---|
| `src/core` | Time (flicks), undo/redo, project and timeline model, edit operations, settings, paths, logging. No GUI. |
| `src/project` | `.mfproj` storage (SQLite), autosave, crash recovery, media relinking |
| `src/media` | FFmpeg probing, thumbnails, importer, frame-accurate video/audio decoders, waveforms, proxies |
| `src/effects` | Effects and transitions (CPU, multi-threaded), LUT loader |
| `src/playback` | Compositor (layers, masks, mattes, blend modes, transitions, camera), audio mixer, audio output, playback engine |
| `src/ai` | Optional AI plugin (`MotionForgeAI.dll`: Whisper subtitles, background removal); the app runs without it |
| `src/export` | Exporter (same compositor as the preview), encoders and speed test, render queue |
| `src/automation` | Template engine: turns a template + your media into an editable timeline (beat sync, text fitting, colour looks) |
| `resources/templates` | Built-in templates (JSON). Format: [docs/templates.md](docs/templates.md) |
| `third_party` | Vendored libraries (miniaudio) with license texts |
| `src/app` | Qt Widgets UI |
| `tests` | GoogleTest suite (generates its own media with FFmpeg) |
| `docs` | Architecture, licensing, roadmap, progress report |
