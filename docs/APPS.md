# Apps

How an app looks and behaves in Disco, and what a new one needs. The rule: **an app has one icon and one landing screen,
and both follow the active theme.** An app never needs code for a single theme.

There are two kinds:

| | Built-in | Installed |
|---|---|---|
| Lives in | Disco itself (`ui/`) | a folder on the player: `/usr/data/apps/<folder>/` |
| Listed by | one entry in `ui/applist.c` | its `app.conf` |
| Icon | drawn in code, `ui/appicon.c` | `icon.bmp`, or its first letter |
| Drawn with | LVGL and theme roles | anything; the theme's colours are in a file |

Today's built-in apps: Boomshine, SongSphere, Album Roulette, Listening Stats, Cat Dash and Disc Shelf.
Weather, Last.fm, Lyrics, Audiobooks and the like are screens of the player, not apps. They have a glyph in Shortcuts and open
directly, without a landing screen.

## The landing screen

Every app opens with it, wherever it is started from. It is one screen for all (`ui/applanding.c`): icon in a tile, name,
tagline, one or two lines about the app, one button. Don't build your own.

- **Nothing runs before the button is pressed:** no database, network, SD card, timers or saved settings.
- **Name:** as in the menus, up to about 16 characters.
- **Tagline:** one short sentence, up to 26 characters.
- **About:** one or two lines of up to 26 characters. `\n` starts the second line.
- **Button:** up to 14 characters. *Play* for a game, *Open* for the rest, or a phrase that belongs to the app.
- Text steps down to a smaller face when it doesn't fit, and only then ends in "...". Null has the widest letters: check there.

The tile's shape, the button's style and the capitals come from the theme. Dunkel's buttons are plain coloured text and
Null's tile is square; that is intended.

## The icon

One drawing, used everywhere: Shortcuts, All apps, Apps, the menus and the landing screen. Zune's and Graphite's lists have
no icons at all, for anything; there the icon appears on the landing screen.

- One colour, the one its label has. Never a fixed colour: icons sit on light, dark and accent surfaces.
- Simple shapes that still read at 18 px. It is drawn at 18 to 80 px.
- Lines use `stroke(size)`, so the whole set has the same weight.
- Stay inside the `size` x `size` box; anything outside is cut off.
- No font glyph and no emoji: they differ or are missing between theme fonts.

An installed app brings a picture instead, in its own colours. That has to work on black and on white.

## Theming

- Colours: `TC(ROLE)`. Fonts: `TF(ROLE)`, or `ui_font_cjk(size)` for names from the library. `make check-theme` stops the build
  on a fixed colour or font.
- Text on an accent fill: `theme_on_color(...)` or `TC(ON_ACCENT)`, never white or black.
- Page title and Back: `ui_header()` or `ui_header_cb()`. Headers have different heights, and some draw a rule or a plate: place what
  follows by the title's real position, not by a fixed number.
- Buttons and rows get the theme's style by themselves. `kit_keep(obj)` keeps one object as you made it, `kit_bare(obj)`
  one with everything in it, in every theme. Use them only where the theme's style can't be read, such as on a picture.
- Content that has its own colours (a game's field, SongSphere's mood map) may keep them. The pages around it follow the theme.
- Keep text and controls inside the round glass and at least 44 px tall to the touch: [design rules](DESIGN_SYSTEM.md).

## Add a built-in app

1. `ui/screens.h`: a new `APP_BUILTIN_...` name, and your screen if it needs one.
2. `ui/appicon.c`: draw the icon and give it a name in `disco_vec_icon()`, such as `"@cat"`.
3. `ui/applist.c`: one entry with the key, texts, icon and the function its button calls. The key is what shortcuts and
   pinned apps are saved under: **never change it later.**
4. `ui/appshelf.c`, `scan()`: add it at the end, so the five apps shown by default stay the same.
5. Add your source file to `APP_SRCS` in `ui/Makefile`.
6. Test it (below).

Shortcuts, All apps, the landing screen and the icon everywhere follow from that entry.

## Make an installed app

    /usr/data/apps/metronome/
        app          the program (executable)
        app.conf     optional
        icon.bmp     optional

`app.conf`, one `key=value` per line. Everything has a default:

| Key | Default | Longest |
|---|---|---|
| `name` | the folder's name | 63 bytes |
| `tagline` | Installed app | 63 bytes |
| `about` | Opens full screen. Your music keeps playing. | 159 bytes, `\n` for a new line |
| `button` | Open | 31 bytes |
| `icon` | `icon.bmp` | a file in the folder, or a full path |
| `exec` | `app` in the folder | a full path, 255 bytes |

- The limits above are what is stored. What fits on the screen is shorter: see the landing screen.
- **Icon:** an uncompressed 24- or 32-bit BMP, square, 128 x 128 recommended, 512 x 512 at most. Transparency isn't used; the corners are
  rounded for you. Without one, the app gets its first letter in a frame.
- The folder's name is the app's identity. Renaming it breaks shortcuts to it.
- While the app runs it has the screen (`/dev/fb0`) and the touchscreen to itself; Disco waits until it exits. Music keeps playing.

**The theme's colours** are in `/tmp/diskos-app-env`, written just before the app starts:

    diskos-app-env-v1
    variant=0          0 dark, 1 light
    font_size=1        0 small, 1 medium, 2 large
    rotation=0         the screen's rotation, 0 to 3 quarter turns
    canvas=0E0E0E      then colours as RRGGBB

The colours are `canvas`, `surface`, `surface_raised`, `surface_pressed`, `border`, `text`, `text_secondary`, `text_muted`,
`accent` and `on_accent`. Use `canvas` for the background, `text` for text and `accent` with `on_accent` on it for the main button.
Skip keys you don't know, and have your own colours ready for when the file is missing. Boomshine does this: `load_look()` in
`ui/boomshine/main.c`.

**Playing music when the app ends:** leave `/tmp/diskos-app-request` behind. `id` is a song's ID in the library:

    diskos-app-request-v1
    action=play        or save, or playsave
    shuffle=0
    name=My playlist
    id=12
    id=40

## Test

    make -C ui CROSS= host-render
    python3 ui/tests/apps_landing_test.py            # every built-in app in every theme, dark and light
    python3 ui/tests/apps_landing_test.py --out DIR  # and keep the pictures

The test fails if an app has no icon, if its landing screen starts something, or if a text doesn't fit. Look at the pictures too, above
all Null (widest letters), Graphite and Zune light, Braun 2.0 and Dunkel. One screen:

    ui/tests/host_build/host-render 16 0 app-builtin:cat-dash 0 out.ppm

The first number is the theme (6 Stone, 8 Ring, 9 Braun, 10 Disco, 11 Null, 12 Squash, 13 Zune, 14 Braun 2.0, 15 Graphite,
16 Dunkel, 17 Tide, 18 Blink), the second 0 dark or 1 light. `app-shortcuts`, `app-all`, `app-all2`, `appshelf` and `appshelf-pick` show the lists.
