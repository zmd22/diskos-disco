# Settings

Every theme has the same seven settings categories, in the same order. What's inside depends on your theme: options that
don't apply are hidden, and options that need something else turned on first stay visible with a note saying why. On every
page the things you need most are at the top, things that belong together are next to each other, and the last place holds something you want to
find fast.

| Category | What's in it |
|---|---|
| **Display** | Brightness, Outdoor mode, Light / dark, Text & layout, Lyrics & Immersive, Screensaver & lock, Menus & gestures, *your theme* settings, Theme. |
| **Playback** | Play Mode, Resume Playback, Up Next, SongSphere, Sleep timer. |
| **Audio** | Equalizer, Max Volume, Balance, ReplayGain, DAC Filter, DRE, Working Mode. |
| **Library** | Rescan Library, Rescan When Charging, Import Playlists, Smart Playlists, Hide Duplicates, Artists, Library seek, Album track numbers, Artwork cache, Album View. |
| **Connectivity** | Wi-Fi, Sendspin, MPD Remote Control, Online services, Bluetooth, its codec and Shared BT Volume. See [Bluetooth](BLUETOOTH.md). |
| **Battery & power** | Battery details, Battery percentage, Charging (limit, skip it once, speed, heat limit), Idle Power-off, Restart, Shut down. |
| **System** | Update Disco, Language, Date & Time, Volume Keys, Help, Debug Mode, Reset Disco Settings, About. |

## Display

- **Light / dark:** Dark, Light or Auto. Auto is light from 07:00 to 19:00 and switches while the screen is off.
  Dunkel and Null are always dark. Tide and Peek have their own two colours, Blink its own skin.
- **Text & layout:** text size (in Dunkel, Tide, Blink, Peek and Disco it also sets how close the settings rows are), screen transitions, list motion and screen rotation.
- **Lyrics & Immersive:** **Progressive lyrics** (lines glide, words light up), **Estimate word timing** (word highlights for lyrics that only
  have line timings), and Immersive's style (Vinyl, CD or Cover), lyrics and circular control (Duration or Volume). See
  [Immersive](IMMERSIVE_CONTROLS.md).
- **Screensaver & lock:** the screensaver and screen-off delays; the screen-off delay starts after the screensaver delay.
  **Lock on timeout** (off by default): when the screen turns off by itself, it locks as if you'd pressed power. Touches won't wake it; one
  press will. When it's off, a tap wakes the screen.
- **Screensaver style** (also there, in every theme): **Theme** (the default) is the theme's own screensaver. **Cover** is the sharp cover with the time
  and the song, **Analog** a watch face, **Minimal** the time alone, **Digital** time, date, weather and battery, **Vinyl** a record with the cover as
  its turning label, **Ring** the song's progress round the clock. They use the theme's type and accent. Cover and Vinyl show the time while nothing
  plays. Vinyl keeps your brightness; the others are dimmed. A screensaver GIF comes before the style: turn it off to use one.
- **Screensaver GIF** (also there, off by default): plays a GIF instead of the screensaver. **Disco ball** is built in. Your own go in a folder
  called `Screensavers` on the SD card: up to 360 x 360 and 4 MB, and the first 30 are listed. Calm GIFs with few colours run smoothest; full-screen
  motion keeps the Disc busy. The screen keeps your brightness while a GIF plays, and Screen-off delay still turns it off. If a file can't be read,
  the chosen style shows. **Clock on GIF** (on by default) shows the time over it; the row is there once a GIF is chosen.
- **Menus & gestures:** what the main menu, Quick Settings and Shortcuts show, and what taps and holds do. **Quick Settings style** is Classic or
  Shade. With Shade, the first pull from the top shows what's playing (except on Now Playing itself) on three quarters of the screen; tap the cover or title
  to open the album. A second pull or the tab at its edge opens Quick Settings.
- ***Your theme* settings:** the theme's own options, such as its colours and what the music screen shows.
- **Theme:** Dunkel (the default), Tide, Blink, Peek, Disco, Zune, Graphite, Braun, Null, Squash, Ring or Stone.

**List motion** (Text & layout; Dunkel, Disco, Null and Squash) has four styles: Classic, Straight,
Disco and Wheel. Wheel enlarges and tints the rows around the centre while headers and buttons such as Play and
Shuffle stay put. Main library lists show how many items they hold.

## Equalizer

**Audio › Equalizer**, the same in every theme. The page shows the curve of the preset you hear; the arrows go to the next one, and the switch at the
bottom turns the equalizer on or off.

![The equalizer page](site/screens/eq-page.webp) ![Simple](site/screens/eq-simple.webp) ![PEQ](site/screens/eq-peq.webp)

