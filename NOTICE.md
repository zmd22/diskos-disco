# Third-party components and licences

What Disco contains that others made, and under which licence. The full texts are in [`licenses/`](licenses/README.md).

Disco 4, up to release 4.0.0, also shipped an installer, flashing tools, an SSH server, separate apps and an aptX encoder. Their notices and their complete
corresponding source stay in the [tag `v4.0.0`](https://github.com/zmd22/diskos-disco/tree/v4.0.0) (`NOTICE.md`, `SPL_SOURCE.md`, `corresponding-source/`,
`spl-src/`, `src/usbboot/`, `ui/vendor/aptx/`). That tag must never be deleted.

## Unicode data used by progressive lyrics

The generated combining-mark ranges in `ui/lrc_estimate.h` use Unicode 16.0.0
general-category data (Mn, Mc and Me), obtained through Python's `unicodedata`.
Copyright © 1991-2026 Unicode, Inc. Distributed under the
[Unicode License V3](licenses/UNICODE-LICENSE-V3.txt).
The official notice is available at <https://www.unicode.org/license.txt>.

## The analysis for Smart Playlists

`diskos-sonic` (`sonic/`, a separate program on the Disc) contains the song analysis of
[bliss-audio](https://github.com/Polochon-street/bliss-rs) 0.14.0 by Polochon-street and contributors, **GPL-3.0-only**, changed as
[its README](sonic/bliss-audio/README.md) says, and is GPL-3.0-only as a whole. Its other Rust libraries, among them symphonia (MPL-2.0), are listed with their
licences in [`licenses/RUST-diskos-sonic.txt`](licenses/RUST-diskos-sonic.txt).

## Disco's own code

- **`ui/`**, the interface, is **GPL-3.0-or-later** (`ui/COPYING`, `licenses/GPL-3.0.txt`; (c) diskOS contributors).
- **`diskos-artdec`** (`ui/tools/diskos_artdec.c`), a small program that reads the cover out of a song, is part of it. It contains the unmodified
  `stb_image.h` v2.30 by Sean Barrett (MIT or public domain, your choice; text at the end of `ui/tools/stb_image.h`, version in
  `ui/tools/stb_image.VERSION`) and musl (MIT).
- **Scripts and docs** are **MIT**, `Copyright (c) 2026 diskOS contributors` ([LICENSE](LICENSE)).

The built `mq_ui` binary statically incorporates these third-party components, whose licences
apply to the shipped binary (and whose source ships in `ui/` / `ui/lvgl/`):

| Embedded in `mq_ui` | License | Text / source |
|---|---|---|
| **musl libc** (static C runtime) | MIT | `licenses/MIT-musl.txt`; source: https://musl.libc.org/ |
| **LVGL** (UI toolkit) | MIT | `licenses/MIT-LVGL.txt` |
| **GIF decoder repairs** (`ui/lvgl/src/libs/gif`), from [b0hemia's diskOS](https://github.com/b0hemia/diskOS) | GPL-3.0-or-later | `ui/COPYING` |
| **JSMN** (JSON parser) | MIT | `licenses/MIT-JSMN.txt` |
| **SQLite** (amalgamation) | Public domain | https://sqlite.org/copyright.html |
| **MD5** (Peslyak/Solar Designer) | Public domain | `ui/md5.c` |
| **QR Code generator** (Nayuki `qrcodegen`) | MIT | `licenses/MIT-qrcodegen.txt` |
| **dr_flac** 0.13.4 (FLAC decoding for MA Sendspin) | Public domain (Unlicense) or MIT-0 | text at the end of `ui/vendor/dr_flac/dr_flac.h` |
| **Monocypher** 4.0.2 (X25519, ChaCha20-Poly1305, SHA-512 for MA Sendspin's encryption and pairing) | BSD-2-Clause or CC0-1.0 | `licenses/BSD-2-Clause-CC0-Monocypher.txt`; unmodified source in `ui/vendor/monocypher/` |
| **TJpgDec** (tiny JPEG decoder, via LVGL) | BSD-style (ChaN) | `licenses/LICENSE-TJpgDec.txt` |
| **Montserrat** font (via LVGL built-in fonts) | SIL OFL 1.1 | `licenses/OFL-1.1-Montserrat.txt` |
| **Source Han Sans** (Japanese and basic Chinese fallback font, subset, converted as `font_ja`) | SIL OFL 1.1 | `licenses/OFL-1.1-SourceHanSans.txt` |
| **Noto Sans**, **Noto Sans Thai** (international, Vietnamese and Thai fallback fonts, subsets) | SIL OFL 1.1 | `licenses/OFL-1.1-NotoSans.txt` |
| **Noto Sans CJK KR** (Korean fallback font, subset) | SIL OFL 1.1 | `licenses/OFL-1.1-SourceHanSans.txt` |
| **IBM Plex Mono** (converted as `diskos_mono`; Reserved Font Name "Plex") | SIL OFL 1.1 | `licenses/OFL-1.1-IBMPlexMono.txt` |
| **Doto** (converted as `diskos_dot`) | SIL OFL 1.1 | `licenses/OFL-1.1-Doto.txt` |
| **Outfit** (converted as `font_disco`; its equal-width figures set as the default ones in the small sizes) | SIL OFL 1.1 | `licenses/OFL-1.1-Outfit.txt` |
| **Gabarito** (converted as `font_tide`) | SIL OFL 1.1 | `licenses/OFL-1.1-Gabarito.txt` |
| **Hanken Grotesk** (converted as `font_peek`) | SIL OFL 1.1 | `licenses/OFL-1.1-HankenGrotesk.txt` |
| **Jost** (converted as `font_ring`) | SIL OFL 1.1 | `licenses/OFL-1.1-Jost.txt` |
| **Baloo 2** (converted as `font_blink`) | SIL OFL 1.1 | `licenses/OFL-1.1-Baloo2.txt` |
| **Inter** (converted as `diskos_hifi_ui`) | SIL OFL 1.1 | `licenses/OFL-1.1-Inter.txt` |
| **DSEG7 Classic** (converted as `diskos_hifi_seg`; Reserved Font Name "DSEG") | SIL OFL 1.1 | `licenses/OFL-1.1-DSEG.txt` |
| **JetBrains Mono** (converted as `diskos_term`) | SIL OFL 1.1 | `licenses/OFL-1.1-JetBrainsMono.txt` |
| **Space Grotesk** (converted as `diskos_bauh`) | SIL OFL 1.1 | `licenses/OFL-1.1-SpaceGrotesk.txt` |
| **IBM Plex Sans** (converted as `diskos_blue_sans`; Reserved Font Name "Plex") | SIL OFL 1.1 | `licenses/OFL-1.1-IBMPlexSans.txt` |
| **Nunito** (converted as `diskos_stone`) | SIL OFL 1.1 | `licenses/OFL-1.1-Nunito.txt` |
| **Courier Prime** (converted as `diskos_zine`) | SIL OFL 1.1 | `licenses/OFL-1.1-CourierPrime.txt` |
| **Rubik Glitch** (converted as `diskos_zine_glitch`) | SIL OFL 1.1 | `licenses/OFL-1.1-RubikGlitch.txt` |
| **Font Awesome Free** glyphs (via LVGL `LV_SYMBOL_*`) | OFL 1.1 (fonts) + CC-BY 4.0 (icons) | `licenses/OFL-1.1-FontAwesome.txt`, `licenses/CC-BY-4.0.txt` |
| **Boomshine** game (built in since 1.5.0, `ui/boomshine/`) | MIT | `licenses/MIT-Boomshine.txt`, `ui/boomshine/NOTICE.md` |
| **DejaVu Sans** glyphs (Boomshine's text) | Bitstream Vera / DejaVu licence | `licenses/LICENSE-DejaVu.txt` |

## More fonts

Null's optional music typography includes Jersey 10, Pixelify Sans, Handjet and VT323
from the Google Fonts repository (SIL Open Font License 1.1). Font sources, exact
licence texts and the glyph generator are in `ui/fonts/null/jersey/`.

## Native Disc Shelf and libsmb2 (Disco 2.7.0)

Disc Shelf’s native integration is part of the GPL-3.0-or-later UI.

SMB3 uses libsmb2 6.3, upstream commit
`2bcb014b23a8c8cccf534eea8bda2fe5df453cfd`, under LGPL-2.1-or-later.
Unmodified corresponding source and upstream notices/licence texts are retained
in `ui/vendor/libsmb2/`; the compile recipe is `ui/tools/build_smb.py`.
The full tagged repository supplies the UI and library sources needed to rebuild
and relink this static executable; use the repository toolchain/build guide.
No SMB server, Kerberos or discovery utility is included in the firmware.

## Zune theme (Disco 3.0.0)

Original theme by **namastecoconut-imagined**: https://github.com/namastecoconut-imagined/diskos-disco-zune, integrated from commit `13821d6d024d6dfc90d6ac505ca7e4af94f4e256`. Credit covers the original Metro-inspired visual direction and implementation, including typography, home menu, music and library presentation. zmd22’s subsequent work adapts it to Disco and polishes legibility, spacing and shared controls. Existing file copyrights and licences are retained; the UI remains GPL-3.0-or-later.

Open Sans font sources and SIL Open Font License are retained under `ui/fonts/zune/` and `licenses/OpenSans-OFL.txt`. Website walkthrough artwork is generated geometric demo artwork from `tools/render-zune-site.py`; sample artist/album names illustrate the UI and do not imply endorsement. This unofficial fan theme is not affiliated with Microsoft.

## discfw

The Disco 5 images (`.squashfs`) are made from the released root
filesystem of **discfw 1.0.2** by Oleg Antonyan and contributors, licensed under **GPL-3.0-or-later**
(`licenses/GPL-3.0.txt`): https://github.com/olegantonyan/discfw, tag `1.0.2`. The packages in it (MPD, BlueZ, BlueALSA, BusyBox
and others) keep their own licences; `make br-legal-info` in discfw's source lists them.

Disco's changes to that filesystem are `discfw/rootfs.patch` and `discfw/overlay/`, and `discfw/build-image.sh` makes the image.
Disco's interface replaces discfw's own. The images contain none of FiiO's files: discfw reads those from the Disc's own recovery
partition. discfw's flasher is a separate program and is not distributed here.
