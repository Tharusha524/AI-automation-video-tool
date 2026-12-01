# MotionForge Studio

Offline motion graphics and automated video creation studio for Windows.
C++20 · Qt 6 · FFmpeg (LGPL) · OpenGL · SQLite. No cloud, no accounts, no telemetry.

**Status:** Phase 2 of 10 complete (application foundation). See [docs/development-report.md](docs/development-report.md).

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
| `src/core` | Time (flicks), undo/redo, project model, settings, paths, logging. No GUI. |
| `src/project` | `.mfproj` storage (SQLite), autosave, crash recovery, media relinking |
| `src/media` | FFmpeg probing, thumbnails, background importer |
| `src/app` | Qt Widgets UI |
| `tests` | GoogleTest suite (generates its own media with FFmpeg) |
| `docs` | Architecture, licensing, roadmap, progress report |
