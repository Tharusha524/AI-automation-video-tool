# 01 — Environment Assessment

Measured on the target machine on **2026-12-01**. Every number here comes from a command that was actually run, not from a spec sheet.

## Hardware

| Item | Measured | Verdict |
|---|---|---|
| CPU | Intel Core i5-1135G7 @ 2.40 GHz, 4 cores / 8 threads | OK. Enough for 1080p editing with proxies. |
| RAM | 15.75 GB total, **only ~4.2 GB free** with the usual apps open | ⚠ The app must live within a **~3–4 GB budget** by default. |
| GPU | Intel Iris Xe, shared memory | OK |
| GPU driver | 30.0.101.2079 (**May 2022**, old) | ⚠ Update recommended (free, from Intel). See the Quick Sync notes below. |
| OpenGL | **4.6 Core profile**, GLSL 4.60, max texture 16384 px | ✅ Better than the 3.3 minimum we target |
| OS | Windows 10 Pro 22H2 (10.0.19045), 64-bit | OK |
| C: | NVMe SSD, 118.6 GB, **0 GB free** | ❌ Unusable. Nothing in this project may write to C:. |
| D: | 500 GB, **308 GB free** | ✅ Home for tools, builds, caches, projects and renders |
| E: | 431 GB, 302 GB free | Spare |
| Physical disks | 128 GB NVMe SSD (C:) + 1 TB HDD (D:/E:) | ⚠ D: is a **hard disk**. Random reads are slow, so proxies and sequential caching matter. |

### C: drive is full: what we found (nothing was deleted)

| Size | Item |
|---|---|
| 7.7 GB | `AppData\Local\Google` (Chrome cache/profile) |
| 7.4 GB | `AppData\Local\Programs` |
| 7.0 GB | `AppData\Local\CapCut` |
| 6.3 GB | `C:\hiberfil.sys`. `powercfg /h off` (as Admin) frees it. |
| 1.0 GB | User Temp folder |

Claude Code's temp folder was redirected to `D:\tmp` (`CLAUDE_CODE_TMPDIR`). It takes effect after Claude Code is restarted.
Builds set `TEMP`/`TMP` to `D:\tmp` themselves.

## Development tools (all already installed on D:)

| Tool | Location | Version | Status |
|---|---|---|---|
| MSVC C++ compiler | `D:\devtools\VSBuildTools` | Build Tools 2022, MSVC 14.44.35207 | ✅ Verified (compiled a test program) |
| Windows SDK | Program Files (x86) | 10.0.26100.0 | ✅ |
| CMake + Ninja | Bundled with VS Build Tools | — | ✅ Verified |
| Qt | `D:\devtools\Qt\6.8.3\msvc2022_64` | 6.8.3 (LTS line) | ✅ Verified. Includes Widgets, OpenGL, OpenGLWidgets, Svg, Sql, Concurrent and Test. |
| FFmpeg | `D:\devtools\ffmpeg\ffmpeg-n8.1-latest-win64-lgpl-shared-8.1` | 8.1.3, **LGPL v3, shared DLLs** | ✅ Verified. x264/x265 are excluded. |
| OpenCV | `D:\devtools\opencv-4.14.0` | 4.14.0 (prebuilt `opencv_world`, 76 MB) | Available, optional |
| ONNX Runtime | `D:\devtools\onnxruntime-1.31.1` | 1.31.1 (CPU) | Available, optional |
| whisper.cpp | `D:\devtools\whisper-1.9.5` | 1.9.5 | Available, optional |
| Inno Setup | `D:\devtools\InnoSetup` | — | Available for the installer |
| Git, Python 3.11, winget | — | — | Available |

**End-to-end toolchain test:** a CMake + Ninja + MSVC + Qt 6 program built and ran on this machine. It created an OpenGL 4.6 Core context on Iris Xe.

Qt ships `opengl32sw.dll` (Mesa llvmpipe), which gives a **software OpenGL fallback** if the GPU driver fails.

## Encoder benchmark (1080p30, 10 s of noisy synthetic video, encode only)

| Encoder | Type | Speed | Notes |
|---|---|---|---|
| `libopenh264` | CPU, H.264 | **~90 fps** | Fastest H.264 on this machine *with the current driver* |
| `libsvtav1` preset 10 | CPU, AV1 | ~44 fps | Good "fast AV1" |
| `libvpx-vp9` realtime | CPU, VP9 | ~34 fps | WebM |
| `h264_qsv` (low power) | Quick Sync, H.264 | ~26 fps | **Unusually slow**. Expected 150+ fps. |
| `h264_qsv` | Quick Sync, H.264 | ~21 fps | Same |
| `libsvtav1` preset 8 | CPU, AV1 | ~17 fps | Quality AV1 |
| `hevc_qsv` | Quick Sync, H.265 | ~13 fps | Same |
| `av1_qsv` | — | **Fails** | Expected: 11th-gen chips can *decode* AV1 in hardware but not encode it |
| `h264_mf` | Media Foundation | **Fails** | Not usable with this driver |

**Interpretation:**
- Quick Sync works but is much slower than this chip can manage. The most likely cause is the **2022 graphics driver**, together with heavy memory pressure (0 GB free on C:, so no room for the page file).
- Updating the Intel driver should be re-tested in Phase 7.
- **Decision:** the app will **benchmark the available encoders on first run** and pick the fastest working one, instead of hard-coding Quick Sync.
- Real exports will be limited by *composition rendering* (effects, text, layers), not by the encoder. Expect exports of **10–40 fps at 1080p** for typical motion graphics.
