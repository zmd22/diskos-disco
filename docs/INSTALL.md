# Install and update

[README](../README.md) · [What changes with discfw](SWITCH_TO_DISCFW.md) · [All docs](README.md)

This page is for Disco 5. The steps are the same from FiiO's firmware and from any earlier Disco.

**Coming from Disco 4?** Disco 5 is a one-time flash over USB. The SD card update and the Disco 4 apps for Windows and Linux can't install it. Disco 4.0.0
keeps working, but it's no longer supported, so please move over. From then on, updates come over Wi-Fi.

**On this page:** [You need](#you-need) · [Before you start](#before-you-start) · [Install](#install) · [First start](#first-start) ·
[Update](#update) · [Go back](#go-back) · [If something goes wrong](#if-something-goes-wrong)

## You need

- A Snowsky Disc with **FiiO V2.57**, with or without Disco 4 on it. discfw's flasher also accepts V2.73, but Disco 5 hasn't been
  tried on that. On an older version, install FiiO's update first.
- A computer with Windows 10 or later, macOS 12 or later, or Linux, and a USB-C **data** cable.
- Two files:
  - **The Disco image:** [discfw-disco-5.5.1.squashfs](https://github.com/zmd22/diskos-disco/releases/download/v5.5.1/discfw-disco-5.5.1.squashfs), from the [5.5.1 release](https://github.com/zmd22/diskos-disco/releases/tag/v5.5.1).
  - **discfw-flasher**, the program that writes it. It's made by discfw's author: [Windows and macOS](https://github.com/olegantonyan/discfw/releases/latest),
    Linux [x86_64](https://repositories.omnipackage.org/discfw-flasher/stable/install.html) or
    [aarch64](https://repositories.omnipackage.org/discfw-flasher/stable-aarch64/install.html).

You don't need FiiO's firmware ZIP, signing keys or a backup of the system.

## Before you start

- **Check [what you lose](SWITCH_TO_DISCFW.md#what-you-lose).** DSD, SACD and DTS files don't play on Disco 5, and AirPlay and the gain switch
  are gone.
- **Have your Wi-Fi password ready.** It isn't carried over, and neither are Bluetooth pairings.
- Your music, library, favourites, playlists and Disco settings stay. A copy of your music is a good idea anyway.

## Install

1. Start **discfw-flasher** and choose **Install**.
2. Select **Use an image file** and pick the Disco image. Don't choose the download option: that installs discfw with its own interface, not Disco.
3. Put the Disc in USB mode: turn it off, hold **Volume Down**, connect the cable, and let go after 3 seconds. The screen stays black; that's
   normal.
4. Wait until the flasher says it's done, 1 to 2 minutes. Don't unplug the cable before that.
5. Unplug the cable and hold **Power** for about 6 seconds.

On Windows the flasher asks to install Microsoft's WinUSB driver, which needs administrator rights. On Linux it may ask to install a rule for USB
access. Before it writes, it checks that the Disc has a FiiO kernel and recovery system it knows, and stops if not.

## First start

1. Put in the microSD card with your music (exFAT or FAT32). Disco adds it to the library.
2. **Wi-Fi:** Settings › Connectivity › Wi-Fi.
3. **Headphones:** Settings › Connectivity › Bluetooth. Pair them again.
4. **Clock:** it sets itself over Wi-Fi. Choose the time zone in Settings › System › Date & Time.
5. **Music Assistant,** if you use it: Settings › Connectivity › Sendspin. You may have to pair the Disc again.

A Disc without earlier Disco settings starts in the Dunkel theme. Change it in Settings › Display › Theme.

## Update

On the Disc: **Settings › System › Update Disco**. It needs Wi-Fi, and more than 40 % battery or a cable.
On 5.0.3 or older it is one level deeper: Settings › System › Maintenance › Update Disco.

The Disc downloads the new version, checks it, and starts it on trial. It becomes permanent only after it has run for 30 seconds without a crash.
Otherwise the Disc goes back to the version it had. Your settings and music aren't touched.

**After updating from 5.4.1 or older,** run Settings › Library › **Rescan Library** once. Disco then knows the year of each album and can sort an artist's albums by it.

**From a computer instead:** turn on Settings › System › Debug Mode (up to 5.0.3 in Maintenance there), which shows the Disc's address and a password. Then, from a copy of
this repository:

```sh
python3 discfw/send-update.py path/to/image.squashfs 192.168.1.50   # the address the Disc shows
```

**On a test version?** A Disc that has run a test build keeps getting test builds, and each release too. A new install gets releases only.

**Without Wi-Fi:** install the new image over USB, as above. Updates from the SD card were Disco 4 only.

## Go back

**To FiiO's firmware:** start discfw-flasher, choose **Restore stock firmware**, and do steps 3 to 5 of [Install](#install). The flasher downloads
FiiO's own file. Your music and FiiO's settings stay.

**To Disco 4** (no longer supported): go back to FiiO's firmware first, then follow the
[Disco 4.0 instructions](https://github.com/zmd22/diskos-disco/blob/v4.0.0/README.md#install). Disco 4 needs V2.57.

**To an earlier Disco 5 version:** install its image over USB, or send it from a computer. Test builds up to `b994aed` save no settings once a Disc
has more than 512 of them, which happens after trying many themes. **Reset Disco Settings** in Settings › System helps.

## If something goes wrong

| Problem | What to do |
|---|---|
| Black screen after installing | Hold **Power** for about 6 seconds. Still black? Install again: the USB mode is in the chip and works whatever is on the Disc. |
| The computer doesn't find the Disc | Turn it off completely, hold **Volume Down** first, then connect. Use a data cable, straight into the computer. |
| The flasher refuses the Disc | Its kernel or recovery system isn't one the flasher knows. Install FiiO's V2.57 or V2.73 update first. |
| The write stopped halfway | Start again from step 1. |
| discfw's own interface starts instead of Disco | The flasher downloaded discfw's image. Install again with **Use an image file**. |
| Update Disco says "Not enough space on the Disc" | The number is how many MB must be free, also where 5.2.0 and older say "missing". The space is on the Disc itself, not on the card. Installing over USB, as above, doesn't need it. |
| Update Disco says "Update failed" | The Disc keeps the version it had. Try again. On our Disc this happened once: a part of the Disc's memory was misread, and the second try worked. |
| Headphones are connected but silent | Update to 5.5.0 or later. If it still happens, disconnect them and connect them again in Settings › Connectivity › Bluetooth, and [tell us](https://github.com/zmd22/diskos-disco/issues) which ones they are. |
| Bluetooth headphones are quieter than before | Since 5.5.1 they share one volume with the Disc and start at 30 % at most the first time. Turn it up on either side. [More](BLUETOOTH.md#one-volume) |
| Headphones aren't found | Pairings from FiiO's firmware or Disco 4 aren't carried over. Pair them again. |
| Music Assistant isn't found | Check Wi-Fi first. Then type the server's address in Settings › Connectivity › Sendspin › Server. |
| The Disco 4 Windows app shows a version 5 release and then a download error | It can't install Disco 5. Use discfw-flasher, as described above. |
| Something else | [Open an issue](https://github.com/zmd22/diskos-disco/issues) with the version from Settings › System › About. |

Report problems with Disco here, not to discfw.
