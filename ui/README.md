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
- **LVGL 9.2.2** (vendored in `lvgl/`): MIT - [`licenses/MIT-LVGL.txt`](../licenses/MIT-LVGL.txt).
  Enabled LVGL-bundled helpers: **TJpgDec** (JPEG decode, BSD-style (c) ChaN) and **qrcodegen**
  (QR codes, MIT (c) Project Nayuki) - texts in the repo `licenses/` (`LICENSE-TJpgDec.txt`, `MIT-qrcodegen.txt`).
  Files that `lv_conf.h` switches off (other platforms' drivers, GPUs, unused libraries and font sizes) are left out. To switch one on,
  take its files from the [9.2.2 release](https://github.com/lvgl/lvgl/tree/v9.2.2).
- **SQLite amalgamation** (`sqlite3.c/.h`): public domain.
- **jsmn** (`jsmn.h`): MIT (Serge Zaitsev).
- **md5, RFC 1321** (`md5.c`): public domain (Alexander Peslyak).
- **Optional Disco Music fonts:** Inter Semibold and Nunito Bold, pre-rendered at 30/22 px. Sources, OFL licenses and regeneration instructions: [fonts/nowplaying](fonts/nowplaying/README.md).
- **Embedded fonts** (generated glyph arrays), all under the SIL Open Font License 1.1:
  - **Montserrat** - Latin UI text - [`licenses/OFL-1.1-Montserrat.txt`](../licenses/OFL-1.1-Montserrat.txt)
  - **Source Han Sans** - Japanese and basic Chinese (`font_ja_16.c`, `font_ja_20.c`, `font_ja_28.c`, made by `tools/gen_japanese_font.py`) - [`licenses/OFL-1.1-SourceHanSans.txt`](../licenses/OFL-1.1-SourceHanSans.txt)
  - **Noto Sans** - Latin-extended / Greek / Cyrillic glyphs (`font_intl_14.c` .. `font_intl_20.c`) - [`licenses/OFL-1.1-NotoSans.txt`](../licenses/OFL-1.1-NotoSans.txt)
  - **Font Awesome 4.7.0** - UI + weather icon glyphs (`font_icons_20.c`, `font_icons_28.c`, `font_weather16.c`, `font_weather20.c`) - [`licenses/OFL-1.1-FontAwesome.txt`](../licenses/OFL-1.1-FontAwesome.txt)
  - **Doto** (weight 700, square dots) - Null's larger date and time (`themes/null/fonts/font_dot_28.c`, enlarged into `themes/null/font_null_music.c`) - [`licenses/OFL-1.1-Doto.txt`](../licenses/OFL-1.1-Doto.txt)
  - **Inter** (SemiBold) - Braun's titles (`themes/braun/font_braun_ui_24.c`) - [`licenses/OFL-1.1-Inter.txt`](../licenses/OFL-1.1-Inter.txt)
  - **Nunito** (Bold / ExtraBold) - stone theme text and clock (`font_stone_*.c`) - [`licenses/OFL-1.1-Nunito.txt`](../licenses/OFL-1.1-Nunito.txt)

All bundled components are permissive or public-domain and GPL-compatible.
