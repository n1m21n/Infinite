# Infinite Library & Embed Generator Rules

These rules guide every run of the Infinite Library Generator (library patches, Sketch scripts, and WebGL embeds), matching the spirit of `tools/seo/RULES.md` and Creative Studio (`~/CreativeStudio/AGENTS.md`).

## 1. Plain artistic & musical language
- Write titles and descriptions the way musicians, illustrators, and beginners talk every day.
- No fancy scientific, academic, or textbook jargon (`quasicrystal`, `dielectric`, `cholesteric`, `morphogenesis`, `allpass`, `dispersion`, `lilliputian`, `ditherpunk`).
- Prefer concrete, warm words: `Ripple`, `Glow`, `Swirl`, `Drift`, `Tape`, `Bell`, `Strings`, `Chords`, `Hall Reverb`, `Two-Ink Dots`, `Sunset Water`.
- Run `python3 tools/website/plain_names.py --check` before committing.

## 2. Always start from Creative Studio references
Before designing a new visual, patch, or embed:
- Check palettes: `python3 tools/website/creative_studio_bridge.py refs` (or `ire palette list`).
- Use exact Creative Studio palette colors (e.g. `cobalt-yolk`, `riso-pop`, `teri-dusk`, `violet-orb`, `khatam-night-ink`, `flower-teal`, `faded-surreal`, `room-riso`, `psych-heat`, `neon-hit`).
- Check fonts with `ire fontbook list` / `fontbook_use.pick()` when rendering cards or thumbnails.
- Check mood boards (`ire mb list`) and looping animations (`ire loops list`) for motion, pacing, and mood **as references only**.
- **Never publish the looping animation video files themselves.** Turn the idea into an original Infinite patch (`.field` / Sketch JS) and/or a live audio-reactive WebGL embed.

## 3. Keep every embed valid and unclipped
- Every embed HTML must compile cleanly in WebGL ES 1.00:
  - No raw untyped Field code inside `void main()`.
  - No `fmod()` (use `mod()`).
  - Use `atan(y, x)` (or declare `float atan2(float y, float x)`).
  - Use `canvas.clientWidth` / `canvas.clientHeight` for DPR resize so iframes never stretch or cut.
  - Keep `main { position: relative; width: 100%; height: 100%; overflow: hidden; }` (enforced by `gen_embeds.py`).
- Always run:
  ```bash
  python3 tools/website/creative_studio_bridge.py validate-embeds
  python3 tools/website/gen_embeds.py
  python3 tools/website/gen_seo.py
  ```

## 4. Never break existing links
- Never rename or delete existing `id`, `slug`, `file`, or `preview` paths when simplifying names.
- Update only the human-facing `name` / `title` / `description`.
