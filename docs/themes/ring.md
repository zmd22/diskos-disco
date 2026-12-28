# Ring

The cover is a planet, and a song is its day.

![Ring: a song from sunrise to sunset, the menu, albums, Quick Settings, volume and standby](../img/ring.webp)

Pick it in **Settings › Display › Theme**. It replaces the old Ring theme, which had a separate Home screen.

## The look

- **A sun on an orbit.** It rises at the bottom left when a song starts, stands on top in the middle and sets at the bottom right. The way it has
  come is drawn in its colour, so the orbit shows how far the song is.
- **Daylight on the cover.** Golden in the morning and in the evening, brightest at noon. The cover never starts or ends in the dark.
- **Shadows.** The buttons throw a small shadow away from the sun: long when it's low, short at noon.
- **Menus** lie on the same cover, blurred and dark, with the sun still moving along the edge.
- **Moon phases show levels:** brightness and the sleep timer in Quick Settings, the volume, and the battery in standby.
- The colours come from the cover, or from one **Accent colour**. A song without a cover gets a planet with bands of cloud.
- Always dark: there is no light version.

## Now Playing

| To… | Do this |
|---|---|
| Skip | **Swipe the cover**, or use the buttons. |
| Play or pause | Use the play button, or **double-tap the cover**. |
| Move in the song | **Take the sun and drag it** along its orbit. The time shows in place of the title. |
| Open the track menu | Tap the **title**. |
| Open the menu | **Swipe up** from the lower half. |
| See what plays next | **Swipe in from the right edge.** |
| Quick Settings | **Pull down** from the top. |
| Weather | Tap the **clock**. |

**Ring settings › Controls › Gestures** hides the buttons. Then you can also swipe title and artist to skip and double-tap them to play or
pause. Holding them does what **Title hold** is set to. **Daylight** off keeps the cover in the light of noon.

## Quick Settings

Seven moons. The one in the middle is the brightness: drag up or down on it. The others are six items you choose, at first **Wi-Fi**, **Bluetooth**,
**Equalizer**, **Sleep**, **Modes** and **Settings**. A full moon is on, dark glass is off. Tap to switch, hold to open the settings. Drag on
**Sleep** to set the minutes.

## What it costs

The light on the cover is worked out again every two seconds, on a coarse grid that is then spread over the picture. In between only the pixels
around the sun are drawn, once a second. Nothing moves while the music is paused.

Counted with the Disc's own build in an emulator: about 6 million instructions a second for the whole interface while a song plays, against 14
for Tide in the same test. On a real Disc the interface used 1.2 % of one of the two processor cores (54 seconds on Now Playing, screen on),
and 25 % on average, 67 % at the most, while someone was busily tapping, dragging and skipping for 90 seconds. The volume screen draws only the
part of the moon that changes.

In the settings files Ring is preset 8 and its keys start with `ring_`. The code is in `ui/themes/ring/`.
