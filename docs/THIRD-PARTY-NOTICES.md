# Third-party software in MotionForge Studio

MotionForge Studio is built on the free software below. This file is shipped with the application (Phase 10 installer) together with the full license texts listed in the last section.

All libraries are linked **dynamically** (separate DLLs that can be replaced), which is what the LGPL requires. Nothing in MotionForge is GPL-licensed or "non-free".

## Shipped with the application

| Component | Version | License | Files |
|---|---|---|---|
| Qt (Core, Gui, Widgets, Sql, Svg, Concurrent) | 6.8.3 | LGPL-3.0 | `Qt6*.dll`, `platforms/`, `styles/`, `imageformats/`, `iconengines/`, `sqldrivers/qsqlite.dll` |
| SQLite (inside Qt's SQLite driver) | bundled with Qt | Public domain | `sqldrivers/qsqlite.dll` |
| libjpeg (inside Qt's JPEG plugin) | bundled with Qt | IJG license | `imageformats/qjpeg.dll` |
| FFmpeg (libavcodec, libavformat, libavutil, libswscale, libswresample) | 8.1, shared "LGPL" build (BtbN) | **LGPL-3.0** (configured with `--enable-version3`, without `--enable-gpl` or `--enable-nonfree`) | `av*.dll`, `sw*.dll` |
| miniaudio | 0.11.21 | Public domain (Unlicense) or MIT-0 | compiled into `MotionForge.exe` |
| Signalsmith Stretch + Signalsmith Linear | 1.3.2 (88061fd) + 7bb1c8f | MIT, © Geraint Luff / Signalsmith Audio Ltd. | compiled into `MotionForge.exe` (header-only, `third_party/signalsmith`) |
| CMU Pronouncing Dictionary (cmudict) | github.com/cmusphinx/cmudict, 2025 snapshot | BSD-2-Clause, © 1993-2015 Carnegie Mellon University | built into `MotionForge.exe` (`:/tts/cmudict.dict`, licence `:/tts/CMUDICT-LICENSE.txt`) |

### Libraries compiled into the FFmpeg DLLs
From the FFmpeg build configuration (`ffmpeg -buildconf`). All are compatible with LGPL-3.0; x264, x265, xvid, fdk-aac and other GPL / non-free libraries are **disabled** in this build.

| Library | License | | Library | License |
|---|---|---|---|---|
| OpenH264 | BSD-2-Clause | | libdav1d | BSD-2-Clause |
| Kvazaar (HEVC) | BSD-3-Clause | | libaom | BSD-2-Clause + AOM patent license |
| SVT-AV1 | BSD-3-Clause-Clear | | rav1e | BSD-2-Clause |
| libvpx (VP8/VP9) | BSD-3-Clause | | VVenC | BSD-3-Clause-Clear |
| libopus | BSD-3-Clause | | libvorbis / libtheora | BSD-3-Clause |
| LAME (MP3) | LGPL-2.0+ | | TwoLAME | LGPL-2.1+ |
| opencore-amr | Apache-2.0 | | libsoxr | LGPL-2.1+ |
| libwebp | BSD-3-Clause | | libjxl | BSD-3-Clause |
| OpenJPEG | BSD-2-Clause | | zimg | WTFPL |
| FreeType | FreeType License | | HarfBuzz | MIT |
| FriBidi | LGPL-2.1+ | | fontconfig | MIT-style |
| libass | ISC | | libxml2 | MIT |
| zlib | zlib | | liblzma | Public domain / 0BSD |
| GMP | LGPL-3.0 | | librsvg | LGPL-2.1+ |
| libbluray | LGPL-2.1+ | | libplacebo | LGPL-2.1+ |
| shaderc | Apache-2.0 | | Little CMS (lcms2) | MIT |
| libssh | LGPL-2.1 | | SRT | MPL-2.0 |
| ZeroMQ | MPL-2.0 | | librist | BSD-2-Clause |
| libopenmpt | BSD-3-Clause | | Game Music Emu | LGPL-2.1+ |
| Chromaprint | LGPL-2.1+ | | libvmaf | BSD-2-Clause-Patent |
| SDL2 | zlib | | OpenAL Soft | LGPL-2.0+ |
| oneVPL (Quick Sync) | MIT | | AMF headers / nv-codec-headers | MIT |
| aribb24 | LGPL-3.0 | | aribcaption | MIT |
| snappy | BSD-3-Clause | | uavs3d / OpenAPV | BSD-3-Clause |
| LV2 | ISC | | LCEVC decoder | BSD-3-Clause-Clear |

Licenses as published by each project. 🔎 Phase 10: copy each library's license text from the FFmpeg build's source packages into the installer's `licenses/` folder.

## Optional AI plugin (`MotionForgeAI.dll` and its DLLs)

| Component | Version | License | Files |
|---|---|---|---|
| whisper.cpp + ggml | 1.9.5 | MIT | `whisper.dll`, `ggml*.dll` |
| llama.cpp + ggml | 1.1.0 | MIT | built into `MotionForgeAI.dll` |
| ONNX Runtime | 1.31.1 | MIT (+ its `ThirdPartyNotices.txt`) | `onnxruntime*.dll` |

**AI models are not part of MotionForge** and are never bundled. Users point the AI Model Manager to model files they have; each model's license is shown before it is enabled:

| Model | License | Commercial use |
|---|---|---|
| Whisper Small / Large Turbo | MIT (OpenAI) | ✅ |
| Qwen3.5 4B (Q4_K_M GGUF, the editing brain) | Apache-2.0 (Qwen team, Alibaba Cloud) | ✅ |
| U²-Net | Apache-2.0 | ✅ |
| M2M-100 418M (translation, ONNX export) | MIT (Meta) | ✅ |
| CLIP ViT-B/32 (quantized ONNX export) | MIT (OpenAI) | ✅ |
| YuNet face detector (face_detection_yunet_2023mar.onnx, OpenCV Zoo) | MIT (Shiqi Yu) | ✅ |
| LivePortrait (appearance, motion, warping, stitching and landmark models; ONNX export from FasterLivePortrait) | MIT (KwaiVGI) | ✅ |
| Depth Anything V2 Small (ONNX export, onnx-community) | Apache-2.0 (the Base / Large / Giant versions are CC-BY-NC-4.0 and not supported) | ✅ |
| PP-HumanSeg (human_segmentation_pphumanseg_2023mar.onnx, OpenCV Zoo, from PaddleHub) | Apache-2.0 (PaddlePaddle Authors) | ✅ |
| SinhalaVITS voices Roshan / Sanuki (Dialog / University of Moratuwa) | MPL-2.0 | ✅ (unmodified model files; MPL source-file terms apply only if they are changed) |
| Whisper Sinhala fine-tune | Unknown | ⚠ personal use only (flagged in the app) |
| MODNet | Original project: CC BY-NC-SA | ❌ not supported by MotionForge |
| InsightFace models (used by the original LivePortrait to find faces) | Non-commercial | ❌ not used: MotionForge finds the face with YuNet instead |

The LivePortrait warping model is used in a converted form: its TensorRT-only `GridSample3D` operator was replaced by the standard ONNX `GridSample` (opset 20), so it runs on ONNX Runtime's CPU. The weights are unchanged.

## Used only to build or test (not shipped)

| Component | License |
|---|---|
| GoogleTest 1.15.2 | BSD-3-Clause |
| Qt Test (`Qt6Test.dll`) | LGPL-3.0 |
| `ffmpeg.exe` / `ffprobe.exe` (test media and checks) | LGPL-3.0 |
| Windows speech synthesis (System.Speech) | Part of Windows |
| MSVC, CMake, Ninja, windeployqt | Tools |

## Not shipped (found in the build folder, removed from the release)
`mf_tests.exe`, `Qt6Test.dll`, `Qt6Network.dll`, `Qt6OpenGL.dll` and the `tls/`, `networkinformation/`, `generic/` plugins (the app never uses the network), the PostgreSQL / ODBC / Mimer SQL drivers, `parakeet.dll`, `dxcompiler.dll` / `dxil.dll`, `opengl32sw.dll`. A minimal folder without them was verified: the app starts, opens a project and exits normally (27 files, 173 MB including the optional AI plugin).

## Codec patents
Software licenses and codec patents are separate matters. H.264 and HEVC are patent-licensed formats; see [02-licensing.md](02-licensing.md) (codec patents) for MotionForge's approach. VP9, AV1 and Opus are royalty-free.

## License texts to include in the installer
LGPL-3.0 (Qt, FFmpeg), GPL-3.0 (referenced by the LGPL-3.0), the FFmpeg build's `LICENSE.txt`, MIT (whisper.cpp, llama.cpp, ggml, ONNX Runtime + `ThirdPartyNotices.txt`), miniaudio's `LICENSE.txt`, the CMUdict licence (`resources/tts/CMUDICT-LICENSE.txt`), the Signalsmith licences (`third_party/signalsmith/LICENSE-*.txt`), and the short BSD / ISC / zlib / Apache-2.0 / MPL-2.0 texts for the libraries above. A note in the About dialog points to this file and to where the Qt and FFmpeg source code can be obtained.

*This is an engineering license review, not legal advice.*
