# Disco! for Windows

[README](../README.md) · [Tour](DISCO_TOUR.md) · [SD updates](UPDATING.md)

> [!IMPORTANT]
> **This page is only about Disco 4,** which keeps working but is no longer supported. Please move to Disco 5: one flash over USB with
> discfw's flasher, then updates over Wi-Fi. **[Install Disco 5](INSTALL.md)**
> This app can't install Disco 5. In the Windows app, Install and Update now end in a download error, because it looks for its files in the newest
> release. Its "own file" choice still works with `mq_ui` from [release 4.0.0](https://github.com/zmd22/diskos-disco/releases/tag/v4.0.0).

Good news: you don't need to touch a command line. The Windows app checks your PC, sets everything up, installs
Disco on your Disc and makes updates for the SD card. Give it about half an hour the first time.

**[Download diskOS-Disco-for-Windows.zip](https://github.com/zmd22/diskos-disco/releases/download/v4.0.0/diskOS-Disco-for-Windows.zip)**

<p align="center">
  <a href="https://www.youtube.com/watch?v=BAjo35i0ULM">
    <img src="https://img.youtube.com/vi/BAjo35i0ULM/maxresdefault.jpg" alt="Disco demo video" width="720">
  </a>
  <br>
  <em>▶ Watch the Disco demo on YouTube</em>
</p>

> [!NOTE]
> A few honest words first: Disco is a hobby project, provided as-is. The Windows app has worked well for people,
> but it's unofficial and there's no support for Windows-specific problems. Back up your music before you start, and
> keep the stock backup the app makes. Not affiliated with FiiO or Snowsky.

## Before you start

| You'll need | |
|---|---|
| A PC | Windows 11, 64-bit (not ARM), with about 10 GB free. Windows 10 22H2 might work but isn't tested. |
| Virtualization | Turned on. The app checks and shows you how. |
| Internet | Once, to set up. Installing on the Disc itself works offline. |
| Your Disc | On FiiO firmware **V2.57**, charged, and connected with a USB **data** cable straight to the PC (no hub). |
| FiiO's firmware | `SNOWSKY_DISC_update_20260909_v257.zip` from FiiO. |

Install over FiiO's stock V2.57, not over another diskOS build.

**Updating from an older version of the app?** Click **Set up again** once on the Setup tab. Otherwise it keeps
installing the version it was first set up with.

## Getting started

1. Extract the whole ZIP. Keep `diskOS-Disco.exe` and `diskos-wsl.tar.gz` in the same folder.
2. Run `diskOS-Disco.exe`. Windows may say *"Windows protected your PC"*, because the app isn't code-signed. Click
   **More info › Run anyway**.
3. Read **Good to know** and click **I understand, continue**.

<p align="center"><img src="windows/disclaimer.png" width="420" alt="Good to know"></p>

The app has five tabs, and you'll go through them roughly left to right: **Check**, **Setup**, **Install**, then
**Update** and **Restore** whenever you need them. The screenshots below are from an earlier layout, but the buttons
are the same.

The app doesn't need admin rights. Windows only asks for permission twice: to install WSL, and the first time it
shares the Disc's USB connection.

## Check

<p align="center"><img src="windows/check.png" width="420" alt="Check: the PC check, all green"></p>

The app looks at your PC and tells you what's missing. Work from the top down, then click **Check again** until
everything is green.

| If this is red | Do this |
|---|---|
| Windows 11 x64 | The app shows what's supported. |
| Virtualization | **How to turn it on** opens Microsoft's guide for your BIOS/UEFI. |
| WSL | **Install WSL**, then restart Windows. |
| usbipd-win | **Install USB bridge**. |
| Disk space | Free up about 10 GB. |
| Pending restart | **Restart now**. |

**Copy report** copies the results, handy if you need to ask for help.

## Setup

<p align="center"><img src="windows/prepare.png" width="480" alt="Setup: diskOS's own Linux environment, ready"></p>

Click **Set up**. The app prepares its own small Linux environment, which takes a minute or two and runs only while
the app needs it. Your other WSL setups, if you have any, are left alone.

- **Test it** runs the self-test again. **Remove it** deletes the environment. Your stock backup is kept in a
  normal Windows folder, so removing the environment never loses it.
- If it says **Needs updating** after you got a new version of the app, click **Set up again**.

## Install

<p align="center"><img src="windows/install.png" width="480" alt="Install: firmware, version, keys, Disc connected"></p>

1. **Firmware:** pick FiiO's V2.57 ZIP.
2. **Version:** an `mq_ui` file you downloaded from [release 4.0.0](https://github.com/zmd22/diskos-disco/releases/tag/v4.0.0). "The latest release" no longer works here.
   Offline, the app offers the version it came with.
3. **Update keys:** these let you install updates from the SD card later. First time? Choose **Create new update
   keys**; they're saved to `Documents\diskOS Keys`. Installed Disco before? Choose **Use my existing keys folder**,
   because a Disc only accepts updates signed with the keys it was installed with.
4. **Connect:** switch the Disc off, hold **Volume Down** and plug it in. The screen stays black; that's normal. Click
   **Find my Disc** and allow USB sharing if Windows asks.
5. Click **Install** and confirm. The app backs up the Disc's original system first, then installs Disco. This takes
   about 20 minutes. Don't unplug; the app keeps your PC awake.
6. When it says **Done**, unplug the Disc and switch it on. Disco finishes setting itself up on the first start.

> [!IMPORTANT]
> Copy `Documents\diskOS Keys` somewhere safe and private. Without it you'll have to reinstall to update, and anyone
> who has `leaf.key` could install updates on your Disc.

## Update from the SD card

<p align="center"><img src="windows/update.png" width="480" alt="Update: a signed update for the SD card"></p>

When a new version comes out, you don't need to reinstall. This works on any PC, as long as you have your keys.

1. **Version:** a local `mq_ui` from release 4.0.0.
2. **Keys:** your install keys. The app finds them in `Documents\diskOS Keys`.
3. **SD card:** the Disc's card in a card reader, or the Disc itself in USB storage mode. Or choose **Save to a folder
   instead** and copy the files over yourself.
4. Click **Make the update**. The app writes six files into a `diskos-update` folder on the card.
5. On the Disc: **Settings › System › Maintenance › Update from SD Card › Update**, then restart.
6. Play some music for a few minutes and the update stays. If anything goes wrong, the Disc goes back to the previous
   version on its own.

More detail in [Updating](UPDATING.md).

## Restore

Puts the Disc back exactly as it was before you installed Disco, using the backup made during install. Your music
stays. Connect the Disc the same way as for installing (off, hold Volume Down, plug in).

Just want FiiO's interface for a while? No need to restore:
**Settings › System › Controls › Default UI › Stock** does it, and you can switch back the same way.

## Fixing problems

| What you see | Try this |
|---|---|
| "Windows protected your PC" | **More info › Run anyway**. |
| Install WSL does nothing | Accept the Windows permission prompt, restart Windows and open the app again. |
| Virtualization stays red | Turn on VT-x (Intel) or AMD-V / SVM (AMD) in your BIOS/UEFI settings. |
| Setup says **Package missing** | Extract the whole ZIP and keep `diskos-wsl.tar.gz` next to the app. |
| **No Disc found** | Switch the Disc off, hold Volume Down, plug in. Use a data cable and no hub. |
| **Didn't reach diskOS** | Unplug, switch the Disc off, hold Volume Down, plug in again and click **Find my Disc**. The log shows what went wrong. |
| Install stops | Nothing is written to the Disc until the very last step, so just start again from Volume Down. Still stuck? Click **Copy report** and open an [issue](https://github.com/zmd22/diskos-disco/issues). |
| The SD update is refused | Use the keys you installed with, and copy all six files. See [Updating](UPDATING.md#troubleshooting). |
| The Disc starts in FiiO's interface | Hold Volume Up while switching on, then set **Settings › System › Controls › Default UI** to **diskOS**. |
| Odd behaviour after another diskOS build | **Settings › System › Maintenance › Reset diskOS Settings**. |

More ways back: [Going back](https://github.com/zmd22/diskos-disco/blob/v4.0.0/README.md#going-back) and [Flashing and switching](SWITCHING.md).

## What the app puts on your PC

- **WSL** and **usbipd-win**, which you installed through the app. Remove them in Windows **Settings › Apps** if
  you like.
- **The app's Linux environment** in `%LOCALAPPDATA%\diskOS-Disco\wsl`. Remove it on the Setup tab.
- **App data** in `%LOCALAPPDATA%\diskOS-Disco`: the stock `backup`, the last `update` and a helper script. Keep
  `backup` if you might want to restore stock one day.
- **Your keys** in `Documents\diskOS Keys`, if the app made them.

Nothing else is installed, and nothing runs when Windows starts.

## Privacy

The app only goes online to install WSL and usbipd-win and to download from GitHub: newer installer files when it
starts, and the latest release when you install or update (both checksum-checked). Offline, it uses what it already
has. Your firmware, keys and music stay on your PC. More in [Privacy](PRIVACY.md).

## How it works

The installer is a Linux program that needs direct access to the Disc over USB. The app runs it inside a small
private Linux (WSL) environment of about 150 MB, and hands the Disc over to it with usbipd-win. It's the same
installer, with the same safety checks, as on Linux.

### Doing it by hand

Prefer to do it yourself? Install WSL (Ubuntu) and usbipd-win, attach the Disc with `usbipd bind` and
`usbipd attach --wsl --busid <BUSID> --auto-attach`, then follow the [Linux instructions](https://github.com/zmd22/diskos-disco/blob/v4.0.0/README.md#install) inside
Ubuntu. Add a udev rule with `GROUP="plugdev"`, because WSL has no login seat. The app's environment is built by
[`windows/wsl/build-env.sh`](../windows/wsl/build-env.sh) and the app's source is in [`windows/`](../windows/).
