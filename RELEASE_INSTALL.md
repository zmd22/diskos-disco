# Install diskOS Disco! 4

> **This is about Disco 4,** which keeps working but is no longer supported. Disco 5 is a one-time flash over USB:
> [Install Disco 5](https://github.com/zmd22/diskos-disco/blob/main/docs/INSTALL.md)

Disco is a hobby project, provided as-is with no warranty. Back up your music and keep the stock backup the installer
makes. Not affiliated with FiiO or Snowsky.

This package contains Disco's interface (`mq_ui`), its build record, the documentation and licences. It is not an
installer by itself, and contains no FiiO firmware, music, keys or account data.

## New install

Start from FiiO's stock firmware **V2.57**, not from upstream diskOS or another build (restore stock first). You also
need FiiO's V2.57 firmware ZIP and a USB data cable.

- **Windows:** download `diskOS-Disco-for-Windows.zip` from the release page, extract it and run `diskOS-Disco.exe`
  (experimental). [Windows guide](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/WINDOWS.md)
- **Linux:** install the Fedora or Arch package (experimental,
  [Linux guide](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/LINUX.md)), or use the command line from the
  source ([README](https://github.com/zmd22/diskos-disco/blob/v4.0.0/README.md#install)).
- **macOS:** command line, using upstream's Apple Silicon flash tools.
  [macOS guide](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/MACOS.md)

After installing:

- **Starts in FiiO's interface?** An old "Default UI: Stock" choice survived the flash. Hold **Volume Up** at
  power-on, then set **Settings › System › Controls › Default UI** to **diskOS**.
  [Flashing and switching](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/SWITCHING.md)
- **Coming from another diskOS build?** If anything misbehaves, use **Settings › System › Maintenance › Reset diskOS
  Settings** (keeps music, Wi-Fi, Bluetooth, EQ and audio settings). Restoring stock doesn't clear diskOS data.

## Already running Disco

Install 4.0.0 from the SD card: sign `mq_ui` with your keys, copy the six files to `diskos-update/` on the card and
choose **Settings › System › Maintenance › Update from SD Card**.
[Updating](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/UPDATING.md)

Versions older than 1.4.1 need one reflash first, because the 1.4.1 boot fixes can't be delivered by SD update.

## What's new

- **4.0.0:** Dunkel, a modern, efficient design and the new default theme: Now Playing is home, menus slide up from
  the bottom, and you swipe, double-tap or hold the cover to skip, pause or show the clock. New installs start in
  Dunkel; updates keep your theme. USB-C out is in every theme's Working mode list.
- **3.7.2:** the screensaver shows the working mode (USB DAC, BT DAC with the phone's song, AirPlay, USB storage; #36
  by @powahbeng); no more black screen after pressing power on a screen that had turned itself off (#37 by
  @ericklv); cover art in more Opus and Ogg files.
- **3.7.1:** fixes Back, the Quick Settings pull-down and the Home swipe after an Immersive shortcut was used in
  3.7.0.
- **3.7.0:** shortcuts from Immersive to the Queue, Search and Quick Settings; a Back swipe in Search in every theme;
  the real sample rate in USB DAC mode (#34 by @powahbeng); Ogg Opus and Vorbis cover art (#35 by @mean-ui-thread).
- **3.6.1:** Graphite, a monochrome LCD-style theme with a White, Grey or Amber backlight (#31 by @ericklv).
- **3.6.0:** progressive lyrics (#29 by @Grippy98) and Cat Dash (#26 by @ericklv).

Every earlier release is in the [changelog](https://github.com/zmd22/diskos-disco/blob/v4.0.0/CHANGELOG.md).

Built-in apps include [Disc Shelf](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/DISC_SHELF_INSTALL.md)
(downloads from Navidrome or SMB3), [Album Roulette](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/ALBUM_ROULETTE_INSTALL.md),
Boomshine and Cat Dash. Add them to your menu in **Settings › Display**. Bluetooth codecs and aptX are experimental:
[Bluetooth guide](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/BLUETOOTH.md).
