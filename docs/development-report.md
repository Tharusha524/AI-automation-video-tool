# Development Report

Updated at the end of every phase. A feature is only "Completed" when its tests pass.

_Last updated: 2026-12-02 (Phase 10: release 1.0.0)_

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

### Phase 7: Rendering and export (v0.7.0)
| Feature | Where | Verified by |
|---|---|---|
| Export to real video files from the same compositor as the preview, at full quality (original media, never proxies; 8 motion-blur samples) | `src/export/Exporter.*` | exported frames compared with the preview: **44 dB luma PSNR**, average colour shift < 1 level |
| Formats: MP4 H.264, MP4 H.265/HEVC, MP4 AV1, WebM VP9, MOV ProRes 422 HQ, and **transparent** ProRes 4444 / WebM VP9 (alpha) | `Encoders.*`, `CodecSession.*` | every encoder: file decodes with no errors in FFmpeg, exact frame count, right codecs; alpha checked |
| Encoders: Quick Sync (hardware) and OpenH264, Kvazaar, SVT-AV1, libvpx, ProRes (software). **Automatic choice = fastest working encoder, measured once on this PC** (saved; re-test in Settings) | `benchmarkEncoder`, `encoderOrder` | tests (fastest first; NVIDIA encoder fails cleanly) |
| **Automatic fallback:** if an encoder fails (e.g. a hardware encoder with a bad driver), the export restarts with the next one and says so | `exportVideo` | test (NVIDIA → software, with a warning) |
| Audio mix-down with the playback mixer: AAC (MP4), Opus (WebM), PCM (MOV) | `Exporter.cpp` | audio matches the mix (correlation > 0.95), same length as the video |
| **No broken files:** written as `.part`, renamed only when complete; Cancel or errors delete it; an existing file is replaced only by a complete new one (if it's open in a player, the new file gets a "(2)" name) | `runOnce` | cancel test (no files left, old file untouched) |
| Problems reported before starting: empty timeline, missing folder, folder not writable, not enough disk space (estimate + 50 MB), transparency with a format that can't do it; disk-full and encoder errors during export | `exportProblem` | test |
| BT.709 colour, correctly tagged; MP4/MOV "fast start" (plays while downloading); HEVC tagged `hvc1` (Apple devices) | `CodecSession.cpp` | ffprobe checks |
| Render queue: exports run one at a time in the background with a snapshot of the timeline, so editing continues (later edits don't change a queued export) | `RenderQueue.*` | tests (order, cancel while waiting, snapshot) |
| Export dialog (File → Export Video, **Ctrl+M**): presets (YouTube MP4, 720p for sharing, 4K, HEVC, AV1, WebM, ProRes master, transparent overlays), resolution, quality, encoder with measured speeds, sound, file name; length, frames, estimated size and free space | `src/app/ExportDialog.*` | tests + screenshots + real app |
| Render Queue panel (progress, fps, time left, result, Cancel / Remove / Clear / Open Folder / Play in the default player) and status-bar progress; quitting asks before stopping running exports | `RenderQueuePanel.*`, `MainWindow` | integration test + screenshots |

### Phase 8: Advanced features (v0.8.0)
| Feature | Where | Verified by |
|---|---|---|
| **Audio studio:** clip volume in dB (keyframeable), pan, fade in/out (S-curve) applied in playback and export; gain interpolated every 64 samples (no clicks) | `AudioGain.*`, `AudioMixer.cpp` | mixer tests (−6 dB halves the level, fades, pan, keyframed ramp) |
| Soft-knee safety limiter on the master (transparent below −1 dBFS, never above full scale) | `audio::softLimit` | test |
| Loudness meter (ITU-R BS.1770-4, gated) and **Normalize Loudness (−14 LUFS)**, peak kept ≤ −1 dBFS | `AudioAnalysis.*`, `MainWindow::normalizeLoudness` | reference test (−20 dBFS sine = −20.0 LUFS), app test (result −14 ± 0.5 LUFS) |
| Speech detection and **Duck Music Under Voice** (writes ordinary volume keyframes, one undo step) | `detectSpeech`, `audio::duckClip` | tests (passages found within 0.1 s, −12 dB while speaking, no pumping in short gaps) |
| Inspector Audio section; timeline waveforms drawn at their real volume; fade curves with draggable handles; generated videos fade the music out | `ClipInspector.cpp`, `TimelineWidget.cpp`, `TemplateEngine.cpp` | screenshot + tests |
| **Particles:** stateless, deterministic simulation (gravity, drag, sway, spin); point / line / area / circle emitters; 7 particle shapes; glow (additive); 9 presets (confetti, snow, sparks, embers, bokeh dust, burst, rain, bubbles, twinkling stars) scaled to the canvas; Layer → Add Particles; templates `"kind": "particles"` | `Particles.*`, `Layers.cpp` | physics tests (exact closed-form positions), counts, determinism, save/load, every preset renders; contact sheet reviewed |
| **Advanced text:** gradient fill, text on an arc or wave (keyframeable Path Offset), Scramble (decode) and Glitch (RGB split) animations | `LayerContent.*`, `Layers.cpp` | pixel tests (gradient direction, arc geometry, scramble resolves to the real text, glitch fringes) |
| **Camera moves** for Camera layers (dolly in/out, truck, crane, parallax sweep, rack focus, handheld) and Impact Shake for any layer | `MotionPresets.cpp`, Inspector | tests |
| **Logo Reveal Studio** (Home, File, Ctrl+Shift+L): 8 styles (Light Sweep, Particle Burst, Glitch, Cinematic Depth, Clean & Minimal, Neon Glow, Celebration, Iris Spotlight) with **live animated previews using your own logo**, then an ordinary editable timeline | `LogoRevealStudio.*`, `resources/templates/1x-logo-*.json`, `renderTemplatePreview` | every style shows the logo and animates (16:9 and 9:16); studio → app flow test; style sheet reviewed |
| **Split at Scene Changes** (classic analysis, no AI): cuts a clip into its shots in one undo step | `SceneDetect.*`, `timeline_ops::splitAtTimes` | test (cuts within one frame, motion inside a shot ignored) |
| **Optional AI plugin** `MotionForgeAI.dll` (C interface, loaded at run time; the app never links whisper.cpp / ONNX Runtime) | `src/ai/` | test with the DLL missing; **real app started with the DLL removed** |
| **Subtitles (Whisper, offline):** one text layer per line on a new "Subtitles" track; language auto/chosen; selected clips or the whole mix; Import / Export **.srt** | `AiService`, `generateSubtitles`, `Subtitles.*` | real speech (Windows speech synthesis) transcribed word-perfect; .srt round trip |
| **Remove Background (AI)** for photos (U²-Net): transparent PNG cut-out added to the library | `AiPlugin.cpp` (matte), `removeBackgrounds` | test (subject kept, background removed) |
| **AI Model Manager:** plugin status, supported models with task, size and license; find models in a folder or locate a file; license shown and confirmed before a model is enabled; non-commercial models flagged | `AiDialogs.*` | manual + settings test |

### Phase 9: Testing & optimization (v0.9.0)
| Work | Where | Result |
|---|---|---|
| **One-hour soak test**: real main window, repeated full sessions (template video with photos + music, scrub, play, split, effects, motion presets, undo/redo, export through the queue, logo previews, save, close) | `tests/test_soak.cpp` (`MF_SOAK_MINUTES=60`; a 6-session version runs with every test run) | **543 sessions in 60 min: memory 118 MB → 139 MB, peak 181 MB, flat over the last 15 min** (no unbounded growth). Final code re-run (background saves, fixes): **501 sessions in 60 min, memory 111 → 143 MB, peak 173 MB: PASSED** |
| Leak bisection per operation (diagnostic, `MF_LEAK_HUNT=n`) | `test_soak.cpp` | Growth per operation 0–80 KB (bounded caches); the playback frame cache grows to its limit by design (1 GB in Balanced) and empties on every edit |
| **Real crash tests**: the test runner starts itself as a child and kills it with TerminateProcess (like a crash / power cut) | `tests/test_crash.cpp` | Killed mid-export: no broken video, partial file removed at the next start. Killed mid-save (5 random moments, 600-layer project): the project always opens intact |
| **Crash reports**: minidump + readable stack trace (function names, source lines) in `Logs\crashes`; the next start logs it | `src/core/CrashHandler.*` | Verified with a deliberate crash in a child process |
| **Hang reports**: a watchdog writes every thread's stack if the UI stops responding (30 s in the app) | `CrashHandler.cpp` | Verified with a deliberate freeze; used to find the bugs below |
| Interrupted exports are cleaned up at the next start | `MainWindow::cleanupInterruptedExports` | Real kill test |
| **Autosave in the background** (snapshot on the UI thread, written on a worker) and crash-recovery lock file written by a background thread | `AutosaveManager`, `SessionGuard`, `Project::snapshotForSave` | Autosave call returns in < 100 ms; edits during the save are not mixed in (test) |
| Profiling: big projects, startup, playback, editing while exporting, per-layer render cost | `tests/test_perf.cpp` (`MF_PERF=1`) | Numbers in "Performance results" |
| **Final license audit** of every file a release would ship | [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md), [02-licensing.md](02-licensing.md) | No GPL / non-free code; test-only and unused files identified and excluded; minimal runtime verified (27 files, 173 MB incl. AI plugin) |
| Help → **Licenses and Credits** (notices built into the app) | `MainWindow::onLicenses` | Test |
| Export **range**: whole timeline, selected clips, or custom start/end | `ExportDialog` | Test (exact frames, first frame = range start) |
| **Template gallery thumbnails** (rendered previews with sample media) | `TemplateWizard` | Test: all 12 templates render a thumbnail |

### After Phase 9: the remaining features (v0.9.5)
Built before the release so nothing from the feature list is missing.

| Feature | Where | Verified by |
|---|---|---|
| **Speed ramps**: smooth speed changes inside a clip (slow motion in the middle, slow down, speed up, hero ramp, freeze) with slowest / fastest speed; picture and sound follow; split / trim keep the content | `SpeedRamp.*`, `Clip::sourceTime`, `AudioMixer` | 5 tests (curve, video frames, audio pitch, split/trim, save) |
| **Audio effects** per clip: low cut, bass / mids / treble EQ, one-knob compressor, *Voice Enhance* preset | `AudioMixer::applyEffects` | 2 tests (measured filter responses, continuous across blocks) |
| **Motion paths**: curved movement between position keyframes with even speed; Smooth / Straight path; Orient along path; drag keys and handles on the monitor (Alt pulls out handles) | `MotionPath.*`, `PathEditing.*`, `MonitorPanel` | 5 tests incl. the monitor UI |
| **Pen (Bezier) masks**: draw on the monitor (click = corner, drag = curve, click the first point / Enter = done); edit points and handles; feather, invert, add/subtract | `MaskRef::Shape::Path`, `PathEditing.*`, `Compositor::buildMask` | 2 tests (render, UI pen + undo) |
| **Save Timeline as Template**: the timeline becomes a template in the wizard; texts, pictures, videos, colours and music become inputs; everything else (keyframes, effects, masks, paths, parenting) is kept; scales to other canvas sizes | `TemplateBuilder.*`, `SaveTemplateDialog`, template layer kind `"clip"` | 2 tests (round trip, new inputs, other canvas size, whole app flow) |
| **Translate Subtitles (AI, offline)**: M2M-100, 100 languages (English ↔ Sinhala, Tamil, Hindi...); new subtitle track with the same timing and style, original hidden; one undo step | `TextTokenizers.*` (tokenizer), plugin `generate`, `translateSubtitles` | tokenizer identical to the reference on 11 test sentences; translations identical to the Python reference of the same model; app flow test |
| **Sinhala Voice-over (AI, offline)**: two voices (Roshan, Sanuki), speed 50–200 %, sentence pauses; WAV on a new audio track at the playhead; optional subtitles timed to the voice | `VitsVoice` (romaniser), plugin `synthesize`, `addVoiceOver` | romanisation and letter ids identical to the reference (6 sentences × 2 voices); length matches the original model's reading; app flow test |
| **Remove Background for video (AI)**: every frame of the clip's range is cut out (U²-Net) into a transparent ProRes 4444 .mov; runs in the background (status-bar progress, Cancel); the clip switches to the cut-out in one undo step, animation stays in place | `VideoMatte.*`, `FrameWriter.*`, `MainWindow::removeVideoBackground` | test (subject kept, background transparent, cancel leaves nothing, undo) |
| **Best moments** (no AI): each video is scored 4×/s for sharpness, exposure, colour, steadiness (camera shake, from 3×3 block motion) and shot changes; each template scene takes the best stretch that does not cross a shot change (before: a fixed part, skipping the first 10 %). Cached on disk | `ClipAnalysis.*`, `GeneratorInput::moments` | tests with a video made of blurry / sharp / shaky / dark parts; 1080p: ~0.1 s per second of video |
| **Smart order** (option in the wizard): best shot first, strong shot last, similar shots together, near-duplicates and clearly bad clips left out (only when at least 3 good ones remain) | `SmartClips.*` | tests |
| **CLIP (AI, optional)** understands what clips show: similar shots grouped, duplicates found, picture quality rated; tokenizer identical to the reference, embeddings match the Python reference of the same model | `ClipBpe`, plugin `runModel`, `AiService::clipImageEmbedding` | tests incl. a beach picture vs a page of text |
| **Look for** (CLIP, optional): pick the moments / clips that show what you ask ("people smiling", "a product close-up"...); blurry or dark frames can never win | `applyWish`, `MainWindow::applyLookFor`, wizard | test with a video of beach / blurry text / sharp text parts |
| **Sinhala voice reads numbers and English**: numbers, money, %, dates, times, phone numbers and English words (CMU dictionary, same voice) are turned into sayable words before the voice | `SpeechText.*`, `AiService::speak` | 30+ cases, real voice test |
| **Beats with changing tempo and any metre**: tempo curve instead of one tempo, beats per bar 2/3/4/6 from bass accents, Timeline → Beat Grid corrections (saved per music file) | `BeatDetector.*`, `MainWindow::editBeatGrid` | click-track tests (ramp, jump, 2/4, 3/4, 4/4), app test |
| **Speed changes keep the pitch** (Signalsmith Stretch, MIT): normal-sounding voices at any speed and in speed ramps; "Keep the pitch" checkbox (off = tape style) | `AudioMixer::stretchClip` | pitch, timing, seek and smoothness tests; 2.5 % CPU per clip |
| **3D layers in depth order**: nearer 3D layers are drawn in front whatever the track order | `evaluateLayers` | compositing test |
| **Story order** (CLIP): opening wide shot, people, action, reactions, details, ending; important shots get longer scenes; the order can be changed in a dialog before the video is made | `planStory`, `MainWindow::planClipStory`, `StoryDialog` | planner, scene-length and real-photo tests |
| **Faces and smiles** (YuNet + CLIP, optional): "Prefer shots with people and smiles", story roles from faces, face-centred crops for vertical videos | `AiService::detectFaces`, `applyPeople`, generator | matches OpenCV's YuNet on reference photos; 14–26 ms per 1080p frame |
| **Fast people cut-out for video** (PP-HumanSeg + fast guided filter + steady edges): ~6–12× faster than U²-Net, half the edge flicker; U²-Net still used for objects | `AiService::segmentPeople`, `matteVideo(people)` | reference masks from OpenCV, speed and flicker comparison |
| **Better subtitle translation**: names, brands, links and numbers kept; glossary; memory that learns from your corrections; sentences over several lines translated together | `TranslationPipeline.*`, Tools → Translation Glossary | pipeline tests + real model |
| AI models are unloaded after each task (they take 0.2–2 GB) | plugin `release` | full test run: memory back to ~190 MB after the AI tests (was 3.2 GB) |
| **Saving in the background** (manual save from a snapshot on a worker; the window keeps drawing) | `MainWindow::saveProjectAs` | full suite |
| **U²-Net small** for object cut-outs in videos (2.3× faster, IoU 0.87 with U²-Net); cut-out choice: People (fast) / Anything (fast) / Anything (best edges) | model registry, remove-background menu | speed / agreement test |
| **AI warm-up**: models load while an AI window is open (Template Wizard, Translate, Voice-over, Subtitles), unloaded if cancelled | `AiService::warmUp` | first translation 13.4 s cold → 0.13 s warm |
| **Track sound**: volume, pan, bass / mids / treble for a whole audio track (format 5; older projects open) | `Track`, `AudioMixer::applyTrackMix`, track header menu | volume / pan / EQ / save / undo test |
| **Manage My Templates**: edit a saved template's name, category, description and inputs; delete; editable copy of built-ins | `TemplateManagerDialog`, `saveTemplateDetails` | test |
| **AI pack support**: models next to the app (`ai-models`) or in the Models folder are set up automatically (user choices kept, non-commercial models skipped) | `autoConfigureModels` | test |

### Phase 10: Release (v1.0.0)
| Work | Where | Result |
|---|---|---|
| **Installer** (Inno Setup 6): for all users or just me, any folder (D: works), Start menu / desktop shortcuts, `.mfproj` association, uninstaller that keeps the user's data | `packaging/MotionForge.iss` | 54 MB download, 177 MB / 47 files installed |
| **Release script**: build, stage only the needed files (checked with `dumpbin /dependents`), app-local Microsoft C++ runtime, licences, notices, readme, user guide, installer(s); debug symbols kept apart for crash reports | `scripts/make-release.ps1` | one command |
| **AI Models Pack** (optional installer): the 9 commercially usable models + `AI-MODELS.txt` (source and licence of each) + licence texts (MIT, Apache-2.0, MPL-2.0 with the source location); installs into the program's `ai-models` folder (found from the program's install record); the program sets them up by itself | `packaging/MotionForge-AI-Pack.iss`, `packaging/ai-pack/` | 1.27 GB, installs in ~110 s |
| **Self-test**: `MotionForge.exe --self-test [report]` creates a project, builds a template video, saves, exports 2 s of H.264, plays it back and checks the picture; runs every AI model that is set up; own data folder | `src/app/SelfTest.*` | 17 checks with the AI pack |
| **Clean-environment test**: installed silently, run with only Windows folders on the PATH, no Qt variables, a fresh data folder; every DLL the process loaded was recorded | - | **PASSED** with and without the AI pack; all non-Windows DLLs came from the install folder; normal start: window shown, responsive, 49 MB, clean exit; uninstall removed program, entries, shortcuts and association |
| **User guide** (for end users): Help -> User Guide in the app, `User Guide.html` in the installer | `docs/user-guide.md` | - |
| App icon and Windows version information; release notes; version 1.0.0 | `resources/icons`, `resources/motionforge.rc`, `docs/RELEASE-NOTES.md` | - |

Limits of the clean test: it ran on the development PC with a stripped environment, not on a second PC or a fresh Windows installation (Windows Sandbox is not enabled here). Everything else the program loads is part of Windows 10. The installer is not code-signed (SmartScreen may ask once).

## In progress
- None. Version 1.0.0 is complete.

## Pending (from the original feature list, not yet built)
| Feature | Planned |
|---|---|
| Clip grouping beyond video+audio links, rubber-band multi-selection | Later |
| GPU-accelerated effects | Later, if needed: the heaviest style (Cinematic Depth) previews at 16 fps at ½ size and exports at ~17 fps; everything else is real time |
| Typography still missing: 3D extruded look, animatable line spacing (gradient, glow/shadow via effects, glitch, scramble, arc/wave paths ✅ done) | Later |
| Variable-frame-rate sources: decoding is timestamp-based and exports are always constant frame rate (each output frame is rendered at its exact time) | ✅ handled |
| Editing a saved template's design without a timeline | Details and inputs are editable (Manage My Templates); the design is changed by making a new template from a timeline |
| Hardware decoding | Only if a driver update makes it faster than software |
| Video background removal of objects (not people) | U²-Net small: ~0.3 s per frame at 960×540 (U²-Net ~0.7 s); people: ~0.1–0.2 s |
| MODNet portrait matting | Not used: its original license is non-commercial |
| Depth from photos | Possible later with the same plugin |
| Choosing moments by meaning (e.g. "the moment the person smiles") | Later: best moments are picked by picture quality; CLIP describes whole clips |
| Sinhala number words, dates and times follow common spoken forms | Should be checked by a native speaker; easy to adjust in `SpeechText.cpp` |
| Track compressor / track automation (keyframes) | Later (track volume, pan and EQ are done) |

## Known issues / limitations
| Issue | Impact | Plan |
|---|---|---|
| Compositor is CPU-based | Fine for stacking clips (5 ms/frame); effects will need the GPU | GPU compositor in Phases 4–5 |
| Proxies are created one at a time at low priority | Large 4K batches take a while | By design (keeps the editor responsive) |
| Changing the Cache folder needs a restart | Minor | Stated in Settings |
| `windeployqt` copies `Qt6Network.dll` + tls/network plugins although the app never loads them (verified with `dumpbin`) | ~5 MB of unused files in the build folder | Exclude in the Phase 10 installer |
| Saving (Ctrl+S, and the first save of a new project) still writes on the UI thread | ~0.3–1.3 s on the D: hard disk for big projects (1500 clips: 1.3 s) | Autosave is in the background; manual save could follow if it bothers users |
| C: drive still full | Not used by the app | Free space when convenient |
| Intel GPU driver from 2022 | Quick Sync encodes at 25 fps (software OpenH264: 52 fps), so the automatic choice uses software | Update the driver, then Settings → Performance → "Test Again on Next Export" |
| HEVC files may not play in the Windows 10 "Films & TV" app without Microsoft's HEVC Video Extensions | Only for the HEVC preset (VLC, phones and TVs play them) | Stated in the Export dialog; H.264 is the default |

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

### Bugs found and fixed during Phase 9
1. **The app could freeze for 15+ seconds** (Windows closed it as "not responding" in a test): the crash-recovery lock file was written with a full disk flush on the UI thread at every project change, and autosave saved the whole project on the UI thread. On a busy hard disk one flush took seconds. Found with the soak test and the new hang watchdog. Both now run on background threads.
2. **An Inspector refresh took 83 ms in big projects**, on every playhead move: the "Parent" list was rebuilt from all video clips each time. Now rebuilt only when the timeline changes: **0.3 ms**. This also removed a 0.5–0.8 s pause on the first clip selection. Worst UI pause while editing: 0.83 s → 54 ms; while exporting: 0.9 s → 46 ms.
3. Keyframe buttons and colour swatches re-applied their stylesheet on every playhead move (expensive in Qt); now only when they change.
4. **Playback of heavy scenes showed 3 fps** with 64 frames dropped although frames rendered in 50 ms: the renderer always started on the frame due *now*, which was late by the time it finished. It now renders the frame that will be due, and shows the newest finished frame: **16.5 fps** for the heaviest style (real-time scenes unchanged at 30 fps).
5. A killed export left its `.part` file behind; now removed at the next start.

### Bugs found and fixed during Phase 8
1. Three particle presets (Twinkling Stars, Embers, Sparks) were almost invisible. Found in the contact-sheet review; sizes, density and a 1 px minimum line width fixed.
2. Logo Reveal "Neon Glow" blurred the logo itself (glow too strong) and "Iris Spotlight" rings were invisible, with an orange gradient background. Found in the style-sheet review; tuned.
3. A filled shape with trim does not draw a growing line (only an outline would). Templates use a growing scale for lines instead; trim is used for rings (stroke).

### Bugs found and fixed during Phase 7
1. **Colours of HD video were slightly wrong since Phase 3:** the decoder always converted YUV to RGB with the SD (BT.601) formula, but HD video uses BT.709. Found because exported frames didn't match the preview closely enough. The decoder now uses each file's own colour tags (BT.709 for untagged HD, as players do), and proxies keep the source's colour formula.
2. SVT-AV1 refused the bitrate cap the other encoders use. It now gets a plain target bitrate.
3. Kvazaar (HEVC) only accepts sizes that are multiples of 8 (e.g. not 1080×1350). It now says so clearly, and the automatic fallback uses another encoder.
4. Transparent WebM exports picked the hardware VP9 encoder, which can't keep transparency. Transparent exports now use only encoders that keep the alpha channel.
5. Projects saved before this version showed the new Render Queue panel as an extra column squeezing the timeline (seen in the real app). Old layouts are now detected and the panel becomes a tab next to Animation Curves.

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
| Encoders (available, speed test, order, clean failure) | 1 | ✅ |
| Export (H.264 vs preview + audio + tags, every codec, Quick Sync, fallback, cancel/replace, problems, transparency) | 7 | ✅ |
| Render queue, Export dialog, export through the main window, Ctrl+M, old layouts | 5 | ✅ |
| 1080p export speed (opt-in: `MF_PERF=1`) | 1 | skipped by default |
| Audio studio (mixer, limiter, loudness, speech, ducking, app actions, template fade) | 7 | ✅ |
| Particles, typography, camera moves, particle templates | 9 | ✅ |
| Logo Reveal (every style animates the logo; studio → app) | 2 | ✅ |
| Scene detection, subtitles, AI plugin (missing DLL, real speech, background removal), app flow | 6 | ✅ |
| Screenshots (opt-in: `MF_SCREENSHOTS=<folder>`) | 4 | skipped by default |
| Soak (short version always; 1 hour opt-in) and leak bisection (opt-in) | 1 + 2 opt-in | ✅ |
| Real crash safety (kill during export, kill during save, crash report, hang report) | 4 | ✅ |
| Background autosave, background session writes | 2 | ✅ |
| Export range, gallery thumbnails, licenses in the app | 3 | ✅ |
| Performance profiling (opt-in: `MF_PERF=1`) | 6 | ✅ |
| **Total** | **182 + 13 opt-in** | **✅ all pass** |

Golden images live in `tests/golden/` (26 files). They were reviewed visually as a contact sheet before being committed. To re-create them after an intended change: run the tests with `MF_UPDATE_GOLDEN=1`, review, commit.

Tests generate real media with FFmpeg on first run: H.264/AAC MP4, 29.97 fps, vertical, WAV, MP3, PNG, SVG, a corrupt file and a Sinhala file name.

### Verification on the real app (Phase 9)
- A minimal folder with only the files a release ships (27 files): the app started, opened the demo project and exited normally ✅
- Startup to project open: 0.43 s (measured from the real executable) ✅
- Crash and hang reports written with readable stacks (function names, source lines) ✅

### Verification on the real app (Phase 8)
- `MotionForge.exe` depends only on Qt, FFmpeg and Windows DLLs (checked with `dumpbin /dependents`: no whisper / ONNX Runtime).
- Moved `MotionForgeAI.dll` away → the app started, ran and closed normally ("exited normally" in the log); plugin restored ✅
- Screenshots (real Windows platform, dark theme): Audio Studio (fade curves, ducked waveform, volume keyframes in the curve editor, Inspector Audio section); particle and typography contact sheet; Logo Reveal Studio with live previews; all 8 logo styles at three moments ✅

### Verification on the real app (Phase 7)
- Opened the existing "Phase 2 Demo" project in `MotionForge.exe` → Render Queue placed as a tab (after the layout fix) → Ctrl+M opened the Export dialog with `D:\MotionForge\Renders\Phase 2 Demo.mp4`, 2.6 s, about 2 MB, free space shown → cancelled, app closed normally ✅
- Screenshot test (real Windows platform): generated Product Ad → Export dialog → Render Queue at 30 % ("38.3 fps · 0:09 left", also in the status bar) while the editor stayed usable → done → a frame taken from the finished MP4 by FFmpeg at 5 s matches the preview ✅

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
| Encoder speed alone at 1080p (synthetic frames) | OpenH264 **46–52 fps** · Quick Sync H.264 **25 fps** (2022 driver) |
| **1080p30 export of a generated Product Ad** (16.9 s: photos, Ken Burns, transitions, glow, animated text, colour look, music) | OpenH264: **15.3 s = 33 fps (faster than real time)**, 19 MB · Quick Sync: 19.1 s = 26 fps, 12 MB |
| Compositor alone at 1080p for that video | 45 fps (so rendering, not encoding, sets the export speed) |
| Estimated export time for a 1-minute 1080p video like this | **about 1 minute** |
| Loudness / speech analysis | a few ms per second of audio |
| Particles at 1080p (typical presets, 100–500 particles) | a few ms per frame (preview at ¼: 0.6–17 ms for the logo styles) |
| Whisper Small, 8.6 s of speech | **10.8 s** with the model loaded and the language chosen (~1.25× real time); first run 18–30 s (loading 190 MB from the D: hard disk + language detection). Whisper processes 30 s windows, so short clips cost relatively more |
| U²-Net background removal, 640×480 photo | 1.8 s including model load |
| Logo Reveal Studio previews (8 styles × 18 frames) | a few seconds in the background; the window stays responsive |
| **One-hour soak** (543 full sessions) | memory 118 → 139 MB (peak 181 MB), flat at the end: **no unbounded growth** |
| One-hour soak, final Phase 9 code (501 sessions) | memory 111 → 143 MB (peak 173 MB): **passed** |
| App start → project open (real exe) | **0.43 s** |
| 1500-clip project | open **16 ms**, save 1.3 s (592 KB), timeline paint 19 ms, 7-layer frame at ½ size 4.8 ms |
| Inspector refresh per playhead move (1500-clip project) | 83 ms → **0.3 ms** |
| UI pauses while editing during an 8 s 1080p export | p95 37 ms, worst 46 ms (was 99 / 897 ms) |
| Preview at ½: Product Ad / Particle Burst / Cinematic Depth | 30 / 30 / 16.5 fps (Cinematic Depth renders in ~50 ms; was 3 fps) |

## License verification status
See [02-licensing.md](02-licensing.md). Phase 6 adds no new dependencies (beat detection and the FFT are our own code). Phase 7 uses encoders already inside the LGPL FFmpeg build (OpenH264 BSD-2, Kvazaar BSD-3, SVT-AV1 BSD-3-Clause-Clear, libvpx BSD-3, Opus BSD-3); see the codec patent notes in 02-licensing.md. New in Phase 2: GoogleTest (BSD-3, test-only, never shipped). New in Phase 3: miniaudio 0.11.21 (public domain / MIT-0, vendored). FFmpeg's native MJPEG encoder (LGPL) is used for proxies.
