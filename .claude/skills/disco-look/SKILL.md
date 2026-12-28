---
name: disco-look
description: Use for any change to what Disco shows - a theme, screen, menu, icon, font or animation. Leads from the first look to the before/after picture the maintainer has to approve.
---
# Changing how Disco looks

1. **See it first.** `tools/disco shots SCREEN --themes X --sizes 0,1,2` on the unchanged code. The maintainer most likely uses text size Large (2);
   cut-off text often shows only there.
2. **Find the shared place.** Many screens are one function for several themes; `th_dunkel_family()` is also true for Tide, Blink, Peek and Ring. Colours are
   roles (`TC`), fonts are roles (`TF`), and `make check-theme` stops the build otherwise. Keep a theme's look unless a redesign was asked for.
3. **Change it,** then `tools/disco shots SCREEN --before origin/dev-discfw`, for all themes if shared code changed. Look at the picture yourself, whole:
   cut text, boxes instead of letters, things touching the round edge, themes that weren't meant to change.
   - A screen without a name of its own: `--do "tap 180 300 wait 1"` from the nearest one.
   - Long names, no cover, an empty list: at least one of them, where the screen can have it.
   - Pictures can differ by the clock and the second a song is at.
4. **Animations** need more than a still: `sim start`, then `sim do` with several `shot`s, or a short film. Never call it smooth; only a Disc shows that.
5. **Show it.** Put the board into the project files and attach it with one or two sentences. Several ideas go into one picture with numbers.
   Commit nothing visible, on any branch, before the maintainer answered.
6. After the yes: the tests that cover the change (`tools/disco test NAME`), commit, merge into `dev-discfw`. No test version of its own.

New glyphs: `ui/tools/gen_*_fonts.py`. Look at Ä, é, Cyrillic and 日本 in the new face. LVGL keeps the shortened text of a "..." label, so measure the original.
