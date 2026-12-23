# Disco documentation

These docs describe Disco 4.0. The discfw preview has its own pages, and where it differs elsewhere, the text says so.

## The next Disco (development preview)

| | |
|---|---|
| [Why Disco is moving to discfw](SWITCH_TO_DISCFW.md) | The reasons, what you lose and gain, moving from Disco 4, and thanks. |
| [Disco on discfw](DISCFW.md) | Installing, updating, going back, building, and how it fits together. |
| [Progress](DISCFW_PROGRESS.md) | Every test version, what was done, what is confirmed on a real Disc, and what is still open. |

## Using Disco

| | |
|---|---|
| [Tour](DISCO_TOUR.md) | A look around: navigation, themes, playback, library and apps. |
| [How-to](HOWTO.md) | Where to find things, in one table. |
| [Settings](DISPLAY_SETTINGS.md) | Every settings category, and what's different per theme. |
| [Immersive](IMMERSIVE_CONTROLS.md) | The full-screen spinning record, its gestures and shortcuts. |
| [Bluetooth](BLUETOOTH.md) | Codecs, aptX and Quiet Wi-Fi (experimental). |
| [Disc Shelf](DISC_SHELF_INSTALL.md) | Download music from Navidrome or an SMB3 share. |
| [Privacy](PRIVACY.md) | Everything Disco and the installer send over the network. |

Themes: [Dunkel](themes/dunkel.md) (the default) · [Tide](themes/tide.md) and [Blink](themes/blink.md) (Disco on discfw) · [Null](themes/null.md) · [Squash](themes/squash.md) ·
[Zune](themes/zune.md) · [Braun 2.0](themes/BRAUN2.md).
Disco and Graphite are covered in the [tour](DISCO_TOUR.md#themes); Ring, Braun and Stone are older themes without
their own page.

## Installing and updating

| | |
|---|---|
| [Install](../README.md#install) | What you need and how to start, from stock V2.57. |
| [Windows](WINDOWS.md) · [Linux](LINUX.md) · [macOS](MACOS.md) | Installing from each kind of computer. |
| [Updating](UPDATING.md) | Signed updates from the SD card: keys, signing, troubleshooting. |
| [Flashing and switching](SWITCHING.md) | What stays and what goes when you flash, switch or go back to stock. |

## Developing

- [Build and test](DEV_WORKFLOW.md) · [Branch and release rules](DEVELOPMENT.md) · [Targets](../todo.md)
- [Source map](SOURCE_MAP.md) · [UI source and build](UI.md) · [Theme contract](../themes.md)
- [Apps](APPS.md): icon, landing screen and theming, and how to add one
- [Settings implementation](SETTINGS_TEMPLATE.md) · [Design rules](DESIGN_SYSTEM.md)
- [Hardware](HARDWARE.md) · [IPC commands](COMMAND_MAP.md) · [Reverse engineering](RE_CATALOGUE.md)
- [Audiobook speed](AUDIOBOOK_SPEED.md): investigated, not planned
- [Website](site/README.md)

## Releases and legal

- [4.0.0 release notes](releases/v4.0.0.md) · [4.0.0 binary record](RELEASE_4.0.0.md) · [Changelog](../CHANGELOG.md).
  Older release notes are kept as written; they describe their own version, not the current one.
- [Licenses](../licenses/README.md) · [NOTICE](../NOTICE.md) · [SPL source](../SPL_SOURCE.md) · [Security](../SECURITY.md)
