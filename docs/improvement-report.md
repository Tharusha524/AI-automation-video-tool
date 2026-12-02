# Technical Improvement Report: the 10 limits

_2026-12-02. Before any coding. Licences checked online on this date (sources at the end).
Speeds marked "est." are estimates for the i5-1135G7; every number is measured when the item is built._

Rules applied: offline, optional AI (plugin DLL, models never bundled), commercially usable licences only
(MIT / BSD / Apache-2.0 / LGPL / MPL), no NVIDIA, data on D:. A model whose **weight** licence cannot be
confirmed is not used.

## Summary

| # | Limit | Plan | New model / library | Licence | Difficulty | Priority |
|---|---|---|---|---|---|---|
| 1 | Best moments by meaning | CLIP scores sampled frames against what you ask for, combined with quality | none (existing CLIP) | MIT | Medium | **1** |
| 2 | Faces / people / smiles | YuNet faces; smile = CLIP on the face crop; people = faces + CLIP (YOLOX optional) | YuNet 2023mar (0.2 MB); YOLOX-S optional | MIT; Apache-2.0 | Medium | 4 |
| 3 | Story order | Rule-based roles (establishing, intro, action, reaction, detail, ending) from CLIP + faces + motion | none | – | Medium | 3 |
| 4 | Fast, stable background removal | Person segmentation model + edge refinement + motion-compensated smoothing; U²-Net stays for objects | MediaPipe Selfie Segmentation or PP-HumanSeg | Apache-2.0 | Medium | 5 |
| 5 | Sinhala voice: numbers, mixed English | Text normaliser (numbers, money, dates, time, %, phones); English words read by the same voice through a pronunciation dictionary | CMUdict (data) | BSD-2 | Medium | **2** |
| 6 | Translation quality | Glossary, protected names/numbers, translation memory, user corrections; MADLAD-400-3B only as an option | MADLAD-400-3B (optional) | Apache-2.0 | Medium | 7 |
| 7 | Changing tempo, not 4/4 | Own DSP: onset envelope → tempogram → dynamic-programming beat tracker → bar estimate; editable grid | none | – | Medium | **2** |
| 8 | CPU compositor | OpenGL compositor (Qt), CPU fallback per effect | none (OpenGL 4.6 on Iris Xe) | – | **Hard** | 6 |
| 9 | Speed changes pitch | Time-stretch with pitch kept | Signalsmith Stretch 1.x | MIT | Easy–Medium | **2** |
| 10 | 3D drawn in track order | Depth sort of 2.5D layers (back to front); depth buffer with the GPU compositor | none | – | Easy (sort), Medium (GPU) | **3** |

Not used (licence): Progressive Teacher expression model (weight licence not confirmed), MODNet (non-commercial),
Robust Video Matting (GPL-3), YOLOv5/v8/v11 (AGPL-3), NLLB (CC-BY-NC), Rubber Band (GPL), aubio / BTrack (GPL),
espeak-ng (GPL-3; needed by Kokoro and Piper voices for phonemes, so they are not the default English voice).

---

## 1. Best moments by meaning
1. **Now:** `ClipAnalysis` scores 4 samples/s for sharpness, exposure, colour, steadiness, shot changes; CLIP describes one frame per clip.
2. **Plan:** CLIP ViT-B/32 (existing). Text prompts per wish (e.g. "a person smiling", "a football player celebrating a goal", "a person holding a product"); built-in prompt sets per template category + user's own words.
3. **Version:** openai/clip-vit-base-patch32, quantized ONNX export already on D: (vision 89 MB, text 65 MB).
4. **Licence:** MIT (OpenAI CLIP repository; the Hugging Face card has no licence field, the code + weights release is MIT).
5. **Commercial:** yes, with attribution in THIRD-PARTY-NOTICES.
6. **Size:** 154 MB total. 7. **ONNX:** yes (in use).
8. **CPU (est.):** ~40–60 ms per frame (image encoder); 1 frame/s sampled → ~3 s per minute of video, cached.
9. **RAM (est.):** ~300 MB while running, released after.
10. **Integration:** existing plugin `runModel`; per-sample embeddings stored in the analysis cache.
11. **Pre:** 224×224 centre crop, CLIP normalisation (in place). 12. **Post:** cosine similarity → softmax against "neutral" prompts → relevance 0..1; final = relevance × quality gate (blurry/dark frames can never win).
13. **Difficulty:** medium.
14. **Tests:** videos where the wanted thing appears at a known time (rendered scenes: e.g. a face drawing, a ball, text) → chosen start within ±0.5 s; quality gate test; cache test; speed measured.

