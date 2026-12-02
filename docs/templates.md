# Template format (MotionForgeTemplate v1)

Templates drive **File → Create Video from Template**. A template is a JSON file that lists:
- the **inputs** it asks for (texts, colours, a logo, a list of photos, music…);
- timed **sections** of layers.

The generator turns a template plus the user's inputs into an **ordinary, fully editable timeline**, applied as one undo step. Nothing is hidden: every layer, keyframe, effect and transition it creates can be changed afterwards.

- Built-in templates are compiled into the app (`resources/templates/*.json`).
- Your own templates go in `D:\MotionForge\Templates\` (the `Templates` folder inside the data folder) and must be named `*.mftemplate.json`.
- A user template with the same `id` as a built-in one replaces it.
- Files that can't be read are skipped and named in the log.

Engine: `src/automation/TemplateEngine.*` · Tests: `tests/test_templates.cpp`

## Top level

```json
{
  "format": "MotionForgeTemplate",
  "version": 1,
  "id": "product-ad",                  // unique, stable
  "name": "Product Ad",
  "category": "Advertising",
  "description": "Shown in the template gallery.",
  "canvas": { "width": 1920, "height": 1080 },   // design size (see "Units")
  "fps": 30,
  "grade": "vibrant",                  // default colour look (see below)
  "gradeLayer": 0.5,                   // track position of the colour-look layer
  "slots": [ ... ],                    // inputs
  "sections": [ ... ],                 // played one after another
  "overlays": [ ... ]                  // optional: layers over the whole video
}
```

## Inputs (`slots`)

| `type` | The wizard shows | Use it in layers as |
|---|---|---|
| `text` | one-line field | `"{{id}}"` in `text`, colours… |
| `text-list` | multi-line box, one entry per line | `"captions": "id"` on a repeat section → `{{caption}}` |
| `color` | colour picker (`#AARRGGBB` default) | `"fill": "{{id}}"` |
| `image` | file / library picker (images, SVG) | `"media": "{{id}}"` |
| `media` | picker (photo or video) | `"media": "{{id}}"` |
| `media-list` | ordered list (add, reorder, remove, drop files) | `"repeat": "id"` on a section → `{{item}}` |
| `audio` | music picker | placed on track A1 automatically; drives beat sync |

Each slot can also have `label`, `hint` (tooltip / placeholder), `default`, `required` (bool) and `min` (for lists).
Missing required inputs are listed in the wizard ("Still needed: …"), and the generator refuses with the same message.

## Sections

```json
{ "name": "intro", "duration": 2.5, "layers": [ ... ] }
```
- **Fixed section:** lasts `duration` seconds. With music and beat sync, its end moves to the nearest beat (never more than half a beat earlier).
- **Repeat section:** `"repeat": "<media-list slot>"` creates one scene per item.
  - `sceneDuration`: seconds per scene. The wizard's "Scene length" overrides it.
  - `captions`: a `text-list` slot. Line *n* goes with item *n*; an empty line means no caption.
  - `transitions`: a list cycled through for `"look": {"in": "auto"}`.
  - `transitionDuration`: seconds. With music it is capped at one beat.
  - `motions`: a list of motion presets cycled through for `"motion": "auto"`.
- **Beat sync:** each scene lasts a whole number of beats (an even number when more than 2), so every cut lands on a beat.

## Layers

```json
{ "kind": "text", "layer": 4, "start": 0.3, "end": -0.2, "text": "{{headline}}", ... }
```

