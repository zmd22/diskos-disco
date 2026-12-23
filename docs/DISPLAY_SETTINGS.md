# Settings

Every theme has the same seven settings categories. What's inside depends on your theme and firmware: options that
don't apply are hidden, and options that need something else turned on first stay visible with a note saying why.

| Category | What's in it |
|---|---|
| **Playback** | Play mode, Equalizer, Library seek, Resume playback, Artists grouping, Auto-tag, Play through folders, Up Next, SongSphere. |
| **Audio** | Working mode, Gain, DAC filter, ReplayGain, DRE, Gapless, Max volume, Balance, SPDIF output (where supported), DSD output (information only). |
| **Display** | Brightness, Theme, *your theme* settings, Light / dark, Immersive, Library appearance, Navigation, QS style, Text & layout. |
| **Connectivity** | Wi-Fi, Bluetooth and its codec, aptX, Quiet Wi-Fi for Bluetooth, MA Sendspin, Online services. See [Bluetooth](BLUETOOTH.md). |
| **System** | Language, Controls, Date & Time, Library management, Maintenance. |
| **Battery & power** | Details, Idle power-off, Lock on timeout, Restart, Screen-off delay, Screensaver delay, Shut down, Sleep timer, Battery percentage, Charging limit. |
| **Help** | How to, About, Interaction hints, Show hints again. |

**On the [discfw preview](DISCFW.md)** Gain, Gapless, DSD output, Play through folders and Default UI are gone, and so are aptX and Quiet
Wi-Fi for Bluetooth, which are built in there. Connectivity has **MPD Remote Control** (off by default): it lets MPD apps on your network
control the player, without a password. Maintenance has **Update Disco**, over Wi-Fi, instead of Update from SD Card.

## Display

- **Theme:** Dunkel (the default), Tide and Blink (both on discfw), Disco, Zune, Graphite, Braun 2.0, Null, Squash, Ring, Braun or Stone.
- ***Your theme* settings:** the theme's own options: Appearance, Music screen, Navigation, Quick Settings layout
  and Screensaver design, where the theme has them.
- **Light / dark:** Dark, Light or Auto. Auto is light from 07:00 to 19:00 and switches while the screen is off.
  Dunkel and Null are always dark. Tide has its own two colours, Blink its own skin.
- **Immersive:** style (Vinyl, CD or Cover), lyrics, and the circular control (Duration or Volume). See
  [Immersive](IMMERSIVE_CONTROLS.md).
- **Library appearance:** albums as List, Wall or Coverflow; track numbers in albums.
- **Navigation:** Quick Settings items, Shortcuts and how far you swipe for Back. Each theme's own menu and gestures
  are under *your theme* settings › Navigation.
- **QS style:** Classic or Shade. With Shade, the first pull from the top shows what's playing (except on Now
  Playing itself); a second pull or the handle opens Quick Settings.
- **Text & layout:** text size, rotation, transitions, and the two lyrics options: **Progressive lyrics** (lines glide,
  words light up) and **Estimate word timing** (word highlights for lyrics that only have line timings). The Now
  Playing title font is set per theme.

**List motion** (*your theme* settings › Navigation; Dunkel, Disco, Null and Squash) has four styles: Classic, Straight,
Disco and Wheel. Wheel enlarges and tints the rows around the centre while headers and buttons such as Play and
Shuffle stay put. Main library lists show how many items they hold.

## What each theme adds

| Theme | Its own options |
|---|---|
| **Dunkel** | Progress as Linear or Arc; track times, clock and info; its own Quick Settings layout. Always dark, with the accent taken from the cover. No Shortcuts panel. [More](themes/dunkel.md) |
| **Tide** | Playback buttons and Waves, each on or off; track times and clock. The cover picks its two colours. [More](themes/tide.md) |
| **Blink** | Blinking and Cover in the eyes, each on or off; clock. The cover picks its skin. [More](themes/blink.md) |
| **Disco** | Artwork-backed Now Playing; Buttons, Auto-hide or Gestures; text alignment and font; progress shape and colour; rim sheen; navigation on the right or left; List or Arc Quick Settings. |
| **Zune** | Dark, Light or Auto; accent colour; what the main icons and menu show; lock-screen content (Album Art or Clock Only) and clock tint. |
| **Graphite** | Dark, Light or Auto, with Outdoor just below; backlight (White, Grey or Amber, in Light); spectrum bars on Now Playing (turn them off to see the file format); its own Quick Settings items. |
| **Braun 2.0** | Dark, Light or Auto; Now Playing controls (Buttons or Gestures) and layout (Art left or Art on top); its own eight Quick Settings keys. The orange accent is fixed. |
| **Null** | Three palettes (Cyan/Yellow, Red/Lime, Matrix); its own Now Playing background, font and alignment; menu options; Text or Icons Quick Settings. Always dark, no custom accent. |
| **Squash** | Plain, Blur or Cover background; its own Now Playing font; playback state and mode indicators. No custom accent. |
| **Ring, Braun, Stone** | Their own appearance, Now Playing and screensaver options. (The **Ring** Now Playing layout in other themes has nothing to do with the Ring theme.) |

## Elsewhere

- **Connectivity › Online services:** online covers, online lyrics, the cover cache and weather.
- **System › Date & Time:** date, time and the 24-hour clock.
- **Battery & power:** the screen-off delay starts after the screensaver delay. The screensaver's look is under
  *your theme* settings › Screensaver.
- **Battery & power › Lock on timeout** (off by default): when the screen turns off by itself, it locks as if you'd
  pressed power. Touches won't wake it; one press will. When it's off, a tap wakes the screen.
- **Battery & power › Sleep timer:** how long, and whether to pause or switch off. This is separate from idle
  power-off.
- **Help › About:** version and build ID.
- **System › Maintenance:** Update from SD Card, Reset diskOS Settings and Debug Mode.

**DSD output** only shows what the player is doing; it isn't a Native / DoP / PCM switch. Gain, codec, power,
rotation and button settings appear only where the V2.57 firmware supports them.
