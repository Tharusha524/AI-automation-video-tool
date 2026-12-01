# 05 — Storage Plan

**Rule: nothing writes to C:.** Every path below is configurable in Settings.

## Default folders

| Folder | Purpose | Default limit |
|---|---|---|
| `D:\MotionForge\Projects` | Project files (`.mfproj`) | — |
| `D:\MotionForge\Autosave` | Rolling autosaves (last 10 per project) | Auto-pruned |
| `D:\MotionForge\Cache` | Thumbnails, waveforms, rendered preview frames | **20 GB**, least-recently-used eviction |
| `D:\MotionForge\Proxies` | Low-resolution editing copies | **50 GB**, cleanup tool in Settings |
| `D:\MotionForge\Renders` | Exported videos | — |
| `D:\MotionForge\Models` | Optional AI models | Installed only on request |
| `D:\MotionForge\Logs` | Logs | 50 MB, rotating |
| `D:\tmp` | Build and temporary files | Cleaned by the app on exit |

## Space estimates

| Item | Size |
|---|---|
| Toolchain already installed (VS Build Tools 3.4 GB, Qt 2.0 GB, FFmpeg 0.2 GB, others) | **~6 GB, already present** (nothing new to download for Phase 2) |
| Our build folders (Debug + Release) | 2–5 GB |
| GoogleTest (fetched once) | < 50 MB |
| **Installed app** (Qt DLLs ~45 MB + FFmpeg DLLs ~175 MB + app + presets/templates/fonts) | **~300–400 MB** |
| Optional AI models | 25 MB – 550 MB each (1–2 GB if you install several) |
| Proxies | About 10–20% of the source footage size |
| 1080p export at 10 Mbit/s | ~75 MB per minute |
| 4K export at 40 Mbit/s | ~300 MB per minute |

**Recommended free space on D: for comfortable work:** 100 GB. You currently have 308 GB.
