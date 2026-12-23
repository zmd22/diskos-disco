<h1 align="center">diskOS Disco!</h1>

<p align="center">
  <b>Your music. Your kind of Disco.</b><br>
  A touch interface for the round screen of the FiiO Snowsky Disc, built on
  <a href="https://github.com/b0hemia/diskos">b0hemia's diskOS</a>.
</p>

<p align="center">
  <img src="docs/site/dunkel-400.jpg" width="1000" alt="Dunkel, the default theme in 4.0: Now Playing and the track menu">
</p>

<p align="center">
  <a href="https://github.com/zmd22/diskos-disco/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/zmd22/diskos-disco?label=Disco!&color=B36BFF&style=flat-square"></a>
  <img alt="Firmware V2.57" src="https://img.shields.io/badge/firmware-V2.57-4AD8FF?style=flat-square">
  <img alt="Status: experimental" src="https://img.shields.io/badge/status-experimental-FFB45A?style=flat-square">
  <a href="ui/COPYING"><img alt="UI GPL-3.0-or-later" src="https://img.shields.io/badge/UI-GPL--3.0--or--later-62F28C?style=flat-square"></a>
</p>

<p align="center">
  <a href="https://zmd22.github.io/diskos-disco/"><b>Website</b></a> ·
  <a href="https://github.com/zmd22/diskos-disco/releases/latest"><b>Download</b></a> ·
  <a href="#install"><b>Install</b></a> ·
  <a href="#updates-from-the-sd-card">Update</a> ·
  <a href="docs/DISCO_TOUR.md">Tour</a> ·
  <a href="docs/README.md">All docs</a> ·
  <a href="CHANGELOG.md">Changelog</a>
</p>

> [!CAUTION]
> Disco is a hobby project, provided as-is with no warranty. An interrupted flash can brick the Disc, so back up your
> music and keep the stock backup the installer makes. Not affiliated with FiiO, Snowsky or Ingenic.

