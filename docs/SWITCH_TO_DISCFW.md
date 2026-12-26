# Why Disco runs on discfw

[README](../README.md) · [Install and update](INSTALL.md) · [How it's built](DISCFW.md) · [What was tested](DISCFW_PROGRESS.md) · [discfw](https://github.com/olegantonyan/discfw)

Up to version 4, Disco was a new interface on top of FiiO's SnowSky firmware, installed with the tools from
[diskOS](https://github.com/b0hemia/diskOS). Disco 5 runs on [discfw](https://github.com/olegantonyan/discfw), an open-source system for the
Snowsky Disc by Oleg Antonyan. The themes, the library and the apps stay. The player, Bluetooth, Wi-Fi and updates underneath them are new.

**On this page:** [What changes underneath](#what-changes-underneath) · [Why](#why) · [What you lose](#what-you-lose) ·
[What you gain](#what-you-gain) · [Moving from Disco 4](#moving-from-disco-4) · [Where it stands](#where-it-stands) ·
[Thanks](#thanks)

## What changes underneath

| | Disco 4 on FiiO's firmware | Disco 5 on discfw |
|---|---|---|
| Interface | Disco | Disco |
| Player | FiiO's `mq_player`, closed source | [MPD](https://www.musicpd.org/) |
| Bluetooth | FiiO's, plus Disco's own add-on for aptX | BlueZ and BlueALSA, run by discfw |
| Buttons, screen, Wi-Fi, power | FiiO's player and scripts, and Disco | discfw's service `discsys` |
| System files | FiiO's, with a small patch | discfw's, built from source |
| Boot loader, kernel, recovery system | FiiO's | FiiO's, unchanged |

**It isn't fully open source yet.** FiiO's Linux 4.4 kernel stays, and at every start discfw loads four kernel modules and
the Wi-Fi and Bluetooth chip's firmware from the Disc's own recovery partition. None of these files are in the Disco image.
discfw is working on a current Linux kernel to replace FiiO's; that isn't released.

## Why

FiiO's player is a closed program. Disco could send it commands, but it couldn't fix it, and it had to work around
whatever a FiiO update changed. That is why Disco 4 needs exactly V2.57. On discfw the player and the services around it can
be read, changed and fixed.

### Faster

discfw's author measured these on a Disc, with discfw's own interface:

| | FiiO V2.57 | discfw |
|---|---|---|
| Starting or skipping a track | waits in steps of 1 second | 30–50 ms at the same sample rate, about 300 ms when it changes |
| Processor time for decoding an MP3 | about 8.7 % of one core | about 2 % of one core |

Disco uses the same player, but these times haven't been measured with Disco on top. There is one known exception:
MPD sometimes notices a skip, seek or pause late, by up to 1.5 seconds.

### Leaner

- **A much smaller system.** The Disco image is about 30 MB. FiiO's V2.57 system image is 80.6 MB, before Disco is
  even added. discfw 1.0.2 by itself is 26.7 MB.
- **One of everything.** FiiO's services no longer run next to Disco's. For example, Disco 4 carries its own copy of BlueALSA to
  add aptX and swaps it with FiiO's; discfw has every codec in one.
- **Less battery current.** discfw's author compared both on one Disc, with the screen and Wi-Fi off and Bluetooth on but not
  connected:

  | | FiiO V2.57 | discfw | Difference |
  |---|---|---|---|
  | Playing an MP3 album | 112 mA | 100 mA | 11 % less |
  | Stopped or paused, DAC on | 106 mA | 74 mA | 30 % less |
  | Stopped or paused, DAC off | 84 mA | 66 mA | 21 % less |

  Those runs used discfw's own interface. **Battery life with Disco hasn't been measured yet.** Method and causes:
  [discfw's battery page](https://github.com/olegantonyan/discfw/blob/master/docs/BATTERY.md).

### Better

Gapless playback is always on, aptX and aptX HD are built in, a USB DAC takes over the sound when you connect it, and problems
below the interface can now be fixed instead of worked around. The full list is under [What you gain](#what-you-gain).

### Easier to install and update

| | Disco 4 | Disco 5 |
|---|---|---|
| **To install, you need** | FiiO's V2.57 firmware ZIP, the installer and, for later updates, your own signing keys | [discfw's flasher](https://github.com/olegantonyan/discfw/releases/latest) and one image file |
| **Firmware it goes on** | V2.57 only | V2.57; the flasher also accepts V2.73, not tried with Disco yet |
| **Installing takes** | 20 to 30 minutes, including building the image on your computer | 1 to 2 minutes of writing |
| **To update** | Sign the new version with your keys, copy six files to the SD card, install, restart, play music for about three minutes | **Update Disco** on the Disc, over Wi-Fi |
| **An update replaces** | Only the interface; a change to the system needs a new flash | The whole system, interface included |
| **If the new version doesn't run** | Goes back to the previous one | Goes back to the previous one, before anything is written over it |
| **To go back to FiiO** | Restore the backup made during install | The flasher downloads FiiO's own file and restores it; no backup needed |

Installing uses the chip's own USB mode, as before. That mode doesn't depend on what is on the Disc, so you can flash again even
if the screen stays black.

One thing is weaker for now: Disco 4 checks a signature made with your keys. The discfw images **aren't signed**. Downloads are
protected by HTTPS and a SHA-256 checksum from the same release.

## What you lose

These came with FiiO's player, or have no counterpart in Disco on discfw. If you depend on one, Disco 4.0.0
keeps working, but it's no longer supported and gets no new versions.

| Gone | Notes |
|---|---|
| **DSD, SACD and DTS files** | They don't play. PCM formats do: FLAC, ALAC, WAV, AIFF, APE, WavPack, MP3, AAC, Ogg Vorbis, Opus and WMA. |
| **DSD in USB DAC mode** | PCM only. |
| **Gain switch** (high, low) | |
| **DLNA, Roon Ready and QPlay** | |
| **FiiO's phone app** (FiiO Control) | |
| **AirPlay** | discfw has an AirPlay 2 receiver, but Disco doesn't offer it. Since 5.3.0 it's left out of the image, which keeps updates small. |
| **LDAC from a phone to the Disc** | Bluetooth DAC mode has SBC, AAC, aptX and aptX HD. LDAC from the Disc to headphones is still there. |
| **Play Through Folders** | |
| **Automatic time zone** | Choose the zone yourself. The clock still sets itself over Wi-Fi. |
| **FiiO's interface as a second choice** | No Default UI setting and no Volume Up at power-on. Going back to FiiO means flashing. |
| **Updates from the SD card** | Updates need Wi-Fi. Without it, flash the new image over USB. |

On a Disc that never ran FiiO's player, the ten equalizer presets are Disco's own approximations of FiiO's. A library that comes
from FiiO's firmware or Disco 4 keeps its presets.

## What you gain

- **Updates over Wi-Fi**, from GitHub or from your own computer.
- **aptX and aptX HD** without the experimental switch. The Disc picks the best codec the headphones have (aptX HD, aptX, AAC,
  SBC), or you choose one. LDAC is used only when you choose it.
- **USB DACs:** the sound moves to the DAC as soon as you connect it. There is no mode to switch.
- **Gapless playback**, always on.
- **A better queue.** Queued songs start right after the current one, then your album, playlist or shuffle goes on. **Play next** puts a
  song at the front.
- **Music Assistant (Sendspin)** plays through the Disc's normal output, no longer through FiiO's AirPlay, and has its own Working mode.
- **A system that can be changed.** Player, Bluetooth and services come from source code, so a bug there can be fixed here or
  reported to discfw or MPD.

## Moving from Disco 4

**Disco 4.0.0 keeps working, but it's no longer supported:** new versions and fixes are for Disco 5 only, so please move over. You flash once over USB. The
SD card update and the Disco 4 apps can't do it. The [install steps](INSTALL.md) are the same from FiiO's firmware and from Disco 4. The flasher checks FiiO's kernel and
recovery system, which Disco 4 doesn't touch, so you don't have to restore FiiO's firmware first.

| | After the switch |
|---|---|
| Music, covers and lyrics on the SD card | Stay |
| Library, favourites and playlists | Stay; Disco reads the same database |
| Theme and Disco's settings | Stay |
| Wi-Fi | Enter the password again |
| Bluetooth headphones | Pair them again |
| Music Assistant | Set up Wi-Fi first; you may have to pair the Disc again |
| Your `diskos-keys` folder | Not used on discfw. Keep it in case you go back to Disco 4. |

**Going back to Disco 4:** restore FiiO's firmware with the flasher, then [install Disco 4](https://github.com/zmd22/diskos-disco/blob/v4.0.0/README.md#install)
as if new. That needs V2.57: a Disc that has been updated to V2.73 can't run Disco 4.

### On your network

What Disco itself sends is in [Privacy and network use](PRIVACY.md). This is what the move changes:

- FiiO's player no longer runs, and neither do its update check, time zone lookup, DLNA, AirPlay, Roon and QPlay.
- **Update Disco** asks GitHub for the newest build when you open it.
- The clock is set from `pool.ntp.org`.
- **MPD apps can control the player over your network only if you allow it:** Settings › Connectivity › MPD Remote Control, off by
  default. When it is on, anyone on the same network can control playback on port 6600, without a password.
- SSH runs, but only accepts a password while Debug Mode is on; otherwise it needs a key you put on the Disc.

## Where it stands

**Confirmed on a real Disc** (one Disc, FiiO's V2.57 kernel): installing, playback, Wi-Fi, updating over Wi-Fi, pairing Bluetooth headphones, Music
Assistant with its address typed in, and a library of 28,000 songs.

**Not confirmed yet:** battery life, which codec headphones get and how it sounds, finding Music Assistant by itself, sound through a USB DAC, the
Working modes for a computer or phone, and the V2.73 kernel.

[What was tested](DISCFW_PROGRESS.md) lists every version, the results and what is still open.

## Thanks

**Thank you to [Oleg Antonyan](https://github.com/olegantonyan), the author of
[discfw](https://github.com/olegantonyan/discfw), and to everyone who has contributed to it.** discfw is the foundation of this
version: the system image, the MPD setup and its patches, the Bluetooth and Wi-Fi handling, power management, the flasher and the
updater that goes back by itself are their work. So are the measurements on this page and the hardware notes that made this
possible. They published all of it under the GPL, documented in unusual detail.

If you like what runs underneath Disco, [give discfw a star](https://github.com/olegantonyan/discfw), and try it with its own
interface too: it is a complete firmware in its own right. Disco is a separate project, so report problems with it
[here](https://github.com/zmd22/diskos-disco/issues), not to discfw.

**And thank you, still, to [b0hemia and diskOS](https://github.com/b0hemia/diskOS).** Disco began as a version of diskOS, and its
interface is still built on it. discfw credits diskOS as well: its flasher uses diskOS's work to write to the Disc over USB.

discfw is licensed under GPL-3.0-or-later, and so is Disco's interface. Details and sources are in [NOTICE](../NOTICE.md#discfw).
