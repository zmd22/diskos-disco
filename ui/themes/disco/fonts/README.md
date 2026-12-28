# Disco's font source

Outfit (weights 500 and 600, Latin and Latin Extended), Copyright 2021 The Outfit Project Authors, SIL Open Font License 1.1:
[`OFL-1.1-Outfit.txt`](../../../../licenses/OFL-1.1-Outfit.txt). The files come unchanged from the npm package `@fontsource/outfit`.

`ui/themes/disco/gen_fonts.py` converts them to `ui/themes/disco/font_disco_*.c` with lv_font_conv; the small sizes use the font's equal-width figures. Which
size stands for which text is in `type()` (`ui/themes/disco/theme.c`). Symbols and other alphabets come from the shared fallback fonts.