> [!NOTE]
> **Coming next: Disco on [discfw](https://github.com/olegantonyan/discfw).** A development preview already runs on this
> open-source system instead of FiiO's firmware, and is planned to become Disco! 5. This page describes Disco 4.0.
> [Why, and what changes](docs/SWITCH_TO_DISCFW.md) · [Progress](docs/DISCFW_PROGRESS.md)

## What you get

- **Dunkel, the new default theme:** modern, efficient design. Near-black, clean type, one accent colour from the
  cover, and menus that slide up from Now Playing. [More](docs/themes/dunkel.md)
- **Nine more themes:** Disco, Zune, Graphite, Braun 2.0, Null and Squash, plus the classic Ring, Braun and Stone.
- **A library built around artwork:** albums as a list, a wall of covers or Coverflow; Wheel scrolling; A–Z jumps.
- **Immersive mode:** a spinning record, CD or cover, with lyrics that light up word by word.
- **Built-in apps:** Weather, Listening Stats, SongSphere, Album Roulette, Disc Shelf, Boomshine and Cat Dash.
- **Bluetooth** with SBC, AAC, LDAC and aptX / aptX HD ([experimental](docs/BLUETOOTH.md)).
- **Updates from the SD card**, signed with your own keys, with automatic rollback if something goes wrong.

FiiO's own player still handles the audio underneath; Disco is everything you see and touch. Take the
[tour](docs/DISCO_TOUR.md) for more.

**New in 4.0:** **Dunkel**, a modern, efficient design and the new default theme. Now Playing is home; swipe up for
the menu, in from the right for Next up, and swipe or double-tap the cover to skip or pause. Every theme's Working mode
list now includes USB-C out. [Release notes](docs/releases/v4.0.0.md)

## Install

You need:

- a Disc on **FiiO firmware V2.57**: stock, not upstream diskOS or another build ([how to go back](#going-back)),
- FiiO's V2.57 firmware ZIP, `SNOWSKY_DISC_update_20260909_v257.zip`,
- a USB data cable, plugged straight into the computer (no hub),
- about 30 minutes.

| Your computer | How |
|---|---|
| **Windows 11** | Download **[diskOS-Disco-for-Windows.zip](https://github.com/zmd22/diskos-disco/releases/latest/download/diskOS-Disco-for-Windows.zip)**, extract it and run `diskOS-Disco.exe`. [Windows guide](docs/WINDOWS.md) |
| **Linux** | Install the Fedora or Arch package from the [latest release](https://github.com/zmd22/diskos-disco/releases/latest), or use the command line below. [Linux guide](docs/LINUX.md) |
| **macOS** | Command line. [macOS guide](docs/MACOS.md) |

The Windows and Linux apps are experimental. Already running Disco? [Update from the SD card](#updates-from-the-sd-card)
instead.

### Command line (Linux)

From the release source or a clone (`payload/mq_ui` is prebuilt):

```sh
sh ui/tools/owner-keys/diskos-keys.sh          # once: make your update keys in ./diskos-keys/ (optional, recommended)
cp diskos-keys/diskos-root.pub.pem payload/
./install.sh                                   # once: set up this computer
./diskos-installer install \
  --firmware SNOWSKY_DISC_update_20260909_v257.zip \
  --variant public \
  --ui payload/mq_ui \
  --ota-key payload/diskos-root.pub.pem         # leave this out if you made no keys
```

When asked, put the Disc in flash mode: switch it off, hold **Volume Down** and plug in USB. The screen stays black;
that's normal. If you made keys, check that the `ota: ON … key sha256` line matches
`sha256sum payload/diskos-root.pub.pem` before you answer `y`. Always use `--variant public`; `dev` turns off USB
storage.

Without keys, Disco works, but you can't install updates from the SD card later. Keep the `diskos-keys` folder
private and backed up: it's the only way to sign updates for your Disc.

## Updates from the SD card

Once Disco is installed, new versions go on through the SD card. No reflashing.

1. **Make a signed update.** Use the Update tab in the Windows or Linux app, or the command line:
   `sh ui/tools/owner-keys/diskos-sign.sh path/to/mq_ui 4.0.0` (writes `./diskos-update/`).
2. **Copy the six files** into `diskos-update/` at the root of the SD card, overwriting the old ones.
3. **On the Disc:** **Settings › System › Maintenance › Update from SD Card › Update**, then restart.

The new version starts on trial. Play music for a few minutes (or tap **Keep**) and it stays; if it fails, the Disc
goes back to the previous version by itself. Details and troubleshooting: [Updating](docs/UPDATING.md).

## Known limits

- FiiO firmware V2.57 only.
- **Boots into FiiO's screen after installing?** A "Default UI: Stock" choice from before survived the flash. Hold
  **Volume Up** at power-on, then set **Settings › System › Controls › Default UI** to **diskOS**.
- **Odd behaviour after trying another diskOS build?** **Settings › System › Maintenance › Reset diskOS Settings**
  (keeps music, Wi-Fi, Bluetooth and audio settings).
- **FiiO's screen appears out of nowhere?** Disco stopped; restart the Disc. The reason is in
  `/usr/data/diskos_boot.log`.
- Covers are cached only when the SD card has at least 500 MB free.
- Scripts: Latin, Greek, Cyrillic, Thai, Korean, Japanese and common Chinese. No right-to-left or Indic scripts.
- No over-the-air updates: use the SD card or reinstall.
- Bluetooth codecs are experimental; press Play after switching headphones. No aptX Adaptive or Lossless.
  [More](docs/BLUETOOTH.md#known-limits)

## Going back

- **Switch to FiiO's interface:** **Settings › System › Controls › Default UI › Stock**. Holding **Volume Up** at
  power-on boots the other one, once.
- **Remove Disco:** the Restore tab in the apps, or `./diskos-installer restore-stock`. This flashes back the backup
  made during install. Windows keeps it in `%LOCALAPPDATA%\diskOS-Disco\backup`; copy it somewhere safe.
- What stays and what goes in each case: [Flashing and switching](docs/SWITCHING.md).

## Build it yourself

[UI source and build](docs/UI.md) · [Build and test workflow](docs/DEV_WORKFLOW.md) · [Contributing](CONTRIBUTING.md)

## Thanks

- **[namastecoconut-imagined](https://github.com/namastecoconut-imagined/diskos-disco-zune)** for the original Zune
  theme Disco's is built on.
- **[b0hemia](https://github.com/b0hemia/diskos)** for diskOS: the reverse engineering, installer, boot and recovery
  chain, signed updates and the base UI. [Support b0hemia on Ko-fi](https://ko-fi.com/b0hemia).
- **[Oleg Antonyan](https://github.com/olegantonyan)** and contributors for
  **[discfw](https://github.com/olegantonyan/discfw)**, the open-source system the
  [next Disco](docs/SWITCH_TO_DISCFW.md#thanks) is built on.
- **diskOS and Disco contributors** for reports, testing and patches, and
  **[ingvarr777](https://github.com/ingvarr777)** for Ogg Opus support.
- **[LVGL](https://lvgl.io)**, SQLite, jsmn, musl, Inter, Montserrat, Font Awesome and everything in
  [NOTICE.md](NOTICE.md).
- **Dieter Rams** and the Braun SK4, the inspiration for the Braun themes.
- FiiO / Snowsky for the hardware (no affiliation).

Early commits by "disco" are the maintainer ([zmd22](https://github.com/zmd22)) under a misconfigured email.

## License

Installer, scripts and docs: **MIT** ([LICENSE](LICENSE)). [ui/](ui/): **GPL-3.0-or-later** ([COPYING](ui/COPYING)).
Third-party: [NOTICE.md](NOTICE.md), [SPL_SOURCE.md](SPL_SOURCE.md), [licenses/](licenses/).

> [!WARNING]
> Don't share the `diskos_*.bin` images the installer builds; they contain FiiO's root filesystem.
