# Website

GitHub Pages serves `docs/` from `main`, so site changes go live when they reach `main`. The page is
`docs/index.html`, with `site.css` and `site.js` here; no build step and no external libraries.

## Layout

1. **Intro** with the latest release line.
2. **Themes:** one tab per theme. Each panel lists its screens as thumbnails, and Zune and Graphite add colour
   swatches. To add a screen, add a `data-shot` button: the panel's `data-pattern` turns it into a path
   (`{s}` = shot, `{v}` = variant). A swatch with `data-only` limits which shots exist for that variant.
3. **Library** cards, **Features** and built-in apps, the video, **Install** (first install, SD updates, going
   back), **Docs** links, credits.

When releasing, update the version in the header button, the news line, the install heading, the footer and the
`?v=` cache-busting query on `site.css` and `site.js`.

## Screenshots

Regenerate LVGL captures in a disposable Linux container (needs Pillow and DejaVu Sans):

```sh
make -C ui CROSS= host-render -j2
python3 tools/render-zune-site.py --allow-host-fixtures
```

Never run the host harness on a Disc: it overwrites `/usr/data/fiio/db/song.db` with sample data.

- Demo sleeves are original illustrations, not real covers. Keep it that way.
- Zune and library captures are from 3.2.2; their settings and revision are in `captures.json`.
- Graphite captures are from 3.6.1. Braun 2.0 previews (`screens/braun2-*.webp`) use preset 14; capture revision
  unrecorded.
- Site updates never touch firmware files.