## 2. Faces, people, smiles
1. **Now:** none.
2. **Plan:** **YuNet** face detector (boxes + 5 landmarks). Smile/expression score = CLIP on the face crop ("a smiling face" vs "a neutral face"). People: faces + CLIP "people" score; **YOLOX-S** person boxes only if needed (optional).
3. **Version:** face_detection_yunet_2023mar.onnx (OpenCV Zoo); object_detection_yolox_2022nov.onnx (optional).
4. **Licence:** YuNet MIT (Shiqi Yu); YOLOX Apache-2.0 (OpenCV Zoo directory licence; upstream Megvii code Apache-2.0, weights licence stated by secondary sources only → confirm before use).
5. **Commercial:** YuNet yes. YOLOX: only after confirming the weight licence.
6. **Size:** YuNet 0.23 MB; YOLOX-S ~35 MB. 7. **ONNX:** yes (both).
8. **CPU (est.):** YuNet 3–10 ms per 320 px frame; YOLOX-S 60–120 ms at 640 px.
9. **RAM:** YuNet < 20 MB.
10. **Integration:** plugin `runModel` (needs multi-output support → small plugin addition); results cached per sample.
11. **Pre:** resize to the model input, BGR order. 12. **Post:** YuNet anchor-free decoding + NMS (C++ port of the OpenCV Zoo demo), simple IoU tracking between samples.
13. **Difficulty:** medium.
14. **Tests:** reference detections from the OpenCV Zoo Python demo on test images; face-centred crop suggestion test; speed.
- Expression scores are ranking hints only, not a judgement of real feelings.

## 3. Story order
1. **Now:** quality + CLIP similarity order.
2. **Plan:** rule-based planner. Each clip gets a role from CLIP prompts ("a wide shot of a place", "a close-up detail", people/action prompts), faces (size/count), motion (activity) and shot length: establishing → introduction → action → reaction → detail → ending; template categories add their own sequence (fashion, sport, product, event). Importance score decides durations (± beats). User can drag the story order in the wizard.
3–7. No new model. 8. **CPU:** negligible (uses cached analysis).
10. **Integration:** `SmartClips` gets a `planStory()`; wizard shows the planned order.
13. **Difficulty:** medium. 14. **Tests:** labelled synthetic sets (wide/close/people) → expected order; durations sum to the music length.

## 4. Faster, steadier background removal (people)
1. **Now:** U²-Net, ~1 s/frame, slight edge flicker (25 % previous-frame blend).
2. **Plan:** person segmentation model at low resolution + **guided-filter edge refinement** at full resolution + **motion-compensated temporal smoothing** (block motion we already compute) + quality/speed setting. U²-Net stays for products/objects.
3. **Version:** MediaPipe Selfie Segmentation (general 256×256, landscape 144×256) or PP-HumanSeg (OpenCV Zoo, 192×192).
4. **Licence:** both Apache-2.0 (Google model card; OpenCV Zoo directory licence). Use the original Google file, not Qualcomm's re-packaged build (different licence).
5. **Commercial:** yes. 6. **Size:** 0.25–0.5 MB; PP-HumanSeg ~6 MB. 7. **ONNX:** ONNX exports exist (converted from TFLite / Paddle) → conversion verified against the original.
8. **CPU (est.):** 5–20 ms per frame + refinement ~20 ms at 1080p → **~20–40× faster than U²-Net**.
9. **RAM:** < 50 MB.
11. **Pre:** resize, normalise. 12. **Post:** guided filter, temporal smoothing, ProRes 4444 output (existing).
13. **Difficulty:** medium.
14. **Tests:** synthetic person-like shape over moving background (IoU vs truth), flicker metric (frame-to-frame alpha change at edges) vs U²-Net, speed vs U²-Net.
- Person models only cut out people, not objects.

