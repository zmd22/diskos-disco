# Disco documentation

These docs describe Disco 5. For Disco 4 on FiiO's firmware, read the
[docs of release 4.0.0](https://github.com/zmd22/diskos-disco/tree/v4.0.0/docs).

## Start here

| | |
|---|---|
| [Install and update](INSTALL.md) | What you need, the steps, updating over Wi-Fi, going back, and what to do when something goes wrong. |
| [Why Disco runs on discfw](SWITCH_TO_DISCFW.md) | What changes underneath, what you lose and gain, moving from Disco 4. |
| [5.5.1](releases/v5.5.1.md), [5.5.0](releases/v5.5.0.md), [5.4.1](releases/v5.4.1.md), [5.4.0](releases/v5.4.0.md), [5.3.1](releases/v5.3.1.md), [5.3.0](releases/v5.3.0.md), [5.2.0](releases/v5.2.0.md), [5.1.0](releases/v5.1.0.md), [5.0.5](releases/v5.0.5.md), [5.0.4](releases/v5.0.4.md), [5.0.3](releases/v5.0.3.md), [5.0.2](releases/v5.0.2.md), [5.0.1](releases/v5.0.1.md) and [5.0.0](releases/v5.0.0.md) release notes | What's new. |
| [What improved in 5.5, and how](IMPROVEMENTS_5.5.md) | Bluetooth, downloads, the cleanup: what was wrong, what we changed, what was measured. |

## Using Disco

| | |
|---|---|
| [Tour](DISCO_TOUR.md) | A look around: navigation, themes, playback, library and apps. |
| [How-to](HOWTO.md) | Where to find things, in one table. |
| [Settings](DISPLAY_SETTINGS.md) | Every settings category, and what's different per theme. |
| [Immersive](IMMERSIVE_CONTROLS.md) | The full-screen spinning record, its gestures and shortcuts. |
| [Smart Playlists](SMART_PLAYLISTS.md) | Highly experimental and off by default: playlists of songs that sound alike. |
| [Bluetooth](BLUETOOTH.md) | Pairing, codecs and what to do when it stutters. |
| [Disc Shelf](DISC_SHELF_INSTALL.md) | Download music from Navidrome or an SMB3 share. |
| [Privacy](PRIVACY.md) | Everything Disco sends over the network. |

Themes: [Dunkel](themes/dunkel.md) (the default) · [Tide](themes/tide.md) · [Blink](themes/blink.md) · [Peek](themes/peek.md) · [Ring](themes/ring.md) · [Null](themes/null.md) ·
[Squash](themes/squash.md) · [Zune](themes/zune.md) · [Braun](themes/braun.md).
Disco and Graphite are covered in the [tour](DISCO_TOUR.md#themes); Stone is an older theme without
its own page.

## Developing

- [Working on Disco](../CLAUDE.md): rules, the way of a change, tools. [Why is it like this?](WHY.md)
- [How Disco 5 is built](DISCFW.md): image, updates and how the parts fit together
- [The shared state](STATE.md): how screens learn what the Disc is doing, and how one is moved over
- [What was done and tested](DISCFW_PROGRESS.md): every test version, results, open points
- [Targets](../todo.md): what could come next
- [Source map](SOURCE_MAP.md) · [UI source and build](UI.md) · [Theme contract](../themes.md) · [A theme in its own folder](THEME_MODULES.md)
- [Apps](APPS.md): icon, landing screen and theming, and how to add one
- [Settings implementation](SETTINGS_TEMPLATE.md) · [Design rules](DESIGN_SYSTEM.md)
- Hardware: discfw's [hardware](https://github.com/olegantonyan/discfw/blob/master/docs/HARDWARE.md) and
  [kernel](https://github.com/olegantonyan/discfw/blob/master/docs/STOCK_KERNEL.md) notes
- [Website](site/README.md)

## Disco 4

Disco 4.0.0 keeps working, but it's no longer supported. [Move to Disco 5](INSTALL.md) with one flash over USB.
Its source, installer and pages are kept in the [tag `v4.0.0`](https://github.com/zmd22/diskos-disco/tree/v4.0.0):
[Windows](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/WINDOWS.md) · [Linux](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/LINUX.md) · [macOS](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/MACOS.md) · [Updating from the SD card](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/UPDATING.md) · [Flashing and switching](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/SWITCHING.md)

## Releases and legal

- [5.5.1 release notes](releases/v5.5.1.md) · [5.5.0 release notes](releases/v5.5.0.md) · [5.4.1 release notes](releases/v5.4.1.md) · [5.4.0 release notes](releases/v5.4.0.md) · [5.3.1 release notes](releases/v5.3.1.md) · [5.3.0 release notes](releases/v5.3.0.md) · [5.2.0 release notes](releases/v5.2.0.md) · [5.1.0 release notes](releases/v5.1.0.md) · [5.0.5 release notes](releases/v5.0.5.md) · [5.0.4 release notes](releases/v5.0.4.md) · [5.0.3 release notes](releases/v5.0.3.md) · [5.0.2 release notes](releases/v5.0.2.md) · [5.0.1 release notes](releases/v5.0.1.md) · [5.0.0 release notes](releases/v5.0.0.md) · [4.0.0 release notes](releases/v4.0.0.md) · [4.0.0 binary record](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/RELEASE_4.0.0.md) · [Changelog](../CHANGELOG.md).
  Older release notes are kept as written; they describe their own version, not the current one.
- [Licenses](../licenses/README.md) · [NOTICE](../NOTICE.md) · [Security](../SECURITY.md)
