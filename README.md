<h1 align="center">diskOS Disco!</h1>

<p align="center">
  <b>Your Disc, your music, your way. Happy listening!</b><br>
  A touch interface for the round screen of the FiiO Snowsky Disc. Disco 5 runs on
  <a href="https://github.com/olegantonyan/discfw">discfw</a>, an open-source system for the player.
</p>

<p align="center">
  <a href="https://zmd22.github.io/diskos-disco/"><img src="docs/img/disco.webp" width="440" alt="Ring, Peek and Tide on the Disc, moving: a sun travels around the cover, strips follow the music, water rises with the song, and the volume runs through all three"></a><br>
  <sub>Ring, Peek and Tide. The whole film is on the <a href="https://zmd22.github.io/diskos-disco/">website</a>.</sub>
</p>

<p align="center">
  <a href="https://github.com/zmd22/diskos-disco/releases/tag/v5.5.1"><img alt="Disco! 5.5.1" src="https://img.shields.io/badge/Disco!-5.5.1-B36BFF?style=flat-square"></a>
  <a href="https://github.com/olegantonyan/discfw"><img alt="Runs on discfw 1.0.2" src="https://img.shields.io/badge/runs_on-discfw_1.0.2-4AD8FF?style=flat-square"></a>
  <img alt="Status: experimental" src="https://img.shields.io/badge/status-experimental-FFB45A?style=flat-square">
  <a href="ui/COPYING"><img alt="UI GPL-3.0-or-later" src="https://img.shields.io/badge/UI-GPL--3.0--or--later-62F28C?style=flat-square"></a>
</p>

<p align="center">
  <a href="https://zmd22.github.io/diskos-disco/"><b>Website</b></a> ·
  <a href="https://github.com/zmd22/diskos-disco/releases/tag/v5.5.1"><b>Download</b></a> ·
  <a href="docs/INSTALL.md"><b>Install</b></a> ·
  <a href="docs/INSTALL.md#update">Update</a> ·
  <a href="docs/DISCO_TOUR.md">Tour</a> ·
  <a href="docs/README.md">All docs</a> ·
  <a href="CHANGELOG.md">Changelog</a>
</p>

> [!CAUTION]
> Disco is a hobby project, provided as-is with no warranty. Installing replaces the player's system. Back up your music first.
> Not affiliated with FiiO, Snowsky or Ingenic.