- **Simple:** five faders, Bass, Warmth, Voice, Detail and Air.
- **PEQ:** up to ten bands. Drag a band on the graph, or set its frequency, gain (10 dB either way), Q and shape one by one: bell, low shelf,
  high shelf, low cut or high cut. Tap a value to type it.
- **Presets:** ten are built in, and ten are yours, with names you choose. Changing a built-in one makes a copy, so the original stays.
- You hear a change while you drag.

## DAC Filter

**Audio › DAC Filter** chooses the digital filter of the Disc's sound chip. The differences are small; you may not hear any. Since 5.1.0 every option sets the filter it
names; before, only **Fast LL** did. The default is **Slow LL**.

## Charging

![The Charging Limit slider](site/screens/disco52-charging.webp)

**Battery & power › Charging:**

- **Charging Limit:** 50 to 100 %, in steps of 5. Charging stops there. The Battery screen counts towards your limit.
- **Skip Limit Once:** charges to 100 % this time. The limit is back as soon as you unplug.
- **Charging Speed:** Normal is 1.3 A, Gentle is 0.6 A: slower, with less heat.
- **Heat Limit:** pauses charging while the battery is warmer than 40, 45 or 50 °C. It can be off.

When the battery runs empty, a 30 second countdown shows before the Disc switches off. Plug it in and it goes on.

## What each theme adds

| Theme | Its own options |
|---|---|
| **Dunkel** | Buttons or Gestures; progress as Linear or Arc; track times, clock and info; its own Quick Settings layout. Always dark, with the accent taken from the cover. No Shortcuts panel. [More](themes/dunkel.md) |
| **Tide** | Colours: from the cover, or one of twelve fixed mixes. Controls: Buttons or Gestures. Waves on or off; track times and clock. [More](themes/tide.md) |
| **Blink** | Blinking and Cover in the eyes, each on or off; clock. The cover picks its skin. [More](themes/blink.md) |
| **Peek** | Colours: from the cover, or one of twelve fixed mixes. Main screen: Middle, Spotlight or Curtain. Controls: Buttons or Gestures. Moving strips on or off; track times and clock. One free place in Quick Settings. [More](themes/peek.md) |
| **Disco** | Artwork-backed Now Playing; Buttons, Auto-hide or Gestures; text alignment and font; progress shape and colour; rim sheen; navigation on the right or left; List or Arc Quick Settings. |
| **Zune** | Dark, Light or Auto; accent colour; what the main icons and menu show; lock-screen content (Album Art or Clock Only) and clock tint. |
| **Graphite** | Dark, Light or Auto, with Outdoor just below; backlight (White, Grey or Amber, in Light); spectrum bars on Now Playing (turn them off to see the file format); its own Quick Settings items. |
| **Braun** | Dark, Light or Auto; Now Playing controls (Buttons or Gestures) and layout (Record or Radio); its own eight Quick Settings keys. The orange accent is fixed. |
| **Null** | Three palettes (Cyan/Yellow, Red/Lime, Matrix); its own Now Playing background, font and alignment; menu options; Text or Icons Quick Settings. Always dark, no custom accent. |
| **Squash** | Plain, Blur or Cover background; its own Now Playing font; playback state and mode indicators. No custom accent. |
| **Ring** | Controls, Daylight, clock and times. See [Ring](themes/ring.md). (The **Ring** Now Playing layout in other themes has nothing to do with the Ring theme.) |
| **Stone** | Its own appearance and Now Playing options. |

## Elsewhere

- **Library › Hide Duplicates** (on by default): in albums, a song that is also in another folder, such as a
  playlist folder, shows and plays once in its album. The copy in the folder with most of the album is the one that stays.
  Copies are recognised by artist, album, title, disc, track number and length. Songs, search, playlists, favourites
  and Browse Files still have every file.
- **Library › Smart Playlists** (highly experimental, off by default): playlists of songs that sound alike, and the scan they need. Switch it off at any
  time, or never use it. [More](SMART_PLAYLISTS.md)
- **Library › Album View:** albums as List, Wall or Coverflow.
- **Playback › Sleep timer:** how long, and whether to pause or switch off. This is separate from idle power-off.
- **Audio › Working Mode:** Playback, Sendspin In, Sendspin Out, USB storage, Bluetooth DAC and USB DAC.
- **Connectivity › Online services:** online covers, online lyrics, Auto-tag and weather.
- **Connectivity › MPD Remote Control** (off by default): lets MPD apps on your network control the player, without a password.
- **System › Update Disco:** see [Update](INSTALL.md#update).
- **System › Date & Time:** date, time and the 24-hour clock.
- **System › About:** version and build ID. **Device Info** there shows the model, the discfw version and the FiiO version underneath.
