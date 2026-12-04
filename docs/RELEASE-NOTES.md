# MotionForge Studio 1.1.0 — Release Notes

**Offline motion graphics and automatic video creation for Windows 10/11 (64-bit).**
No account, no cloud, no tracking. Runs on an ordinary laptop (tested on an Intel Core i5-1135G7 with 16 GB RAM and Intel Iris Xe graphics).

## Downloads

| File | Size | What it is |
|---|---|---|
| `MotionForge-Studio-1.1.0-Setup.exe` | ~55 MB | The program (installs ~180 MB). Install for all users or just for you. |
| `MotionForge-AI-Models-Pack-1.1.0-Setup.exe` | ~1.4 GB | Optional AI models (subtitles, translation, Sinhala voices, background removal, smart clip choice, faces). Installs next to the program; it finds them by itself. |
| `MotionForge-AI-Brain-Pack-1.1.0-Setup.exe` + `-1.bin`, `-2.bin` | ~3 GB | Optional: the editing brain (Qwen3.5 4B). Download all its files into the same folder, then run the setup. |
| `MotionForge-AI-Extra-Pack-1.1.0-Setup.exe` | ~1.2 GB | Optional: animate a picture (LivePortrait, Depth Anything) and better subtitles for other languages and accents (Whisper Large Turbo). |

## New in 1.1.0

- **Auto Edit**: one click makes the whole video from your clips. Optional instructions in your own words are followed from the first cut. Watch it edit step by step, speech-aware cuts and captions, talking videos by sentences, a *Change it* panel, typed wishes and the look by asking.
- **The editing brain** (AI Brain Pack): understands what is said, plans the story of the clips, chooses the style and the look, and understands wishes in any words or language.
- **Animate a picture** (AI Extra Pack): a face in a photo turns its head, blinks and talks along with a voice, and the background moves gently in 3D. Drawn characters work when you mark the face; pictures without a face get a moving background. Without a voice the face moves in a short repeating loop, about 3× faster for a 6 s clip (much more for long clips).
- **Subtitles**: the language is found first, and the right Whisper model is chosen for it.

## Highlights

