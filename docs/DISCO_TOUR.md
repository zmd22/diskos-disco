# Disco tour

A quick look around Disco 5. [discfw](SWITCH_TO_DISCFW.md) and MPD handle the audio underneath; Disco is everything you see and
touch. Every setting is listed in [Settings](DISPLAY_SETTINGS.md).

## Getting around

Two gestures work in every theme:

- **Swipe in from the left edge** to go back.
- **Pull down from the top** for Quick Settings. With the **Shade** style, the first pull shows what's playing on three
  quarters of the screen, and pulling further opens Quick Settings.

Each theme reaches the main menu its own way: Dunkel's sheet that slides up from Now Playing, Disco's edge shard and
navigation circle, Null's side menu, Squash's launcher, Zune's main menu, Graphite's single list and Braun's Home
keys.

## Themes

Choose one in **Settings › Display › Theme**. Light or dark, accent colours, fonts and shortcuts are under
**Settings › Display** too. A fresh install starts in Dunkel; an update keeps the theme you had.

| Theme | |
|---|---|
| **Dunkel** | Modern, efficient design: near-black, clean type and one accent from the cover. Now Playing is home and menus slide up from the bottom. The default. [More](themes/dunkel.md) |
| **Tide** | Every amount is water: the song, the volume, the battery. Two colours, chosen by the cover or by you. New in 5.0. [More](themes/tide.md) |
| **Blink** | The Disc is a face: the cover in its eyes, the title in its mouth, the tongue is the progress. Its skin follows the cover. New in 5.0. [More](themes/blink.md) |
| **Peek** | The cover shows through strips that open and close with the music. Three main screens, two colours chosen by the cover or by you. [More](themes/peek.md) |
| **Disco** | Colour and artwork from the album you're playing, with a navigation circle on the edge. |
| **Zune** | Big flowing type and an accent colour of your choice. By namastecoconut-imagined. [More](themes/zune.md) |
| **Graphite** | A monochrome LCD look in the ChicagoFLF font. In Light, pick a White, Grey or Amber backlight. By ericklv. |
| **Braun** | Inspired by Dieter Rams: a wall-clock Home, a radio dial for the song, round keys with lamps and one orange accent. [More](themes/braun.md) |
| **Null** | Pixel type and electric palettes, always dark. [More](themes/null.md) |
| **Squash** | Big type and easy touches. [More](themes/squash.md) |
| **[Ring](themes/ring.md)** | The cover is a planet, and a sun on its orbit shows how far the song is. Its light changes the cover, and levels are phases of the moon. |
| **Stone** | The original theme, still available. |

## Now playing

Tap the song title for the track menu: Favourite, Lyrics, Album, Artist, View queue, Info, add to Queue and add to
Playlist. (Dunkel's track menu is a sheet with the same core actions, plus Shuffle and Repeat.)

**Lyrics** come from your files first and can be looked up online. With **Progressive lyrics** on (the default),
lines glide into place and words light up as they're sung. Tap a line to jump to it.

**[Immersive](IMMERSIVE_CONTROLS.md)** fills the screen with a spinning record, CD or the cover, with lyrics on top.
Tap it for the controls; small arrows at the edges then open the Queue, Search and Quick Settings.

## Library

Browse songs, artists, albums, genres, favourites, history, playlists and folders. Show albums as a list, a wall of
covers or Coverflow, and let lists scroll as a **Wheel** that curves around the centre row. Jump through long lists
with the A–Z keys or the letter wheel.
An artist's albums run from the oldest to the newest by their year tag; those without one come last. After updating from 5.4.1 or older, run **Rescan Library** once for this.

**Search** ignores accents and punctuation: "beyonce" finds Beyoncé, "acdc" finds AC/DC. The words can be spread over title, artist and album. The
songs that fit best come first, artists are in order of most songs, and Search remembers what you looked for.

**Queue** and **Up Next** are different: the Queue holds songs you added yourself; Up Next is what the player would
play anyway after the current song, such as the rest of the album. Up Next shows your queued songs
first, marked *Queued*. When they have played, your album, playlist or shuffle goes on where it was. **Play next** puts a song at the front of the Queue.

**Smart Playlists** are highly experimental and off by default: songs and albums that sound like the one you're hearing. Turn them on or off in
**Settings › Library**, or never use them. The first scan of your songs is slow, but only happens once, and the playlists work long before it ends. [More](SMART_PLAYLISTS.md)

## Sound and connections

- **Sound:** an [equalizer](DISPLAY_SETTINGS.md#equalizer) with five simple faders or up to ten parametric bands, ten presets of your own, DAC filter, ReplayGain, balance and a volume limit.
- **Bluetooth:** each pair of headphones gets its best codec, including aptX and aptX HD
  ([more](BLUETOOTH.md)). Song Info shows the codec in use. The Disc and the headphones share one volume, and the buttons on both change it.
- **USB DAC:** connect one and the sound moves to it.
- **Working mode** turns the Disc into a USB DAC, a Bluetooth receiver, a card reader, a Music Assistant player (Sendspin In), or a source for Music Assistant's speakers (Sendspin Out).
- **Wi-Fi** is used for weather, online covers and lyrics, Disc Shelf and Last.fm scrobbling (beta). See
  [Privacy](PRIVACY.md) for exactly what goes where.
- **Music Assistant:** Sendspin (experimental) makes the Disc a player in Music Assistant, or plays the Disc's own music on Music Assistant's speakers.

## Screen and power

Set the screensaver and screen-off delays in **Settings › Display › Screensaver & lock**. **Lock on timeout** there stops
pocket touches from waking a screen that turned itself off. **Idle Power-off** is in **Settings › Battery & power**; it never kicks in while
music is playing or the Disc is charging. **Charging**, on the same page, has a limit from 50 to 100 %, gentler charging and a
heat limit ([more](DISPLAY_SETTINGS.md#charging)). The **Sleep timer** in **Settings › Playback** pauses or switches off after a set time.

In USB DAC, Bluetooth DAC or USB storage mode, the screensaver shows the mode instead of the last song.

**Screensaver style** on the same page offers Cover, Analog, Minimal, Digital, Vinyl and Ring next to the theme's own, in every theme.

Want something livelier? **Settings › Display › Screensaver & lock › Screensaver GIF** plays a mirror ball or your own GIFs
([more](DISPLAY_SETTINGS.md#display)).

## Apps

| App | |
|---|---|
| **Weather** | Now and the next few hours. |
| **Listening Stats** | Your week, month and year in music. |
| **SongSphere** | Push a cover towards a mood, or tap the mood, and it's tagged. Pick a mood and play it. Mood is in every song, album and artist menu, also for several at once, and Moods is in the Library. |
| **Album Roulette** | Spin a wheel made of your album covers and let chance pick the next album. |
| **Disc Shelf** | Downloads music from Navidrome or an SMB3 share ([setup](DISC_SHELF_INSTALL.md)). |
| **Boomshine** | A chain-reaction game. |
| **Cat Dash** | An endless runner: tap to jump, swipe down to duck. |

All apps are built in. Every theme's main menu has **Apps**, next to Settings. You can also add single apps to your theme's menu or Shortcuts in **Settings › Display › Menus & gestures**.

## Help and updates

**Settings › System › Help** has a gesture guide and can bring back the first-use hints. **Settings › System › About** shows the
version you're running. New versions install over Wi-Fi: see [Update](INSTALL.md#update).
