# Tide

Every amount is water. The song, the volume, the brightness, the sleep timer and the battery all fill the screen from below.

![Tide](../img/tide.webp)

Tide is new in Disco 5.0. Pick it in **Settings › Display › Theme**.

## The look

- **Two colours, chosen by the cover.** There are fourteen pairs, and the main colour of the cover picks one. A grey cover gets a
  quiet grey pair. Text and water are never closer than 5.6:1 in contrast.
- **Or one mix that stays**, whatever the cover is: Peach & Blue, Sky & Red, Orange & Plum, Yellow & Black, Lime & Violet, Mint & Magenta,
  Pink & Forest, Turquoise & Brown, Lilac & Petrol, Coral & Midnight, White & Black or Black & White. The first colour is above the water, the
  second is the water, which menus and lists are in too. Pick one in **Tide settings › Colours**.

  ![Lime & Violet](../site/screens/tide52-lime.webp)

- **One line of water** crosses each screen. What is above it shows the two colours the other way round, so text stays readable
  while the line passes through it.
- **Round, bold type** in Gabarito. Titles on Now Playing are as large as they fit, over up to three lines.
- No light or dark, no single accent colour, no progress bar and no blurred background.

## Now Playing

The water starts low and rises as the song plays. The cover floats on it, with the time below. While music plays the surface moves
a little; when it's paused, the water is still.

| To… | Do this |
|---|---|
| Move in the song | **Drag the cover up or down.** |
| Skip | **Swipe the cover**, or use the buttons. |
| Play or pause | Use the play button, or **double-tap the cover**. |
| Open the track menu | Tap the **song title**. |
| Open the menu | **Swipe up** from the lower half. |
| See what plays next | **Swipe in from the right edge.** |
| Quick Settings | **Pull down** from the top. |
| Weather | Tap the **clock**. |

### With gestures

**Tide settings › Controls › Gestures** hides the buttons. Title and artist stand a little lower and are the gesture field; the cover works as before.

| To… | Do this |
|---|---|
| Next song | **Swipe the text to the right.** |
| Previous song | **Swipe it to the left.** |
| Play or pause | **Double-tap the text.** The waves show whether it plays. |
| Open the track menu | Tap the text. It opens after a moment, in case a second tap follows. |
| Do what **Title hold** is set to | Hold the text. |

The text goes with your finger, and a large sign swims through the water at the bottom in the direction you swiped, with small bubbles
behind it. Play and pause rise from the bottom. Gestures on the cover show the same.

## Other screens

- **Lists:** the water sinks as you scroll, so its height shows how far down you are. Albums have their covers.
- **Quick Settings:** six bubbles around the brightness. Drag up or down in the middle one for brightness, and in Sleep for the timer.
- **Volume** fills the whole screen. Drag anywhere, tap to close.
- **Screensaver:** the clock, the song, and water as high as the battery is full.
- **Menus** are water that rises over the screen.

## Its own settings

**Settings › Display › Tide settings** has **Colours** (from the cover, or a fixed mix), **Controls** (Buttons or Gestures) and **Waves**
(off: the water stays flat, which saves a little battery). Options for bars, arcs, backgrounds and accents are hidden, because Tide has none of them.

In the settings files Tide is preset 17 and its keys start with `tide_`. The code is in `ui/tide.c`; the colour pairs are
`TIDE_PAIRS` in `ui/theme.c`. The fixed mixes are `TIDE_MIXES` in `ui/theme.h`, one line each with name and both colours.
