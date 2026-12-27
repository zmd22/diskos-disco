# Website

GitHub Pages serves `docs/` from `main`, so site changes go live when they reach `main`. The page is
`docs/index.html`, with `site.css` and `site.js` here; no build step and no external libraries.

## Layout

The page is black, white and grey. All colour comes from the screens, and in the ball and the list no theme is
favoured: same size, alphabetical order, and the ball starts on a random one. Peek and Smart Playlists are the exception: they are the
stars and come first. **Readers own a Disc** and know FiiO's software, so never explain the hardware; say what Disco does and what it's like to use. Name the
feature and say what it does in ordinary sentences: no scene-setting ("Some evenings…"), no clipped drama, no clever headings, no slogans. Every claim has to be true.

1. **Hero:** the mirror ball (WebGL, in `site.js`). The half that faces you carries one theme, the half behind it the next. At rest the
   sphere is flat and the exact screen is shown. The flecks of light turn with it and take their tint from the screen. With reduced
   motion or without WebGL or JavaScript it is a still picture. Below it, Peek's three main screens as one GIF (`peek/`) over three rims drawn in CSS;
   phones get their own GIF, reduced motion and the Pause button a still picture.
2. **What changes on your Disc.**
3. **Peek,** with `peek/peek.gif` cut to one Disc and three buttons that move it. **Smart Playlists,** always marked as highly experimental, off by default and
   optional, with the slow first scan (`#scan`).
4. **More features:** Album Roulette (its rim turns), Immersive and Listening Stats large, the other features beside them. **Twelve themes. discfw underneath**
   with the battery measurements.
5. **Install,** with what is lost and the known limits. **Questions,** including Disco 4 owners (`#switch`). **Thanks and docs.**
6. **Happy listening!**

Speed and battery numbers are the discfw author's. Say so wherever they appear, and don't claim them for Disco without a measurement.

When releasing, update the version in the download button and its link, the release notes link, the footer and the `?v=` query on `site.css`
and `site.js`. Link to a release by its tag: Disco 4 and 5 install differently.

## Pictures

- `themes/` has Now Playing in all twelve themes, rendered from 5.0.5 (Braun, Disco and Tide from 5.2.0) with `host-render` and enlarged to 720 pixels.
- `themes/peek.webp` and the GIFs in `peek/` are from 5.3.0: 240 pictures from `host-render`, 30 a second, with `soundtap_levels()` reading a made-up
  song of 8 seconds that repeats. `peek/volume.webp` and `smart/mix.webp` are from 5.3.1. The other pictures in `peek/` and those in `smart/` are the interface in the simulator, with invented music.
- `tide/` and `blink/` are cut from renders of the real interface (test versions `f5fb452` and `b994aed`), not from the concept drawings.
- `big/` holds four pictures from `screens/` and `smart/`, enlarged to 720 pixels.
- `share.jpg` is the preview picture for links: the ball while it turns, at 1600 × 900.
- Zune and library captures are from 3.2.2; their settings and revision are in `captures.json`. Graphite is from 3.6.1. `dunkel5-*` and `eq-*` are from 5.0.4, `disco51-*` from 5.1.0, `disco52-*`,
  `tide52-*`, `braun-*` and `dunkel5-settings` from 5.2.0 (`disco52-charging` is the Disc's own program in the simulator);
  the older `dunkel-*` pictures belong to the 4.0.0 release notes, so leave them.
- Demo sleeves are original illustrations, not real covers. Keep it that way.

Regenerate Zune and library captures in a disposable Linux container (needs Pillow and DejaVu Sans):

```sh
make -C ui CROSS= host-render -j2
python3 tools/render-zune-site.py --allow-host-fixtures
```

Never run the host harness on a Disc: it overwrites `/usr/data/fiio/db/song.db` with sample data.

## Fonts

Instrument Sans (SIL OFL 1.1, text in `licenses/`) is used for all text. Monoton (`OFL-Monoton.txt`) is the Disco! logo.
