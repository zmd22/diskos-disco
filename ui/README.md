# Disco's interface (`mq_ui`)

Source of the program that draws Disco. What it does and how to build it: [docs/UI.md](../docs/UI.md). Where things are:
[docs/SOURCE_MAP.md](../docs/SOURCE_MAP.md). It began as the UI of [diskOS](https://github.com/b0hemia/diskos).

## Build in Docker

`tools/disco setup` fetches the ready-built compiler. This builds the same compiler from its source instead, which takes a while the first time:

```sh
docker build -t diskos-ui-builder .                                  # from this folder
docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/src" diskos-ui-builder
```

## Troubleshooting

- **`musl` / SQLite `fcntl64` errors:** this is a **toolchain mismatch**, not a flag problem. The
  bundled `sqlite3.c` compiles cleanly against the pinned musl mipsel GCC 11.2.0 (verified with and
  without `_GNU_SOURCE` / `_FILE_OFFSET_BITS=64`). If your cross-compiler errors on `fcntl64`, it's a
  different/mixed toolchain - use the Docker builder above, which pins the working one. (Note the
  Makefile compiles `sqlite3.c` with a **dedicated rule** that omits `_GNU_SOURCE`; keep that if you
  build by hand.)
- **`Makefile:NN: *** missing separator`:** a recipe line (the command under a rule) must start with a
  real **Tab**, not spaces - an editor or a copy-paste turned the leading Tab into spaces. Re-indent
  that line with a single Tab.

## License
- **This UI:** GPL-3.0-or-later - [`COPYING`](COPYING). (c) diskOS contributors.
- **LVGL 9.2.2** (vendored in `lvgl/`): MIT - [`licenses/LICENSE-LVGL-MIT.txt`](licenses/LICENSE-LVGL-MIT.txt).
  Enabled LVGL-bundled helpers: **TJpgDec** (JPEG decode, BSD-style (c) ChaN) and **qrcodegen**
  (QR codes, MIT (c) Project Nayuki) - texts in the repo `licenses/` (`LICENSE-TJpgDec.txt`, `MIT-qrcodegen.txt`).
- **SQLite amalgamation** (`sqlite3.c/.h`): public domain.
- **jsmn** (`jsmn.h`): MIT (Serge Zaitsev).
- **md5, RFC 1321** (`md5.c`): public domain (Alexander Peslyak).
- **Optional Disco Music fonts:** Inter Semibold and Nunito Bold, pre-rendered at 30/22 px. Sources, OFL licenses and regeneration instructions: [fonts/nowplaying](fonts/nowplaying/README.md).
- **Embedded fonts** (generated glyph arrays), all under the SIL Open Font License 1.1:
  - **Montserrat** - Latin UI text - [`licenses/OFL-1.1-Montserrat.txt`](licenses/OFL-1.1-Montserrat.txt)
  - **Source Han Sans** - Japanese and basic Chinese (`font_ja_16.c`, `font_ja_20.c`, `font_ja_28.c`, made by `tools/gen_japanese_font.py`) - [`licenses/OFL-1.1-SourceHanSans.txt`](licenses/OFL-1.1-SourceHanSans.txt)
  - **Noto Sans** - Latin-extended / Greek / Cyrillic glyphs (`font_intl_14.c` .. `font_intl_20.c`) - [`licenses/OFL-1.1-NotoSans.txt`](licenses/OFL-1.1-NotoSans.txt)
  - **Font Awesome 4.7.0** - UI + weather icon glyphs (`font_icons_20.c`, `font_icons_28.c`, `font_weather16.c`, `font_weather20.c`) - [`licenses/OFL-1.1-FontAwesome.txt`](licenses/OFL-1.1-FontAwesome.txt)
  - **IBM Plex Mono** (SemiBold/Bold) - "something" theme text (`font_mono_*.c`); converted under the name `diskos_mono`
    because the licence reserves the name "Plex" - [`licenses/OFL-1.1-IBMPlexMono.txt`](licenses/OFL-1.1-IBMPlexMono.txt)
  - **Doto** (weight 700, square dots) - "something" theme titles and date (`font_dot_*.c`), converted as `diskos_dot` - [`licenses/OFL-1.1-Doto.txt`](licenses/OFL-1.1-Doto.txt)
  - **Inter** (SemiBold) - hi-fi theme text (`font_hifi_*.c`) - [`licenses/OFL-1.1-Inter.txt`](licenses/OFL-1.1-Inter.txt)
  - **DSEG7 Classic** (Bold) - hi-fi theme clock and time counters (`font_hifi_*.c`), converted without the name (Reserved Font Name "DSEG") - [`licenses/OFL-1.1-DSEG.txt`](licenses/OFL-1.1-DSEG.txt)
  - **JetBrains Mono** (Medium / ExtraBold) - terminal theme text and clock (`font_term_*.c`) - [`licenses/OFL-1.1-JetBrainsMono.txt`](licenses/OFL-1.1-JetBrainsMono.txt)
  - **Space Grotesk** (Medium / Bold) - bauhaus theme text, titles and clock (`font_bauh_*.c`) - [`licenses/OFL-1.1-SpaceGrotesk.txt`](licenses/OFL-1.1-SpaceGrotesk.txt)
  - **IBM Plex Sans** (Medium) - blueprint theme text (`font_blue_*.c`), converted without the name (Reserved Font Name "Plex") - [`licenses/OFL-1.1-IBMPlexSans.txt`](licenses/OFL-1.1-IBMPlexSans.txt)
  - **Nunito** (Bold / ExtraBold) - stone theme text and clock (`font_stone_*.c`) - [`licenses/OFL-1.1-Nunito.txt`](licenses/OFL-1.1-Nunito.txt)
  - **Courier Prime** (Regular / Bold) - zine theme text and clock (`font_zine_*.c`) - [`licenses/OFL-1.1-CourierPrime.txt`](licenses/OFL-1.1-CourierPrime.txt)
  - **Rubik Glitch** (Regular) - zine theme titles (`font_zine_*.c`) - [`licenses/OFL-1.1-RubikGlitch.txt`](licenses/OFL-1.1-RubikGlitch.txt)

The "something" theme is an independent design; it is not affiliated with or endorsed by Nothing Technology Limited.

All bundled components are permissive or public-domain and GPL-compatible.