## 5. Sinhala voice: numbers, mixed English
1. **Now:** digits skipped; English letters read letter-by-letter-ish through the Sinhala romaniser.
2. **Plan:** text normaliser before the voice: numbers → Sinhala words (incl. lakhs/millions), decimals, %, currency (Rs., $), dates, times, ordinals; phone numbers read digit by digit in groups. English words: detected by script; pronounced through **CMUdict** (ARPAbet → the voice's Latin letters), so the **same voice** says them (natural switch, Sri Lankan accent). An English-only voice (Kokoro, Apache-2.0) is **not** default because its phonemiser espeak-ng is GPL.
3. **Version:** CMUdict (github.com/cmusphinx/cmudict, 2021+).
4. **Licence:** BSD-2-Clause (keep notice). 5. **Commercial:** yes. 6. **Size:** ~3.5 MB text (could be compressed).
8. **CPU:** microseconds. 13. **Difficulty:** medium (Sinhala number grammar).
14. **Tests:** table of inputs → expected Sinhala text (numbers, money, dates, phones), mixed sentences → romanised ids; spoken length sanity.

## 6. Translation quality
1. **Now:** M2M-100 418M quantized, line by line.
2. **Plan:** pipeline around the model: sentence splitting/merging across subtitle lines, **protected terms** (names, brands, numbers, URLs → placeholders, restored after), user **glossary**, **translation memory** (your corrections are reused), punctuation restore. Optional MADLAD-400-3B for higher quality.
3. **Version:** google/madlad400-3b-mt (optional; int8 ONNX/CT2 conversion needed).
4. **Licence:** Apache-2.0 (model card). 5. **Commercial:** yes.
6. **Size:** ~3 GB int8. 8. **CPU (est.):** 2–6 s per sentence. 9. **RAM (est.):** 4–5 GB → option only, never default.
13. **Difficulty:** medium (pipeline), hard (MADLAD conversion + verification).
14. **Tests:** fixed English↔Sinhala set; numbers/brands preserved exactly; memory reuse; speed/RAM measured for both models.

## 7. Beats with changing tempo, any metre
1. **Now:** one tempo, 4/4 downbeats.
2. **Plan:** own DSP (no GPL libraries): spectral-flux onset envelope → local tempogram (autocorrelation per window) → **dynamic-programming beat tracker** with a tempo that may drift (Ellis-style, local tempo prior) → beat confidence → metre/downbeat estimate from accent pattern (2, 3, 4, 6) → editable grid (move / add / remove beats, tap tempo).
13. **Difficulty:** medium. 8. **CPU (est.):** < 0.5 s per minute of music.
14. **Tests:** synthetic click tracks with tempo ramps, 3/4 waltz, tempo jump; existing beat tests stay green.

## 8. GPU compositor
1. **Now:** QPainter CPU compositor, multi-threaded effects; heaviest style ~16 fps at ½ size.
2. **Plan:** OpenGL 3.3 core compositor through Qt (`QOpenGLContext`, offscreen FBOs): textures for media frames, GPU transforms/blend modes/opacity/masks, shader versions of the common effects (blur, glow, colour, gradient...), texture cache, preview scaling. Effects without a shader fall back to the CPU path. Same output for export (pixel-compared with the CPU compositor).
13. **Difficulty:** hard (largest item). 8. **Speed:** measured, not promised.
14. **Tests:** every blend mode / effect rendered CPU vs GPU (difference threshold); fps benchmark on the heavy templates; fallback when OpenGL is missing.

## 9. Speed without pitch change
1. **Now:** resampling (pitch follows speed).
2. **Plan:** **Signalsmith Stretch** (header-only C++) in the audio mixer for clips with speed ≠ 1 and speed ramps; option "Keep pitch" per clip (default on). Exports use the same path.
3. **Version:** Signalsmith Stretch 1.x. 4. **Licence:** MIT (also used by Qt Multimedia). 5. **Commercial:** yes. 6. **Size:** a few headers.
8. **CPU (est.):** a few % of one core per stereo clip. 13. **Difficulty:** easy–medium (seeking, ramps).
14. **Tests:** 440 Hz tone at 0.5× / 2× stays 440 Hz with the right length; ramps; seek continuity.

## 10. 3D depth order
1. **Now:** 3D layers drawn in track order.
2. **Plan:** 2.5D now: sort 3D layers back-to-front by camera-space depth each frame (painter's algorithm; intersecting planes split order by centre depth). With the GPU compositor: depth buffer for opaque layers, sorted transparent pass.
13. **Difficulty:** easy (sort), medium (GPU).
14. **Tests:** two layers swapping depth over time render in the right order; camera orbit.

---

## Progress
| Item | Status | Measured |
|---|---|---|
| 8. Graphics-card (GPU) preview | ❌ Tried, not used: measured first (logo-depth, 59–69 ms/frame at 960×540): most time is in blur-type effects (glow/shadow ~27 ms, depth of field ~28 ms). An OpenGL 3.3 blur (separable Gaussian shaders, one context per thread, self-test against the CPU) was built and **measured slower** on this Iris Xe (driver reports OpenGL 3.3): 960×540 blur 9.5 ms vs CPU 7.2 ms, 1080p 27.7 vs 13.7 ms, the heavy style 102 vs 69 ms/frame — copying each picture to the GPU and back costs more than the blur saves, and the CPU blur is already multi-threaded and downsampled. It also hung at exit. Kept on the branch `experiment/gpu-blur` for reference. A real gain would need the whole compositor on the GPU (no copies between steps): a large rewrite, left for a later version | GPU vs CPU measurements above |
| 6. Translation quality | ✅ Done (pipeline): protected parts (glossary names / brands, URLs, e-mails, @handles, #hashtags, numbers) replaced by codes the model copies (ZZ1: 9/9 positions survived in a test with the real model) and restored; safety net re-translates a sentence without codes if the model changes one; glossary (Tools → Translation Glossary: fixed translations or "keep"); translation memory with the user's corrections (learned automatically from edited translated subtitles, they win over the model); sentences split over subtitle lines translated together and split back; ending ? / ! kept; re-translating only uses the original subtitles and replaces the older translation. **MADLAD-400-3B not integrated**: Apache-2.0 confirmed, but ~3 GB int8 after a conversion to ONNX that would itself need verifying, 4–5 GB RAM and an estimated 2–6 s per sentence on this laptop; left as a future option | Fake-model tests (protection, glossary, memory, joining, endings); real model: brand and number kept ("Motion Forge 2 විනාඩි…"), a user's correction is reused on the next translation |
| 4. Fast, steady background removal (people) | ✅ Done: PP-HumanSeg 2023mar (Apache-2.0, OpenCV Zoo, 6 MB) at 192×192 + fast guided filter (edges follow the full-size picture) + motion-aware temporal steadying (still areas blend with the last matte, moving parts don't ghost); "People (fast) / Anything (slower)" choice when cutting out a video; U²-Net stays for objects | Mask IoU with OpenCV's reference 0.98 (lena) / 0.92 (basketball); 1080p: 212 ms vs U²-Net 1355 ms (6.4×); 640×480 video: ~110 ms vs ~1300 ms per frame (~12×); edge flicker halved (1.25 vs 2.51). MediaPipe not used: only third-party ONNX conversions exist |
| 2. Faces, people, smiles | ✅ Done: YuNet 2023mar (MIT, 0.23 MB) through a new multi-output plugin call; decoding ported from OpenCV's FaceDetectorYN; faces + main face + smile (CLIP on the face crop: a ranking hint, not a reading of feelings) once per second, cached; wizard option "Prefer shots with people and smiles"; story roles use face size and smiles; face-centred crops when a picture is cut to fit (e.g. landscape in 9:16). Person boxes (YOLOX) not added: faces + CLIP cover the need, and the YOLOX weight licence is only confirmed by secondary sources | Boxes, 5 landmarks and scores match OpenCV's own results (lena, messi5), no face in a landscape; 14–26 ms per 1080p frame (first call ~2 s: model load); smiling moment chosen; crop moves to the face, never past the edge |
| 3. Story order | ✅ Done: wizard option "Story order"; roles (establishing, introduction, action, reaction, detail, ending) from CLIP descriptions (softmax over role prompts) + motion; sequence per template category (events/travel, advertising/social, fashion, sport); best wide shot opens, best ending closes; better shots first within a role; importance 0.75–1.5× sets scene length (whole bars with music); Story Order dialog to drag the order before the video is made | Planner tests (orders, categories, weights); scene lengths and bar rounding; real photo test: a landscape opens the story, text pages become details. CLIP judges real photos well, simple drawn graphics poorly |
| 10. 3D depth order | ✅ Done (2.5D): neighbouring 3D layers are drawn far to near by their distance from the camera every frame; 2D layers, adjustment layers and track-matte pairs keep their place; picking in the monitor uses the same order. (Layers are camera-facing planes, so this order is exact; a depth buffer only becomes useful with the GPU compositor, item 8) | Test: nearer layer in front despite track order, layers swap when one flies past the other, 2D above/below kept, matte pair kept |
| 9. Speed without pitch change | ✅ Done: Signalsmith Stretch (MIT, header-only) in the audio mixer for clips with speed ≠ 1 or speed ramps; "Keep the pitch of the sound" per clip (default on, also for the linked sound); state kept while playing, re-primed on seeks, self-correcting against the clip's source time; reversed clips and "off" keep the tape style | 2× speed stays 440 Hz; half-speed ramp stays 440 Hz; a beep lands within 80 ms, also after a seek; no clicks with 512-sample blocks; 2.5 % of one core per clip |
| 7. Changing tempo, any metre | ✅ Done: tempo curve (6 s windows + Viterbi path; drifts and jumps followed), beat tracking with the local tempo, beats per bar 2/3/4/6 and bar starts from bass accents; Timeline → Beat Grid: beats per bar, start a bar here, move grid to the playhead, add / remove a beat, detect again; corrections saved per music file; scenes follow the bars (3/4 → multiples of 3) | Click tracks: ramp 100→140 BPM (found 103–137, >90 % beats within 50 ms), jump 90→140 (found 90–140), steady 120 (±1.5 BPM), 2/4, 3/4, 4/4 bars found; 3 min analysed in 0.66 s (+ decoding) |
| 5. Sinhala voice: numbers, mixed English | ✅ Done: numbers → Sinhala words (up to billions), decimals, %, money (Rs./රු./$/LKR/USD), dates (ISO and d/m/y), times, ordinals, leading zeros; phone numbers digit by digit in groups (+94 / 0xx); English words pronounced with CMUdict in the voice's letters (same voice, glides like වීඩියෝ); unknown acronyms spelled; sentences no longer split inside "2.5" or after "Rs." | 30+ test cases; every output letter is sayable; voice reads "රු. 2,500" and "Thank you" (were silent). **Number words need a check by a native speaker** |
| 1. Best moments by meaning | ✅ Done: "Look for" box in the Template Wizard (presets + own words, several wishes with commas); CLIP describes 1 frame/s (cached); relevance = CLIP softmax of the wish vs neutral descriptions; quality gate keeps blurry/dark frames out; with Smart order, clips that show the wish come first | Test: picks the sharp text page, not the blurry one; "beach" picks the beach parts. 12 s clip: 9.4 s the first time incl. loading CLIP, cached afterwards |

## Roadmap (one item at a time, each tested and committed)
1. **Item 1** best moments by meaning (existing CLIP, no download)
2. **Item 5** Sinhala numbers + English words (CMUdict download, BSD)
3. **Item 7** beat tracking with changing tempo / metre
4. **Item 9** pitch-preserving speed (Signalsmith Stretch download, MIT)
5. **Item 10** depth sorting (2.5D)
6. **Item 3** story order
7. **Item 2** faces + smiles (YuNet download, MIT)
8. **Item 4** person segmentation (MediaPipe / PP-HumanSeg download, Apache-2.0)
9. **Item 6** translation pipeline (+ MADLAD optional, measured)
10. **Item 8** GPU compositor (+ GPU depth buffer)
Then Phase 10 (installer, clean-PC test, user guide, v1.0.0).

## Sources (checked 2026-12-02)
- YuNet licence (MIT): https://huggingface.co/opencv/face_detection_yunet
- Facial expression (Progressive Teacher), weight licence unclear: https://huggingface.co/opencv/facial_expression_recognition
- MediaPipe Selfie Segmentation model card (Apache-2.0): https://developers.google.com/ml-kit/vision/selfie-segmentation ; Qualcomm build licence differs: https://aihub.qualcomm.com/models/mediapipe_selfie
- PP-HumanSeg (Apache-2.0): https://huggingface.co/opencv/human_segmentation_pphumanseg
- YOLOX (OpenCV Zoo, Apache-2.0): https://huggingface.co/opencv/object_detection_yolox ; upstream: https://github.com/Megvii-BaseDetection/YOLOX/blob/main/LICENSE
- Kokoro-82M (Apache-2.0, espeak-ng GPL dependency): https://huggingface.co/hexgrad/Kokoro-82M
- Signalsmith Stretch (MIT): https://doc.qt.io/QT-6/qtmultimedia-attribution-signalsmith-stretch.html
- MADLAD-400-3B-MT (Apache-2.0): https://huggingface.co/google/madlad400-3b-mt
- CMUdict (BSD-2): https://github.com/cmusphinx/cmudict