- **Auto Edit (one click)**: give your clips (and music) and MotionForge edits the whole video: it chooses the style from what the clips show, keeps the best moments, leaves out bad shots and duplicates, puts them in story order, cuts on the beat and adds transitions and a colour look. No made-up texts; everything stays editable. **Watch it edit**: each clip check, every choice and every edit step (clips, transitions, titles, colour) is shown live on the timeline with a moving cursor; speed 1×/2×/4× or Skip. **Speech-aware**: with the Whisper model, voices are kept, cuts fall only in the pauses between sentences (never inside a word), captions are added and the music is lowered while people speak. **The right language**: the language is found first; clear English uses the quick Whisper Small, other languages and accents use Whisper Large Turbo (accented English that came out garbled is now heard correctly). **The editing brain** (optional, offline, Qwen3.5 4B): it understands what is said and rates each sentence by meaning, so Auto Edit leaves out what says nothing and keeps the sentences that matter most; the exact cuts stay rule-based (always in the pauses). It also chooses the style and the look of a new edit from what the clips show and what is said (colour look, glow / dark edges / grain, fitting particles, slow zoom) and says why. **The story, by the brain**: it puts the clips in the order that tells the story best (opening, people, action, reactions, details, a warm ending), shows the key clips longer and leaves out clips that add nothing. **Talking videos**: an interview or vlog is edited by its sentences: filler and repeats left out, Short (~30 s) / Medium (~60 s) / Full length, original order, cuts in the real pauses, captions all the way through. Captions on vertical videos sit higher (about 70 % of the height), clear of the TikTok/Reels buttons. **Follows the person**: when landscape clips go into a vertical video, the frame follows the main face like a camera operator (still while the person stays near the middle, a smooth move when they move; never past the edge). Big phone and drone clips (4K, HEVC) are checked about 5× faster (only their keyframes are decoded). **Change it**: after Auto Edit, a panel changes the video with one click: shorter / longer, captions bigger / smaller / higher / lower / on-off, music quieter / louder / change / off, another style; each change (and the whole Auto Edit) is one undo step. **Instructions before it starts** (optional): tell Auto Edit how to edit in your own words ("30 seconds, vertical, start with the gym part, yellow captions, blur the background"); the first video already follows them, and it lists what it understood. **Tell it what to change**: type wishes such as "make it 30 seconds and the captions yellow", "remove sentence 3", "start with the part about the gym", "make it vertical for TikTok"; it answers with what it understood and did (offline; English editing words instantly, anything else, in any words or language, through the editing brain in about 10 s). **The look, by asking**: *put "MEAL PLAN" behind me* (big words behind the people), *blur the background* / a colour / your own picture or video, *black and white*, *vintage*, *warm*, *glow*, *film grain*, *add confetti* / snow / sparkles…, *add my logo bottom left*, *slow zoom* / *camera shake*; also as **Look** buttons. Text behind people and new backgrounds use the PP-HumanSeg people model (Apache 2.0): the people are found once per clip (cached), then each change takes about a second, and the person keeps the full picture quality. **Camera-like background blur**: *blur the background* now blurs like a lens (round shapes, lights become soft round spots); with Depth Anything V2 Small, far things blur more than things near the person. **Lens Blur** is also a new effect for any layer.
- **Make a video from a template in minutes**: product ads, social ads, YouTube intros, event slideshows and 8 logo reveals, cut on the music's beats.
- **Smart clip choice**: best moments of every clip (sharp, well lit, steady), smart order, story order, prefer people and smiles, and *Look for* ("people smiling", "a product close-up"…).
- **Full editor**: timeline with tracks, trimming, speed and speed ramps (pitch kept), keyframes with Bezier easing, motion paths, pen masks, 2.5D camera with depth of field, text animation, particles, effects and transitions, track mattes, blend modes.
- **Sound**: volume, fades, pan, EQ, compressor, *Voice Enhance*, track sound (volume / pan / EQ), loudness normalisation, ducking music under voice, beat detection with changing tempo and any beats per bar (editable beat grid).
- **AI, offline (optional)**: subtitles in ~100 languages, subtitle translation with glossary and a memory of your corrections, Sinhala voice-over (male / female; numbers, prices, dates and English words are read), background removal for photos and videos (fast people mode), **animate a picture**: a face in a photo turns its head, blinks and talks along with a voice file (LivePortrait, MIT; slow, runs in the background).
- **Your own templates**: save any timeline as a template; manage and copy templates.
- **Export**: H.264, HEVC, AV1, VP9, ProRes (incl. transparent video), presets for YouTube / Instagram / TikTok, background render queue, Intel Quick Sync where it is faster.
- **Safe work**: autosave every 2 minutes, crash recovery, backups of the last 5 saves, undo for everything.

## Known limitations

- Heavy styles (strong glow and depth-of-field blur) preview at about 15 fps at half size on an i5 laptop; normal projects play in real time. Exports are always full quality.
- AI results are very good but not perfect: check translations and voice-overs before publishing. Smile detection only ranks pictures. Without the editing brain, moments are chosen by what is shown and by picture quality, not by story meaning. The brain sees each clip only as a few words (what CLIP saw, faces, movement, what is said), so its story is a good first cut, not a human editor's.
- Background removal of objects (not people) takes about 0.3–0.7 s per frame.
- Animate a picture takes about 12 s per frame on an i5 laptop (1–2 minutes per second of video). Faces must look like a person's (animals and characters without a human-like face only get the moving background). Bodies and hands do not move.
- The Sinhala number words follow common spoken forms; corrections from native speakers are welcome.
- The installer is not code-signed yet, so Windows SmartScreen may ask "Run anyway" the first time.

## Checking an installation

Run `MotionForge.exe --self-test` once: it builds, exports and plays back a short test video in its own data folder and writes `selftest-report.txt` (RESULT: PASSED).

## Licences

MotionForge Studio uses Qt and FFmpeg under the GNU LGPL v3 as separate DLLs, plus other open-source components (MIT / BSD / Apache-2.0 / MPL-2.0). See the `licenses` folder and **Help → Licenses and Credits**. The AI models pack lists every model's source and licence in `AI-MODELS.txt`; all of them allow commercial use.
