# 02 — Dependency License Review

Goal: everything is free, and a **closed-source commercial release** remains possible.
Status values: ✅ verified from the license file on disk · 🔎 based on the upstream project's published license, re-check before release · ⚠ action needed.

## Core dependencies

| Component | License | How we use it | Status |
|---|---|---|---|
| Qt 6.8.3 (Core, Gui, Widgets, Svg, Sql, Concurrent) | LGPL v3 | **Dynamic linking only** (DLLs next to the exe) | ✅ Phase 9 audit: only LGPL modules are used (checked with `dumpbin /dependents`); no GPL-only modules |
| FFmpeg 8.1 (BtbN `lgpl-shared` build) | **LGPL v3** (`--enable-version3`), x264/x265 excluded | Dynamic linking (`avcodec-*.dll`, etc.) | ✅ Checked with `ffmpeg -L` and the build configuration |
| SQLite (bundled with Qt Sql) | Public domain | Project files | ✅ |
| Effects, transitions, LUT loader | Our own code (no third-party code) | Phase 5 | ✅ |
| OpenGL | Industry API (no license) | Rendering | ✅ |
| Mesa llvmpipe (`opengl32sw.dll`) | MIT | Not needed: the compositor renders on the CPU (D27); not shipped | ✅ |
| GoogleTest | BSD-3-Clause | Tests only, never shipped | ✅ |
| miniaudio 0.11.21 | Public domain / MIT-0 (license text in `third_party/miniaudio/LICENSE.txt`) | Audio playback (vendored, compiled in) | ✅ License text checked; SHA-256 recorded in `third_party/README.md` |
| FFT for beat detection | Our own code (no third-party FFT was needed) | Phase 6 | ✅ |

### Phase 9 audit result
- Every file the release would ship was inventoried; the full list with licenses is in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
- No GPL or non-free code: FFmpeg is an LGPL-3.0 build without `--enable-gpl` / `--enable-nonfree`; Qt modules are LGPL; everything else is MIT / BSD / Apache / public domain / LGPL.
- Test-only and unused files found in the build folder (test runner, Qt Test, Qt Network + TLS plugins, extra SQL drivers, `parakeet.dll`, DirectX shader compiler, software OpenGL) are excluded from the release; the app was verified to run from a folder without them.
- Remaining for the installer (Phase 10): include the license texts (`licenses/` folder, About → Licenses) and the whisper.cpp MIT text.

### Rules for LGPL components (Qt and FFmpeg)
1. Link **dynamically only**. Never statically link Qt or FFmpeg into our exe.
2. Ship the license texts and say which versions are used (an "About → Licenses" screen plus a `licenses/` folder).
3. Let users replace the DLLs with their own builds. Don't block DLL replacement with signature checks on those DLLs.
4. Don't modify Qt or FFmpeg source. If we ever do, we must publish those changes.
5. **Use only LGPL Qt modules.** Avoid the GPL-only ones (for example Qt Charts, Qt Quick 3D, Qt Data Visualization, Qt Virtual Keyboard).

## Optional components

| Component | License | Status |
|---|---|---|
| OpenCV 4.14 | Apache 2.0 | ✅ License file present. Use only if needed (scene detection, tracking). Don't use its bundled video I/O, since FFmpeg already covers it. |
| ONNX Runtime 1.31.1 | MIT | ✅ License file checked. Used only inside the optional `MotionForgeAI.dll`; ship its `ThirdPartyNotices.txt` with the plugin. |
| whisper.cpp 1.9.5 + ggml | MIT | ✅ Used only inside the optional plugin. The prebuilt folder has no LICENSE file: add the MIT text to the installer (Phase 10). |
| llama.cpp 1.1.0 + ggml | MIT | ✅ Built statically into the optional plugin `MotionForgeAI.dll` (CPU only, no download or network code). Add its MIT text to the installer. |
| Windows speech synthesis (System.Speech) | Part of Windows | Used only by the test suite to create a spoken test clip; not shipped. |
| Inno Setup | Free, own permissive license | 🔎 |

## AI models found in `D:\devtools\models`

| Model | Use | License | Status |
|---|---|---|---|
| whisper-small / large-turbo | Subtitles | MIT (OpenAI Whisper) | 🔎 |
| qwen3.5-4b (Qwen3.5-4B-Q4_K_M.gguf, ggml-org) | Editing brain | Apache 2.0 (Qwen; LICENSE file next to the model) | ✅ |
| whisper-sinhala | Sinhala subtitles | **Unknown** (community fine-tune) | ⚠ Find the source before shipping it |
| u2net | Background removal | Apache 2.0 | 🔎 |
| modnet | Portrait matting | README says Apache 2.0, but the **original MODNet project was released as non-commercial (CC BY-NC-SA)** | ⚠ Treat as **non-commercial** until verified. Don't bundle it. |
| depth-anything-v2-small | Moving backgrounds for Animate a picture; camera-like background blur | Apache 2.0 (only the *small* variant; Base/Large/Giant are CC-BY-NC-4.0) | ✅ LICENSE file next to the model (from the upstream repo) |
| clip (quantized) | Smart clip selection | MIT | 🔎 |
| liveportrait (FasterLivePortrait ONNX export) | Animate a face in a picture | MIT (KwaiVGI LivePortrait; LICENSE file next to the models) | ✅ The InsightFace face models it normally uses are **non-commercial**: not downloaded, YuNet (MIT) is used instead. The Animals version (X-Pose) is not used (licence not checked). |
| vittrack | Object tracking | Apache 2.0 | ✅ License file present |
| m2m100 | Translation | MIT | 🔎 |
| voice-si-roshan / sanuki | Sinhala TTS | MPL-2.0 | ✅ From `voice.json` (MPL-2.0 is fine as a separate file) |

**Policy:** models are **never bundled in the installer**. The Model Manager installs them on request and shows each model's license before install.

## Codec patents (separate from software licenses)

| Format | Patent situation | Our approach |
|---|---|---|
| H.264 | Patented, licensed through a patent pool | Both encoders are available. **Phase 7 measurement:** OpenH264 (software, 52 fps at 1080p) is twice as fast as Quick Sync (25 fps) with the current driver, so the automatic choice picks OpenH264. Note: the OpenH264 inside this FFmpeg build is compiled from source, so Cisco's royalty coverage, which applies only to Cisco's own binary, does **not** apply. Fine for personal and small-scale use. **Before a wide commercial release:** either load Cisco's official `openh264.dll`, or make Quick Sync the default (a one-line change in `knownEncoders()` / the benchmark ranking). |
| H.265 / HEVC | Several patent pools, messy | Optional, never the default. Quick Sync (hardware) or Kvazaar (software, BSD-3-Clause). |
| VP9, AV1 (WebM/MP4) | Royalty-free | Fully supported (SVT-AV1 and libvpx are BSD) |
| AAC | Patented, but encoders are widely licensed | Use FFmpeg's native `aac`. Opus (royalty-free) for WebM. |

*This is an engineering review, not legal advice. Before a commercial launch, re-verify each 🔎 item against the exact version you ship.*
