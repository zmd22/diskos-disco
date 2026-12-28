# A theme in a folder of its own

Everything a theme decides stands in one place, `ui/themes/NAME/`. The rest of Disco doesn't know which themes exist: it asks the running one. Take the
folder away and Disco builds and runs without that theme. Since 2026-12-28 every theme has one; nothing looks or behaves differently for it.

## How it was

The code asked "is this Blink?" (`th_blink()`, `th_ring()` and ten more) in about 1,200 places in 80 files. Colours stood in `theme.c`, fonts in `theme_defs.c`,
settings in `settings.c`, tips in `onboarding.c`, single measures in the screen that needed them. Every new theme added a line to 20 files.

## How it is meant

| | |
|---|---|
| `ui/theme_module.h` | One struct, `theme_module_t`: all that Disco asks a theme. An empty field means "as in the theme it is built on". |
| `ui/themes/NAME/theme.c` | Fills it in: number, name, colours, fonts, settings, tips, measures. |
| `ui/themes/NAME/` | Its own screens, its fonts, and the script and sources they are made from. |
| `theme_module()`, `themed()` | The running theme's struct. With a custom theme the first is NULL and the second an empty one. |

- **The build finds the folders** and writes the list (`ui/themes/list.inc`). There is no table to add a theme to.
- **Shared code never names a theme with a folder.** It asks for a property: `themed()->thumb_accent`, not "is it Blink". The theme picks from what the shared
  code offers, or brings a function of its own.
- **The number in `theme_preset` never changes** and is never given to another theme, or saved choices would show a different one. `theme.h` lists those taken.
- **Settings keep their keys.** `cfg` is what they begin with. The list for Reset Disco Settings (`system.c`) stays complete, also for a theme that is taken out:
  it clears what that theme left behind.
- **A theme that was chosen and is gone** is replaced at the start, as with the retired ones, by the one that says `stands_in` (Disco), or by the first in the list. A new Disc starts with the one that says `first` (Dunkel).
- `make WITHOUT=blink` builds as if the folder weren't there. `ui/tests/theme_folders_test.py` does that for each one, and looks for its name elsewhere.

What this leaves open on purpose: a theme as a file that is added or removed on the Disc. The struct already separates what is a value (colours, measures, words)
from what is a program (screens). A downloaded theme may only ever bring values.

## Moving a theme

1. `git grep -nE 'th_NAME|THEME_PRESET_NAME|"NAME_|NAME_[a-z]+\('` lists every place.
2. Move its screens, fonts and generator with `git mv`, then its colours, settings rows and tips.
3. For each place that is left: is there a field already? Otherwise add one that says what is different, not who is.
   Don't turn a one-off into a field if the theme can do it in its own function.
4. Where it isn't certain that the result is the same, the old code stays.
5. `tools/disco same --before origin/dev-discfw` draws some 200 pages in every theme with both versions and compares them pixel by pixel, in half a minute
   a theme. It has no player and no touch: `tools/disco shots SCREENS --themes all --still --before origin/dev-discfw` does the same with the real
   interface, and `--do` opens what is reached by touch. What moves (progress, waves) may differ; nothing else.
6. `tools/disco test theme_folders reset_keys font_coverage settings_alignment render review_ui`

## What is shared

- **Three looks are shared code**, because other themes stand on them, and work without the folder of the theme they are named after: Disco's screens on the
  cover (`disco.c`, `disco_home.c`, `disco_saver.c`), Squash's (`simple_theme.c`; `base = THEME_BASE_SQUASH`) and Dunkel's text on black with sheets
  (`dunkel_theme.c`, `dunkel_sheets.c`; `THEME_BASE_DUNKEL`, itself on Squash's). `th_disco_family()`, `th_simple()` and `th_dunkel_family()` ask for the
  look, not for the theme. So the folders of these three are small: colours, type, name, measures. Tide, Blink, Peek and Ring are on Dunkel's.
  What they save begins with `disco_`; `simple_cfg_get_int()` puts each theme's own prefix in its place.
- **Four more looks are tables** a theme fills in, and the shared screens lay themselves out for them: `column` (one column of rows, Graphite), `plate` (a panel,
  keys and lamps, Braun), `pivot` (words on a plain ground, large titles, dials, Zune), `blocks` (square blocks and a drawer, Null).
- `ui/two_tone.c`: a screen of two colours, for any theme (Tide, Peek). `rows_beside` puts a theme's settings row next to a shared one, and `theme_key()` says
  under which key a theme saves a shared choice (Null).
