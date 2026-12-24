# Website

GitHub Pages serves `docs/` from `main`, so site changes go live when they reach `main`. The page is
`docs/index.html`, with `site.css` and `site.js` here; no build step and no external libraries.

## Layout

1. **Hero:** the name and a Disc in one line of water, in the colours of Tide's first pair. The Disc is placed so that the water in
   `tide/blue.webp` meets the water on the page (`--wl` in `site.css`). A new hero picture needs its water at the same height.
2. **Disco 4 owners:** 4.0.0 works but is no longer supported; one flash over USB, then Wi-Fi updates.
3. **The move to discfw:** the layers, what it brings, the battery measurements, what is lost.
4. **Tide and Blink,** each in its own look. Tide's buttons recolour the section; Blink's eyes follow the pointer.
5. **The other themes, features, install, thanks, docs.**

Speed and battery numbers are the discfw author's. Say so wherever they appear, and don't claim them for Disco without a measurement.

When releasing, update the version in the hero, the image link and the release links, the footer and the `?v=` query on `site.css`
and `site.js`. Link to a release by its tag: Disco 4 and 5 install differently.

## Pictures

- `tide/` and `blink/` are cut from renders of the real interface (test versions `f5fb452` and `b994aed`), not from the concept drawings.
- `disco-500.jpg` is the preview picture for links: the hero at 1600 × 900.
- Zune and library captures are from 3.2.2; their settings and revision are in `captures.json`. Graphite is from 3.6.1. `dunkel5-*` and `eq-*` are from 5.0.4;
  the older `dunkel-*` pictures belong to the 4.0.0 release notes, so leave them.
- Demo sleeves are original illustrations, not real covers. Keep it that way.

Regenerate Zune and library captures in a disposable Linux container (needs Pillow and DejaVu Sans):

```sh
make -C ui CROSS= host-render -j2
python3 tools/render-zune-site.py --allow-host-fixtures
```

Never run the host harness on a Disc: it overwrites `/usr/data/fiio/db/song.db` with sample data.

## Fonts

Gabarito and Baloo 2 (SIL OFL 1.1, texts in `licenses/`) are the typefaces of Tide and Blink. Monoton (`OFL-Monoton.txt`) is the
Disco! logo.