| Key | Meaning |
|---|---|
| `kind` | `text`, `shape`, `solid`, `media`, `adjustment`, `camera`, `particles` |
| `layer` | Track order: higher numbers are drawn on top. One video track is made per distinct value. |
| `start` / `end` / `duration` | Seconds from the section start. A negative `end` counts from the section end. `"beat:N"` / `"downbeat:N"` = the N-th beat or bar after the section start (with no music, 120 BPM is assumed). Default: the whole section. Times snap to frames. |
| `if` | Slot id. The layer is skipped when that input is empty (e.g. an optional logo or caption). |
| `props` | Properties: a number (static) or keyframes `[[t, value, "easing"], ...]`. `t` is seconds from the layer start; a negative `t` counts from its end. |
| `motion` | Motion preset id, or `"auto"` (taken from the section's `motions`). |
| `motionStrength` | Multiplies the preset's movement (default 1). |
| `look` | `blend` (blend mode name, e.g. `"Add"`, `"Screen"`), `in` / `out` transitions `{type, duration, direction}`, or `"in": "auto"`; `is3D`, `motionBlur`. |
| `effects` | `[{ "type": "glow", "params": {...}, "settings": {...} }]`. `params` are keyframeable numbers; `settings` are colours, files and choices. |

Kind-specific keys:
- **text:** `text` and `style`.
  - `style`: `family` (font name), `size`, `weight`, `italic`, `fill`, `stroke`, `strokeWidth`, `align`, `lineSpacing`.
  - `in` / `out` animators: `{type: Fade|SlideUp|SlideDown|Pop|Typewriter|Tracking|Scramble|Glitch, unit: Character|Word|Line, order: Forward|Backward|FromCentre|Random, duration, stagger, easing}`.
  - Gradient fill: `fill2` (second colour, may be a slot like `"{{accent}}"`) and `gradientAngle` (degrees, 90 = top to bottom).
  - Text on a path: `pathType` 1 = arc (`pathRadius`, + arches up, − smiles), 2 = wave (`waveAmplitude`, `waveLength`); animate `text.pathOffset` to move text along it.
  - `maxWidth` is a fraction of the canvas width (default 0.9). Long text is first **wrapped onto 2–4 balanced lines** and then shrunk only if it still doesn't fit (also at most 60 % of the canvas height).
- **shape:** `shape` = `{type: rectangle|ellipse|polygon|star, width, height, corner, points, innerRatio, fill, stroke, strokeWidth}`.
- **solid:** `color`.
- **particles:** `preset` (`confetti`, `snow`, `sparks`, `embers`, `dust`, `burst`, `rain`, `bubbles`, `stars`) and optional `particles` overrides, e.g. `{"rate": 20, "size": 40, "colors": ["{{accent}}", "#ffffffff"], "prewarm": false}`. Pixel values (origin, emitter size, speed, gravity, size, sway) are scaled to the canvas.
- **media:** `media` and `fit`.
  - `fit`: `contain` (default), `cover` (fills the canvas, for photos) or `box` with `"box": [w, h]` (logos).
  - Template `scale.x` / `scale.y` values and motion presets are **relative to the fitted size**.
  - Videos start 10 % into the file and hold their last frame if they are shorter than the scene (with a warning).

**Easing names:** `linear`, `hold`, `easeIn`, `easeOut`, `easeInOut` (default), `backOut`, `expoOut`.

**Property names:**
- Audio clips: `audio.volume` (dB), `audio.pan`, `audio.fadeIn`, `audio.fadeOut` (seconds).
- Transform: `position.x`, `position.y`, `position.z`, `scale.x`, `scale.y`, `rotation`, `opacity`, `anchor.x`, `anchor.y`.
- Crop: `crop.left`, `crop.right`, `crop.top`, `crop.bottom`.
- Text and shapes: `text.tracking`, `shape.trimStart`, `shape.trimEnd`.
- Camera: `camera.x`, `camera.y`, `camera.z`, `camera.zoom`, `camera.focus`, `camera.aperture`.
- Effect parameters (the uid is created by the engine; use `params` instead): `fx.<uid>.<param>`.

**Effect types and their params:**

| Effect | Params |
|---|---|
| `blur` | radius |
| `dirblur` | angle, length |
| `sharpen` | amount |
| `glow` | threshold, radius, intensity |
| `bloom` | threshold, radius, intensity |
| `rays` | threshold, length, intensity |
| `vignette` | amount, size, softness |
| `grain` | amount, size |
| `noise` | amount, size |
| `rgbsplit` | amount, angle |
| `gradient` | angle, opacity, mode |
| `shadow` | distance, angle, softness, opacity, color |
| `colour` | exposure, contrast, brightness, gamma, saturation, temperature, tint, hue |
| `lut` | intensity (file in `settings`) |
| `wave` | amplitude, wavelength, angle, speed |

**Transition types:** `dissolve`, `dipblack`, `flash`, `zoom`, `slide`, `push`, `wipe`, `blur`, `spin`, `glitch`, `lightleak`, `iris`.

**Motion presets:** `none`, `kenburns-in`, `kenburns-out`, `pan-right`, `pan-left`, `pop-in`, `slide-left`, `slide-right`, `slide-up`, `fade`, `spin-in`, `float`, `zoom-punch`, `shake`. Camera layers: `cam-dolly-in`, `cam-dolly-out`, `cam-truck-left`, `cam-truck-right`, `cam-crane-up`, `cam-orbit`, `cam-rack-focus`, `cam-handheld`.

**Logo reveal styles** are ordinary templates with `"category": "Logo Reveal"` and the inputs `logo` (image), `tagline`, `accent`, `background` (colours) and `music`. Any template following this shape appears in the Logo Reveal Studio.

## Saved timeline layers (`"kind": "clip"`)
**File → Save Timeline as Template…** writes `<data>/Templates/user-<name>.mftemplate.json`.
Every timeline layer is stored as an exact copy, so nothing is lost (keyframes,
motion paths, speed ramps, effects, masks, transitions, parenting):

```json
{ "kind": "clip", "layer": 1, "ref": "<original clip id>", "start": 0.5, "duration": 2.0,
  "media": "{{picture1}}", "audio": true,
  "clip": { "kind": 1, "sourceIn": "0", "speed": 1, "reversed": false, "enabled": true,
            "content": { "text": "{{text1}}", "fill": "{{colour1}}", ... },
            "look": { ... }, "props": { ... }, "parent": "<original parent clip id>" } }
```

- `{{slot}}` placeholders are filled in in every string of `content` and `look`.
- `media` (picture / video layers) names the input that replaces the file. A
  shorter replacement video is shifted so it still fits.
- `audio: true` also places the video's own sound, linked to the picture.
- `parent` is re-linked to the new layer made from the clip with that `ref`.
- Pixel values (positions, sizes, mask points, path handles) are scaled when
  the project canvas differs from the template canvas.
- One video track becomes one `layer` (same order). Music (audio not linked
  to a video) becomes the `audio` input.

The save dialog lists the inputs found: texts, pictures, videos, colours used
by text / shapes / solids, and music. Pictures, videos and music are always
inputs (a template does not carry files); texts and colours can be kept fixed.

## Text substitution
`{{slotId}}` is replaced in `text`, `media`, colours and `if`. Inside repeat sections there are also:
- `{{item}}`: the current media item;
- `{{caption}}`: its caption line;
- `{{index}}`: its number, starting at 1.

## Units and other canvas sizes
Numbers are written for the template's `canvas` (its "design size"). On another canvas, every pixel value is multiplied by `min(W / designW, H / designH)`: positions, sizes, font sizes, stroke widths, effect radii and camera values. Percentages and angles are not scaled. A 1920×1080 template therefore also works in 9:16, 1:1 or 4:5, and text is re-fitted to the new width.

## Colour looks
`none`, `vibrant`, `warm`, `cool`, `cinematic`, `bw`, `vintage`. A look is an ordinary adjustment layer (colour correction, plus vignette or grain for some looks) at track position `gradeLayer`. By default that is above the pictures and below the text, so titles keep their exact colours.

## Music
The `audio` slot's file goes on track A1 from 0 s to the end of the video. If it's shorter than the video you get a warning. Beat analysis (tempo, beats, downbeats) is cached in `Cache\beats`, so a second video with the same song starts instantly. Detected beats are also shown as markers on the music clip, and clips snap to them.

## Example
See `resources/templates/01-logo-reveal.json` (one fixed section) and `02-product-ad.json` (intro, a repeat section with captions, an outro and an overlay).
