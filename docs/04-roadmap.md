# 04 — Development Roadmap

Each phase ends with a **build, tests and a demo you can run**. A phase is only marked done when its exit tests pass.

| Phase | Goal | Exit criteria (must be true to finish the phase) |
|---|---|---|
| **1. Research & architecture** ✅ | Assess the machine, review licenses, design the architecture | These documents exist. Toolchain verified with a test build. |
| **2. Foundation** ✅ | App shell: dark UI, dockable panels, saved layouts, settings (paths default to D:), project create/open/save (SQLite), media import (drag and drop, probe, thumbnails), autosave and crash recovery, logging | Create, save, close, reopen and crash-recover a project, with tests. Import 20 files without the UI freezing. |
| **3. Editing foundation** ✅ | Timeline (tracks, clips, trim, split, ripple, snapping, zoom), FFmpeg decoding (software: measured faster than hardware on this PC, see D17), preview monitor, playback with audio, undo/redo, waveforms, proxies | Frame-accurate seek test. 1080p H.264 plays at ≥ 25 fps at 1/2 preview resolution. Undo/redo tests. |
| **4. Motion graphics engine** ✅ | Layers, transforms, anchor points, parenting, keyframes, Bezier easing, curve editor, text layers with per-character/word animation, shapes and paths | Keyframe interpolation tests. Text animation presets render identically in preview and export. |
| **5. Visual effects** ✅ | Shader effects (blur, glow, vignette, grain, chromatic aberration, color correction, LUT…), transitions, masks, blend modes, 2.5D camera and parallax | Golden-image tests per effect. Preview stays responsive with 5 layers plus 2 effects at 1/2 resolution. |
| **6. Automatic generation** ✅ | Template format, composition engine, auto-arrange and durations, beat detection and beat sync, intro/outro, first templates (logo reveal, product ad, social ad, YouTube intro, event slideshow), creation wizard | Template plus assets produces an editable timeline in < 10 s (**1.3 s measured**). Beat sync within ±1 frame on a test track (**cuts within 1 frame of detected beats; beats within ±25 ms of the true ones**). |
| **7. Rendering** ✅ | Render queue, encoder benchmark and selection, Quick Sync / OpenH264 / Kvazaar / SVT-AV1 / VP9 / ProRes (+ transparent), audio mix-down, progress/ETA/cancel, error reporting | Exports play in standard players (**every encoder: FFmpeg decodes with no errors, exact frame counts**). Cancel leaves no corrupt files (**tested**). Hardware and software paths both tested (**Quick Sync H.264/HEVC + all software encoders**). |
| **8. Advanced** ✅ | Logo Reveal Studio, particles, advanced typography (text-on-path, glitch, gradient, stroke), more camera moves, optional AI (subtitles, scene detection, background removal) through the Model Manager | Each feature has tests and at least one preset. AI is fully optional: the app runs with the AI DLL removed. (**Done: every feature tested; presets for particles (9), camera moves (8), text animations, logo reveals (8); app verified with the AI DLL removed.**) |
| **9. Testing & optimization** ✅ | Memory tests, long-session tests, performance profiling, crash recovery tests, final license audit | No unbounded memory growth over a 1-hour session. License audit complete. (**Done: 1-hour soak flat at ~140 MB; audit and notices complete; 5 real bugs found and fixed.**) |
| **10. Release** ✅ | Inno Setup installer (D: install supported), offline test on a clean profile, user guide | Clean install, uninstall and offline run all pass. (**Done: 54 MB installer + 1.27 GB optional AI models pack; installed and run with only Windows on the PATH and a fresh data folder: self-test passed including all 9 AI models, no DLL loaded from outside Windows / the install folder; uninstall leaves nothing but the user's data.**) |

## Order of value
Phases 2 → 3 → 4 → 7 (basic export) give you a **usable editor that exports real videos** early.
Rendering is listed as Phase 7, but a **minimal exporter is pulled forward into Phase 3/4** so every later feature can be checked in a real exported file.

## What is realistic on this hardware

| Feature | Realistic? | Compromise |
|---|---|---|
| 1080p editing, 3–6 layers, light effects | ✅ Smooth at 1/2 preview resolution | Full resolution may drop frames |
| Heavy effects (big blur, glow, particles, motion blur) in real time | ⚠ Partly | Use "Render preview" (RAM cache), or reduced quality while scrubbing |
| 1080p export of motion graphics | ✅ | ~10–40 fps, so a 1-minute video takes about 1–3 minutes |
| 4K export | ⚠ | Works, but slowly (roughly 4× the 1080p time). Never real-time. |
| Editing 4K source footage | ⚠ | Needs proxies (generated in the background) |
| Real-time 4K preview | ❌ | Not on Iris Xe. Proxies only. |
| AV1 hardware encode | ❌ | Not supported by 11th-gen. Software SVT-AV1 instead. |
| Speech-to-text (whisper-small) | ✅ | Roughly real time on the CPU. large-turbo is several times slower. |
| Background removal, still images | ✅ | — |
| Background removal, video | ⚠ | Slow per frame. Background job, preview at low resolution. |
| True 3D / game-engine scenes | ❌ (by design) | 2.5D layered camera instead |
