# MotionForge Studio — User Guide

MotionForge Studio makes videos on your own computer. Nothing is sent to the internet: no account, no cloud, no tracking.

---

## 1. Auto Edit: one click

Have clips but no time? Click **Auto Edit (one click)** on the start page (or **File → Auto Edit**, Ctrl+Shift+A).

1. Add your video clips and photos (or drag them into the window). Add music if you like, and a title if you want one.
2. Pick the format: **Automatic**, **Landscape 16:9** (YouTube, TV) or **Vertical 9:16** (Reels, TikTok, Shorts).
3. Click **Auto Edit**.

MotionForge looks at every clip and chooses a style by itself: an *event* style for people, parties, trips and sport, a *product* style for products, food and fashion, and the *vertical* style when most clips are vertical. Then it keeps the best part of each clip (sharp, well lit, steady), leaves out bad shots and near-duplicates, puts the clips in story order, cuts on the music's beats and adds transitions and a colour look.

**Speech.** When the Whisper model is set up (section 7), Auto Edit listens to your clips:

- **Keep what people say**: clips where people talk keep their voice, and cuts are made only in the pauses between sentences, never in the middle of a word. If a sentence needs a moment longer, the scene grows a little (to the next beat when there is music). The music is lowered while people speak.
- **Add captions from the speech**: short caption lines on a *Captions* track, timed to the speech. On vertical videos they sit at about 70 % of the height, above the buttons and text that TikTok, Reels and Shorts put at the bottom. You can edit the text like any title; *Tools → Export Subtitles (.srt)* saves them as a subtitle file.

**The right language and model.** Auto Edit first listens to the first 30 seconds to find the language. Clear English uses the small, quick Whisper model. Any other language, or English with an accent it is not sure about, uses the bigger *Whisper Large Turbo* model when it is set up: it hears accents and other languages much better (without it, words can come out garbled).

Listening takes a little time the first time (about half the length of the speech with the small model, about twice that with the big one); after that it is remembered.

**The editing brain** (optional: *Qwen3.5 4B* in **Tools → AI Model Manager**, free for commercial use). It reads what is said and rates every sentence by its meaning: the key points, the interesting, funny or emotional parts score high; garbled bits, sentences cut off in the middle, repeats and filler score low. Auto Edit uses this to leave out what says nothing and, for a shorter video, to keep the sentences that mean the most. It runs on your PC, offline; it takes about half a minute for a short talk (shown as *Understanding what is said…*) and is remembered after that. The brain decides *what* to keep; the exact cuts, timing and layout are still made by Auto Edit's own rules, so cuts always fall in the pauses. Without the brain, the rules alone are used.

**The style and the look, by the brain.** With the brain (and the CLIP model for what the clips show), Auto Edit also lets it choose the style (event / product; vertical videos always get the vertical style) and the look: a colour look (natural, warm, cool, vintage, black and white, brighter), sometimes one extra (glow, dark edges, film grain), particles only when they clearly fit (confetti for a birthday, sparkles for a wedding, snow for winter…) and a slow zoom for calm clips and photos. The report says what it chose and why, for example *the AI: A joyful birthday celebration… Look: warm colours, glow, confetti, slow zoom*. Everything can be changed afterwards (*no effects*, *no confetti*, *another style*…). Talking videos get only a look (often natural colours).

**The story, by the brain.** With the brain and the CLIP model, Auto Edit also lets the brain plan the story of 3 to 24 clips. It sees what each clip shows, the faces and smiles, how much moves and what is said, then puts the clips in the order that tells the story best. For an event that means where we are, the people, what happens, reactions, details and a warm ending; for an advert, an eye-catching start, the product, its details and people enjoying it. The 1 to 3 key clips are shown longer, and clips that add nothing, such as a near-copy of another clip, are left out (at most a third of them). The report says the story in one sentence, for example *Story by the AI: We open with the party room, show the cake, and end with a warm goodbye.* The style, the look and the story are decided in one go: about a minute the very first time, then about 35 seconds (the brain keeps its read instructions in the cache folder, about 70 MB each, at most four), and the same clips are remembered. Without the brain, the rules put the clips in story order.