> [!IMPORTANT]
> **Coming from Disco 4? Please move to Disco 5.** You flash it once over USB, with [discfw's flasher](docs/INSTALL.md) and a cable. It can't be installed
> from the SD card or with the Disco 4 apps for Windows and Linux. After that, updates come over Wi-Fi.
> Disco 4.0.0 keeps working, but it's no longer supported: new versions and fixes are for Disco 5 only.
> [What changes, and what you lose](docs/SWITCH_TO_DISCFW.md)

## What's new in Disco 5

**It runs on [discfw](https://github.com/olegantonyan/discfw) instead of FiiO's firmware.** discfw is an open-source system for the Snowsky Disc
by Oleg Antonyan. FiiO's closed player is replaced by [MPD](https://www.musicpd.org/), and the parts below the interface can now be read, changed and fixed.

| You get | You give up |
|---|---|
| Updates over Wi-Fi, straight from the Disc | DSD, SACD and DTS files |
| aptX and aptX HD built in, next to LDAC, AAC and SBC | The gain switch |
| Gapless playback, always on | AirPlay, DLNA and Roon |
| A USB DAC that works as soon as you connect it | FiiO's phone app |
| One program and one file to install, no signing keys | FiiO's interface as a second choice |

[Why, and everything that changes](docs/SWITCH_TO_DISCFW.md)

**New in 5.5.1:** one volume for the Disc and Bluetooth headphones. The buttons on both change it. [How it works](docs/BLUETOOTH.md#one-volume)

**New in 5.5:** Bluetooth headphones that connect by themselves get sound, downloads from a network share are faster, and an artist's albums are sorted by
year. A lot of old code is gone, too. [What improved, and how](docs/IMPROVEMENTS_5.5.md)

**New in 5.4: [Ring](docs/themes/ring.md).** The cover is a planet, and a sun travels around it from the start of the song to its end. The light on the cover
follows it. Drag the sun to move in the song.

<p align="center">
  <img src="docs/img/ring.webp" width="800" alt="Ring: a song from sunrise to sunset, the menu, albums, Quick Settings, volume and standby">
</p>

**[Peek](docs/themes/peek.md)** shows the cover through strips that move with the music, on three main screens.

<p align="center">
  <img src="docs/site/peek/peek.gif" width="800" alt="Peek's three main screens moving with the music: Middle, Spotlight and Curtain">
</p>

**Two more themes in Disco 5:** [Tide](docs/themes/tide.md), where the song, the volume and the battery are water, and [Blink](docs/themes/blink.md), where the
Disc is a face with the cover in its eyes.

<p align="center">
  <img src="docs/img/tide.webp" width="800" alt="Tide: Now Playing in four colour pairs, the menu, albums, Quick Settings and volume">
</p>

<p align="center">
  <img src="docs/img/blink.webp" width="800" alt="Blink: Now Playing, menu, Quick Settings as teeth, volume and lists">
</p>

**And:** a better queue with Play next, smoother screens in every theme, and much less memory for large libraries.
Release notes: [5.5.1](docs/releases/v5.5.1.md) (one volume with Bluetooth headphones, your codec also when they connect by themselves) · [5.5.0](docs/releases/v5.5.0.md) (headphones that connect by themselves, faster network share downloads, albums by year, a big cleanup) · [5.4.1](docs/releases/v5.4.1.md) (new Disc Shelf, network share downloads that continue) · [5.4.0](docs/releases/v5.4.0.md) (Ring, screensavers for every theme, new weather, easier to read Zune, Sendspin Out) · [5.3.1](docs/releases/v5.3.1.md) (Mix, playlists that vary, Peek's moving volume, many fixes) · [5.3.0](docs/releases/v5.3.0.md) (Peek, Japanese in every theme, new music found while charging, experimental Smart Playlists) · [5.2.0](docs/releases/v5.2.0.md) (one new Braun, colours and gestures in Tide, charging settings, tagging by mood with one push, tighter menus) · [5.1.0](docs/releases/v5.1.0.md) (Album Roulette with your own covers, clearer Immersive, new Wi-Fi, Bluetooth and Shade, gestures in Dunkel, corrected DAC filters) · [5.0.5](docs/releases/v5.0.5.md) (deleted songs leave the library) · [5.0.4](docs/releases/v5.0.4.md) (sorted menus, new equalizer with PEQ, better search) · [5.0.3](docs/releases/v5.0.3.md) (mirror ball fix) · [5.0.2](docs/releases/v5.0.2.md) (GIF screensaver, new Up Next, better battery times) · [5.0.1](docs/releases/v5.0.1.md) (clearer text) · [5.0.0](docs/releases/v5.0.0.md)

## What you get

- **Twelve themes:** [Dunkel](docs/themes/dunkel.md) (the default), Tide, Blink, [Peek](docs/themes/peek.md), Disco, Zune, Graphite, [Braun](docs/themes/braun.md), Null, Squash, [Ring](docs/themes/ring.md) and Stone.
- **A library built around artwork:** albums as a list, a wall of covers or Coverflow; Wheel scrolling; A–Z jumps.
- **Search** that doesn't mind missing accents or punctuation: "beyonce" finds Beyoncé.
- **Smart Playlists** (highly experimental), offline: songs and albums that sound like the one you're hearing. Off by default; turn it off again at any time, or never use it. [More](docs/SMART_PLAYLISTS.md)
- **An equalizer** with five simple faders or up to ten parametric bands (PEQ), and ten presets of your own.
- **Immersive mode:** a spinning record, CD or cover, with lyrics that light up word by word.
- **Gestures:** Dunkel, Tide, Peek and Ring can swap their buttons for text that you swipe and tap.
- **Built-in apps:** Listening Stats, SongSphere (push a cover towards a mood, then play that mood), Album Roulette (a wheel made of your own covers), Disc Shelf, Boomshine and Cat Dash. Weather is built in too.
- **Screensavers:** your theme's own, six more styles in every theme, or your own GIFs.
- **Charging your way:** a limit from 50 to 100%, gentler charging, and a pause when the battery gets warm.
- **[Music Assistant](https://www.music-assistant.io/)** plays through the Disc over Wi-Fi, and the Disc can play on Music Assistant's speakers (Sendspin, experimental).
- **Formats:** FLAC, ALAC, WAV, AIFF, APE, WavPack, MP3, AAC, Ogg Vorbis, Opus and WMA.

Take the [tour](docs/DISCO_TOUR.md) for more.

## Install

You need a Disc with FiiO's V2.57 firmware (Disco 4 on top is fine), a USB-C data cable and a computer with Windows, macOS or Linux.

1. Download the Disco image, **[discfw-disco-5.5.1.squashfs](https://github.com/zmd22/diskos-disco/releases/download/v5.5.1/discfw-disco-5.5.1.squashfs)** ([release page](https://github.com/zmd22/diskos-disco/releases/tag/v5.5.1)).
2. Download [discfw's flasher](https://github.com/olegantonyan/discfw/releases/latest). Start it, choose **Install** and **Use an image file**, and pick the image.
3. Turn the Disc off, hold **Volume Down**, connect the cable, and let go after 3 seconds. The screen stays black.
4. When the flasher says it's done, unplug the cable and hold **Power** for about 6 seconds.

Your music, library, playlists and Disco settings stay. Enter your Wi-Fi password and pair your headphones again.

**[Full guide with troubleshooting](docs/INSTALL.md)**

**Updating:** Settings › System › Update Disco, over Wi-Fi. On 5.0.3 or older: Settings › System › Maintenance › Update Disco.
**Going back:** the same flasher puts FiiO's firmware back with **Restore stock firmware**.

Disco 4, no longer supported, is still there: [release 4.0.0](https://github.com/zmd22/diskos-disco/releases/tag/v4.0.0) and
[its instructions](https://github.com/zmd22/diskos-disco/tree/v4.0.0#install).

## Known limits

- **Tested on one Disc,** with FiiO's V2.57 kernel. [What was tested](docs/DISCFW_PROGRESS.md#where-it-stands)
- Battery life with Disco 5 hasn't been measured yet.
- MPD sometimes reacts to a skip, seek or pause up to 1.5 seconds late.
- The images aren't signed. Downloads are checked with SHA-256.
- FiiO's kernel, boot loader and radio firmware stay, so the player isn't fully open source.
- Choose the time zone yourself; Automatic does nothing.
- Covers are cached only when the SD card has at least 500 MB free.
- Scripts: Latin, Greek, Cyrillic, Thai, Korean, Japanese and common Chinese. No right-to-left or Indic scripts.

## Build it yourself

[Build the image](docs/DISCFW.md#build) · [UI source](docs/UI.md) · [Working on Disco](CLAUDE.md) · [Contributing](CONTRIBUTING.md)

## Thanks

- **[Oleg Antonyan](https://github.com/olegantonyan)** and contributors for **[discfw](https://github.com/olegantonyan/discfw)**: the system, the
  flasher and the updater Disco 5 is built on. [More](docs/SWITCH_TO_DISCFW.md#thanks)
- **[b0hemia](https://github.com/b0hemia/diskos)** for diskOS, which Disco began as: the reverse engineering, the installer up to Disco 4 and the base
  UI. [Support b0hemia on Ko-fi](https://ko-fi.com/b0hemia).
- **[namastecoconut-imagined](https://github.com/namastecoconut-imagined/diskos-disco-zune)** for the original Zune theme Disco's is built on.
- **diskOS and Disco contributors** for reports, testing and patches, and
  **[ingvarr777](https://github.com/ingvarr777)** for Ogg Opus support.
- **[MPD](https://www.musicpd.org/)**, BlueZ, BlueALSA, **[LVGL](https://lvgl.io)**, SQLite, jsmn, musl, Inter, Montserrat, Font Awesome and everything in
  [NOTICE.md](NOTICE.md).
- **Dieter Rams** and the Braun SK4, the inspiration for the Braun theme.
- FiiO / Snowsky for the hardware (no affiliation).

Early commits by "disco" are the maintainer ([zmd22](https://github.com/zmd22)) under a misconfigured email.

## License

Scripts and docs: **MIT** ([LICENSE](LICENSE)). [ui/](ui/): **GPL-3.0-or-later** ([COPYING](ui/COPYING)).
Third-party: [NOTICE.md](NOTICE.md), [licenses/](licenses/).

> [!WARNING]
> Don't share the `diskos_*.bin` images the Disco 4 installer builds; they contain FiiO's root filesystem.
