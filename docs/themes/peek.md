# Peek

The cover shows only through strips, and the music opens and closes them.

![Peek: the three main screens, Quick Settings, volume and the menu](../img/peek.webp)

Pick it in **Settings › Display › Theme**.

## The look

- **Strips that follow the music.** Bass is on the left, treble on the right. When you pause, they open until the whole cover shows.
- **Two colours.** Text and background come from the cover, or from one of the same twelve mixes as in [Tide](tide.md), such as Peach & Blue
  or Black & White: **Peek settings › Colours**.
- **The same strips everywhere:** Quick Settings, volume, the battery on the screensaver, and the left edge of the menu.
- Always this one look: no light or dark, no accent colour, no progress shapes.

## Three main screens

**Peek settings › Main screen**:

| | |
|---|---|
| **Middle** | Eight strips open from the centre. The standard. |
| **Spotlight** | The cover is always there, toned down. The music lights it up from below. |
| **Curtain** | The strips hang from the upper edge and are the largest of the three. |

## Now Playing

| To… | Do this |
|---|---|
| Skip | **Swipe the cover**, or use the buttons. |
| Play or pause | Use the play button, or **double-tap the cover**. |
| Move in the song | **Drag along the line**, or tap a place on it. |
| Open the track menu | Tap the **title**. |
| Open the menu | **Swipe up** from the lower half. |
| See what plays next | **Swipe in from the right edge.** |
| Quick Settings | **Pull down** from the top. |
| Weather | Tap the **clock**. |

**Peek settings › Controls › Gestures** hides the buttons. Then you can also swipe title and artist to skip and double-tap them to play or
pause. Holding them does what **Title hold** is set to.

## Quick Settings

Five strips: **Wi-Fi**, **Bluetooth**, **brightness**, **one you choose** (the equalizer at first) and **Settings**. All show the cover. The button
at the foot of a strip is light when it's on and dark when it's off. Drag up or down in the middle one for brightness: the cover is toned down above
the level. Tap to switch, hold to open the settings. The battery is at the top. To change the fourth strip, remove it in
**Quick Items** and add another.

## Volume

Eight bars lie over the cover. As the volume rises, every other one slides up and the rest down, until the cover is open at the loudest; at 0 they
are shut. They are 80 % opaque, so the cover shows faintly through them.

## What it costs

The strips need the sound. A small library sits in front of discfw's equalizer and copies the music in a coarse form into memory, but only
while Peek shows moving strips; the sound itself goes on untouched. The theme works out the strips 30 times a second and draws only
the ends that moved.

Measured on one real Disc without touching it, as average use of one of its two cores by the interface. The songs differed between the two
runs, so small differences mean little:

| Main screen | 30 times a second (now) | 20 times a second (before) |
|---|---|---|
| Middle | 2.6 % | 1.6 % |
| Spotlight | 2.8 %, from 8 seconds only | 2.2 % |
| Curtain | 1.9 % | 2.1 % |

At 20 times a second the player itself took about 3 % on top, and the interface 15 MB of memory. What Peek costs in battery life hasn't been measured.

Strips stay open and still when **Moving strips** or screen animations are off, and while the sound can't be seen, for example when
it comes from Bluetooth receiver mode.

In the settings files Peek is preset 19 and its keys start with `peek_`. The code is in `ui/themes/peek/`, `ui/soundtap.c` (from sound to strips) and
`discfw/soundtap/` (the library).