**Talking videos** (an interview, a vlog, someone speaking to the camera). When people talk through most of the clips, Auto Edit edits by the sentences instead of by the music:

- **Follows the person**: when landscape clips go into a vertical video (or a picture is cropped to fill the frame), the visible part follows the main face like a camera operator: it stays still while the person stays near the middle and moves smoothly when they move. It needs the face model (YuNet).
- The talk is split into sentences. Filler ("Okay.", "Um.", "Hi, hello.") and repeats ("I'm good. I'm good.") are left out. With the editing brain, sentences that say nothing (garbled or cut off) are left out too, and the report says how many.
- **Length of a talk** (in the Auto Edit window): **Short** (about 30 s), **Medium** (about 60 s) or **Full** (everything except filler and repeats). *Automatic* keeps the full talk up to about 75 s and makes longer talks about 60 s long. For a shorter video the sentences that say the most are kept, with the opening and the ending.
- The sentences stay in the order they were spoken, and each cut is placed in the real pause in the sound between two sentences (Whisper's word times are corrected by the pauses it measures).
- Captions run all the way through; the music (if you add it) is lowered under the voice. Your other clips and photos are shown over the talk for a few seconds each while the voice goes on.
- In the show you see each sentence being placed, for example *Sentence 3: "So do you think this app is a good app…"*.

**Instructions (optional).** In the Auto Edit window you can tell it how to edit, in your own words, for example *30 seconds, vertical for TikTok, start with the part about the gym, yellow captions, blur the background, black and white, no music*. The first video already follows them; anything you don't mention (the style, the best moments, the story) Auto Edit still chooses itself. It understands the same words as **Change it** below (other words and languages with the editing brain). When the video is made, the Change it panel lists what it understood: ✓ done, ✗ not possible and why (for example sentence numbers, which only exist once the video is made, or stickers). Your instructions are kept when you change the video afterwards.

**Watch it edit.** While it works, MotionForge shows you each step on screen, like a person editing:

1. **Look at the clips**: each clip is checked: sharp or blurry, well lit or dark, steady or shaky, people found, the best part, or why it was left out.
2. **Choose**: the style, the format, the story order and the music's beat.
3. **Edit**: a cursor picks up each clip from its picture in the Media Library and puts it on the timeline (every clip, even with 100 of them; the timeline scrolls along), then adds the transitions, backgrounds, titles (with their animation) and the colour look. The Program monitor shows each new part.
4. **Done**: the finished video plays.

Everything shown is what was really done. Use **1× / 2× / 4×** to speed it up or **Skip** (Esc) to jump to the result. To turn it off, untick *Show me how it edits* in the Auto Edit window.

**Change it.** When the video is made, the **Change it** panel opens on the right. Change the video by telling it or by clicking, not by editing.

**Type what you want** in the box at the top and press Enter (several wishes at once are fine; they become one undo step). It answers with what it understood (✓ done, ✗ not possible and why). For example:

- *make it 30 seconds* · *shorter* · *the full talk*
- *remove sentence 3* · *cut the part about the weather* · *remove where he says thank you* · *start with the part about the gym* (talking videos; the sentence numbers are the ones the editing show uses)
- *bigger captions and make them yellow* · *move the subtitles up* · *no captions*
- *the music is too loud* · *use a different song* · *no music*
- *make it vertical for TikTok* · *make it for YouTube* · *make it a product ad* · *try another style*
- *title "MEAL PLAN"* · *remove the title* · *undo*
- *put "MEAL PLAN" behind me* (big words behind the people; *for 5 seconds* for a short time) · *remove the text behind them*
- *blur the background* · *make the background green* (or *#102030*) · *use my own picture as the background* · *remove the background* (plain colour) · *put the original background back*
- *black and white* · *vintage look* · *warmer colours* · *cool colours* · *brighter* · *add a glow* · *dark edges* · *film grain* · *no effects*
- *add confetti* · *make it snow* · *add sparkles* · *embers*, *dust*, *rain*, *bubbles*, *stars* · *no snow*
- *add my logo bottom left* (it asks for the picture; top right unless you say) · *remove the logo*
- *slow zoom* · *camera shake* · *no movement*

It understands everyday English editing words at once, without any AI model. With the **editing brain** (section 1) it also understands anything else: other words (*"the words are tiny, make them pop"*, *"make it feel like an old movie"*), other languages (*"hazlo más corto"*), and parts of the talk by what they are about (*"cut where she talks about the price"*: it finds the sentence). That takes about 10 seconds; the answer ends with what the brain understood. The brain gets ready in the background after Auto Edit, so the first request is quick too (it keeps about 3 GB of memory in use while you edit). Words in "quotes" stay exactly as typed; words in CAPITALS work too (*add MEAL PLAN behind me*). Stickers, shapes, transitions and slow motion are not possible yet: it says so.

**Text behind people and new backgrounds** need the people model (**Tools → AI Model Manager → PP-HumanSeg**, free for commercial use). The first time, it finds the people in every frame of the clip (a few minutes for a long 4K phone video; a photo takes a second). This is saved, so later changes to the text, the background or the colours take about a second. The person keeps the full picture quality: only *where* the person is comes from the model. On the timeline this is a few named tracks above the video: *Background*, *Text behind*, *People* (the video again, cut out by the *People mask* track above it), then *Effects*, *Particles* and *Logo*. The words are placed where the head covers a part of them, not all.

**Blur the background** is like a camera lens: the background goes soft in round shapes, and small lights become round spots. With the depth model (**Depth Anything V2 Small**, in the AI Extra Pack) far things blur more than things near the person, like a real camera focused on them. The first time, it measures how far away everything is in the clip (about as long as the clip plays, for a 1080p video; a photo takes a second); this is saved too. On the timeline: *Background* (strong blur), *Background (near)* (a light blur) and the *Focus map* above it (white = in focus). Without the depth model the whole background gets one even lens blur. **Lens Blur** is also in the Effects panel (Blur & Sharpen) for any layer.

Or click a button:

- **Length**: *Shorter* / *Longer* (a talk keeps fewer or more sentences; other videos get shorter or longer scenes).
- **Captions**: *Bigger*, *Smaller*, *Higher*, *Lower*, *On / Off*.
- **Music**: *Quieter*, *Louder*, *Change…* (pick another song; the cuts follow its beat), *Off*.
- **Style**: *Try another style*.
- **Look**: *Text behind…* (asks for the words), *Background* (blur / plain colour / picture or video… / the original), *Logo…*, *Effect*, *Particles*, *Movement* (slow zoom / camera shake / still).

Each click is one change you can undo (*Undo last change* or Ctrl+Z); the whole Auto Edit is also one undo step. Your changes are kept when the video is made again (for example, bigger captions stay bigger after *Shorter*).

It never makes up text: only your title is shown. The result is a normal timeline, so you can change anything before you export. Choosing the style and the story order uses the AI models (see section 7); without them clips are chosen by picture quality and the event style is used.

## 2. Make a video from a template in 5 minutes

1. Open MotionForge Studio and click **Create Video from Template** (or **File → Create Video from Template**, Ctrl+Shift+N).
2. Pick a style on the left (Product Ad, Event Slideshow, Social Ad, YouTube Intro, Logo Reveal…).
3. Fill in the boxes on the right: your texts, photos or video clips, colours and (optional) music.
4. Choose the options you like (see *Smart options* below) and click **Create Video**.
5. The finished video is on the timeline. Press **Space** to play it.
6. Click **File → Export Video** (Ctrl+M), choose a preset (for example *YouTube 1080p*) and click **Export**.

That's it. Everything on the timeline can still be changed.

### Smart options (in the template window)

| Option | What it does |
|---|---|
| **Cut on the music's beats** | Scenes and texts change exactly on the beat. |
| **Use the best moments of each video** | Takes the sharp, well-lit, steady part of every clip — no blurry or shaky bits. |
| **Smart order** | Best shot first, similar shots together, leaves out duplicates and bad clips. |
| **Story order** | Arranges clips like a story: a wide opening shot, people, action, reactions, details, an ending. You can drag the order before the video is made. |
| **Prefer shots with people and smiles** | Picks moments with faces (smiling ones first). Faces stay in view when a picture is cropped (e.g. for 9:16 videos). |
| **Look for** | Type what the clips should show, e.g. *people smiling*, *a product close-up*, *dancing*. Separate several wishes with commas. |

*Smart order, Story order, People and Look for use optional AI models — see section 7.*

---

## 3. The main window

- **Media Library** (left): your imported files. Drag files from Windows Explorer into it, or use **File → Import Media** (Ctrl+I).
- **Monitor** (centre): the picture at the playhead. Drag a selected layer to move it; corner = resize, round handle = rotate.
- **Inspector** (right): the settings of the selected clip or layer.
- **Timeline** (bottom): your video in tracks. Video tracks higher up are drawn on top.
- **Animation** and **Effects** panels: keyframes, and effects / transitions to drag onto clips.

**Undo** anything with Ctrl+Z, redo with Ctrl+Y. Your work is saved automatically every 2 minutes; after a crash you are offered the last version.

---

## 4. Editing on the timeline

| To… | Do this |
|---|---|
| Add a clip | Drag it from the Media Library to a track |
| Cut a clip | Put the playhead there and press **S** |
| Delete | Select and press **Delete** (Shift+Delete also closes the gap) |
| Trim | Drag the start or end of a clip |
| Move | Drag the clip (it snaps to other clips and beats) |
| Zoom | Ctrl + mouse wheel |

### Speed
In the Inspector: **Speed** (slower / faster), **Play backwards**, and **Speed ramp** (smooth slow motion in the middle, speed-up, hero ramp, freeze). Voices keep their normal pitch (*Keep the pitch of the sound*; untick it for the tape effect).

### Sound
- Clip sound: **Volume, Fade in/out, Pan, Low cut, Bass, Mids, Treble, Compressor**, and **Voice Enhance** for clearer speech.
- Whole track: right-click an audio track's name → **Track Sound** (volume, pan, bass, mids, treble).
- **Timeline → Normalize Loudness** sets the standard loudness for YouTube and social media.
- **Timeline → Duck Music Under Voice** makes music quieter while someone speaks.

### Music beats
**Timeline → Detect Beats in Music** puts beat marks on music clips; clips then snap to the beats. If the marks are wrong, put the playhead on the music and use **Timeline → Beat Grid** (beats per bar, start a bar here, move the grid, add/remove a beat).

---

## 5. Titles, shapes and animation

- **Layer → Add Text / Shape / Solid / Particles / Camera / Adjustment Layer.**
- Text: font, size, colours, gradient, outline, text on a curve, and animations (fade, slide, pop, typewriter, scramble, glitch…).
- **Motion presets** (Inspector → Motion): one click for zoom, slide, bounce, Ken Burns and camera moves.
- **Keyframes**: click the ◆ next to a value to animate it; change the value at another time to add a key.
- **Motion path**: with two or more position keys, click **Smooth Path** and drag the orange handles on the monitor. **Orient along path** turns the layer with the movement.
- **Masks**: Inspector → Masks → **+ Rectangle**, **+ Ellipse** or **+ Pen** (click points on the monitor, drag for curves, click the first point to close).
- **Effects**: drag from the Effects panel (blur, glow, shadow, colour looks, vignette…). **Transitions** go on the start or end of a clip.

---

## 6. Exporting

**File → Export Video** (Ctrl+M):
- Presets for YouTube, Instagram/TikTok (vertical), Full HD, 4K, small files, and transparent video (ProRes 4444 / WebM).
- **Range**: the whole video, the selected clips, or your own start and end.
- Exports can run in the **Render Queue** while you keep working.

---

## 7. AI tools (optional, offline)

The AI tools work fully offline. They need model files, which are **not** included in the main installer. Install the **MotionForge AI Models Pack** (or point the **Tools → AI Model Manager** to model files you already have). The licence of every model is shown before it is used.

| Tool | Menu | What it does |
|---|---|---|
| Subtitles | Tools → Generate Subtitles | Listens to speech and writes subtitle lines (about 100 languages). Export as .srt. |
| Translate subtitles | Tools → Translate Subtitles | English ↔ Sinhala, Tamil, Hindi and more. Your corrections are remembered; **Tools → Translation Glossary** keeps names and brand words your way. |
| Sinhala voice-over | Tools → Sinhala Voice-over | Reads Sinhala text with a male (Roshan) or female (Sanuki) voice. Numbers, prices, dates, phone numbers and English words are read too. |
| Remove background | Tools → Remove Background | Photos in the Media Library, or a video clip on the timeline (*People (fast)*, *Anything (fast)*, or *Anything (best edges)*). Runs in the background. |
| Animate a picture | Media Library: right-click a photo → Animate This Picture (AI) | A face in the photo turns its head a little, blinks and, with a voice file, moves its mouth with the voice; the background moves gently in 3D (far things more than near ones). **Drawn or cartoon characters**: if no face is found, click *Mark the Face…* and drag a box from the forehead to the chin (works best when the face looks like a person's). **No face at all** (a landscape, a product): only the background moves, which takes a few seconds. Choose the length (2–30 s) and Gentle or Lively movement. A moving face is slow (about 9 s for each face it makes on a laptop) and runs in the background. **Without a voice** the face makes one short loop (3–6 s: a sway and a blink) that plays again and again while the background keeps moving, so a 6 s clip takes about 4 minutes and a 30 s clip not much longer. **With a voice** every moment is made (the mouth follows each word): about 2 minutes per second of voice. The result appears in the Media Library as a video that loops smoothly. Needs the AI Extra Pack (LivePortrait, YuNet, Depth Anything). |
| Smart clip choice | Template window options | See section 2. |
| Editing brain | Auto Edit (automatic) | A small language model (Qwen3.5 4B, 3 GB) that understands what people say and plans the story of the clips, so Auto Edit keeps what matters. See section 1. |

**Good to know:** AI results are very good but not perfect — check translations and voice-overs before publishing. Smile detection only ranks pictures; it cannot read real feelings.

---

## 8. Your own templates

- **File → Save Timeline as Template**: your design becomes a template. Texts, pictures, videos, colours and music become the boxes people fill in.
- **File → Manage My Templates**: rename, change the boxes' labels and defaults, delete, or make an editable copy of a built-in template.

---

## 9. Settings and speed

**Edit → Settings**:
- **Performance profile**: *Performance* (smooth preview on modest PCs), *Balanced*, or *Quality*. Export is always full quality.
- Folders for projects, autosaves, cache and exports (keep them on a drive with free space).
- The video encoders are tested on your PC; after a graphics driver update use *Test Again*.

If playback stutters on very heavy effects, choose a lower preview quality in the monitor (½ or ¼) — the export is not affected.

---

## 10. Problems?

- **The app closed unexpectedly**: start it again and accept the recovered version. A crash report is saved in the log folder (**Help → Open Log File Folder**).
- **"Media offline"**: a file was moved. Use **Edit → Find Missing Media**.
- **Check an installation**: run `MotionForge.exe --self-test` once; it makes, exports and checks a short test video and writes `selftest-report.txt` in the SelfTest data folder.
- **Licences of the components**: Help → Licenses and Credits.

*MotionForge Studio 1.0*
