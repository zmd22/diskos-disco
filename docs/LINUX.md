# Disco! for Linux

[README](../README.md) · [Windows](WINDOWS.md) · [SD updates](UPDATING.md)

> [!IMPORTANT]
> **This page is only about Disco 4,** which keeps working but is no longer supported. Please move to Disco 5: one flash over USB with
> discfw's flasher, then updates over Wi-Fi. **[Install Disco 5](INSTALL.md)**
> The Linux app can't install Disco 5.

The Linux app (experimental) has the same tabs as the Windows app:

| Tab | What it does |
|---|---|
| **Check** | Checks this computer (USB access, tools, installer files) and fixes what it can in one click. |
| **Install** | Installs Disco on the Disc from FiiO's V2.57 ZIP, an `mq_ui` and your update keys (new or existing). |
| **Update** | Signs an `mq_ui` and writes the `diskos-update` folder to the SD card or a local folder. |
| **Restore** | Puts back the stock firmware from the backup made during install. |

Install over FiiO's stock **V2.57**, not over another diskOS build. Disco is a hobby project, provided as-is: back up
your music first.

## Packages (Fedora, Arch)

From the [4.0.0 release](https://github.com/zmd22/diskos-disco/releases/tag/v4.0.0):

```sh
sudo dnf install ./diskos-disco-*.fc*.x86_64.rpm           # Fedora
sudo pacman -U diskos-disco-*-x86_64.pkg.tar.zst           # Arch
```

Start **diskOS Disco!** from your applications menu, or run `diskos-disco`. The package includes `mq_ui`, the flash
tools and the udev rule that gives you USB access to the Disc; unplug and replug the Disc once after installing.

## From source

From the release source or a clone:

```sh
./install.sh                     # once: set up this computer (tools, USB access)
./diskos-installer               # opens the app
./diskos-installer desktop-entry # optional: add it to your applications menu
```

The command line has `install`, `restore-stock` and `doctor`: see [Install](https://github.com/zmd22/diskos-disco/blob/v4.0.0/README.md#install).

## Installing

Switch the Disc off, hold **Volume Down** and plug in USB. The screen stays black; that's normal. The app installs the
`public` variant, which keeps USB storage working. It takes about 20 minutes: keep the Disc connected and the computer
awake until it says **Done**.
