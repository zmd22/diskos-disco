# Blink

The Disc is a face. It looks at you through the cover, sings the song title and sticks its tongue out as far as the song has played.

![Blink](../img/blink.webp)

Blink is new in Disco 5.0. Pick it in **Settings › Display › Theme**.

## The look

- **The cover is in both pupils** and gives the skin its colour. There are nine: green, red, orange, yellow, teal, blue, purple, pink
  and grey for covers without colour. Dark text on the skin has a contrast of at least 6.5:1.
- **Text lives in the mouth**, white on a very dark green. The tongue, a warm red, marks what is chosen or playing.
- **Round, bold type** in Baloo 2.
- No light or dark, no accent colour to choose and no blurred background.

## Now Playing

While music plays the face is awake: it blinks every few seconds and now and then looks to a side. When it's paused, its eyelids hang.

| To… | Do this |
|---|---|
| Play or pause | **Tap the mouth.** |
| Next song | **Tap the eye on the right.** It winks. |
| Previous song | **Tap the eye on the left.** |
| Skip, the other way | **Swipe across the eyes**: right for next, left for previous. |
| Move in the song | **Drag the tongue.** The time shows under the title. |
| Open the track menu | **Hold the mouth.** |
| Full screen | **Hold an eye.** |
| Open the menu | **Swipe up** from the mouth. |
| See what plays next | **Swipe in from the right edge.** |
| Quick Settings | **Pull down** from the top. |
| Weather | Tap the **clock**. |

## Other screens

- **The menu** opens in the mouth, and the eyes look down at it. The song you're hearing sits on the tongue.
- **Quick Settings** are eight teeth: white is off, yellow is on. Hold one for its settings. Brightness is the line below.
- **Volume:** the louder, the wider the mouth and the smaller the pupils. Drag anywhere, tap to close.
- **Lists and settings** have a strip of skin with the title at the top.
- **Screensaver:** the face sleeps, with the clock, the date, the song and the battery.

## Its own settings

**Settings › Display › Blink settings › Music screen** has **Blinking** (off: the eyes stay still, which saves a little battery) and
**Cover in the eyes** (off: plain dark pupils). Options for bars, arcs, backgrounds and accents are hidden, because Blink has none of them.

In the settings files Blink is preset 18 and its keys start with `blink_`. The code is in `ui/blink.c`; the skins are `BLINK_SKINS`
in `ui/theme.c`. What Tide and Blink share is in `ui/own_theme.c`.
