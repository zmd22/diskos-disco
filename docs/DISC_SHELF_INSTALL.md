# Disc Shelf

Disc Shelf is built into Disco. It browses a **Navidrome** server or an **SMB3** network share and downloads the
original files to your SD card.

[README](../README.md) · [How-to](HOWTO.md) · [Tour](DISCO_TOUR.md#apps)

## Setting up

1. Open **Disc Shelf** from the menu, All apps or a shortcut.
2. Tap **Open Disc Shelf**. Nothing connects until you do.
3. Under **Server**, choose **Navidrome** or **SMB3**. Each has its own settings, and only the chosen one connects.
4. Fill in the details below, pick a download folder on the SD card and save.

### Navidrome

- **Server:** the full address, including `http://` or `https://`, and the port or path if your server needs them.
  Use HTTPS if you connect from outside your home network.
- **Username**, **password** and **download folder**.

You browse by artist, album and track. Downloads are the original files, never transcoded.

### SMB3 (experimental)

SMB3 support is experimental, so back up first. If you report a problem, include your NAS or server version, but
never passwords or login URLs.

- **Host or IP**, optionally with `:port`, without `smb://`.
- **Share:** just the share name, no path.
- **Username** and **password**, ideally of a read-only account.
- **Domain** (optional) and **download folder**.

The server must support SMB3 with encryption; older SMB versions aren't supported. You get a plain folder browser
(no artist or album view, no streaming). Choosing a folder downloads everything inside it, keeping its layout. Links
on the server are skipped. Very long paths, very deep folders or huge listings fail with a message rather than being
cut short.

## Choosing and downloading

Swipe from the middle of a row to start choosing, tap more circles, then tap **Download**.

- **Missing only** skips files you already have, which also completes half-downloaded albums.
- **Download again** replaces only files that Disc Shelf downloaded itself from this source. Anything else is left
  alone.
- A check mark means chosen and not on the card yet; an SD icon means chosen and already on the card.
- The A–Z keys, letter circle and page dots work here too.

While a download runs, you see the file name, its progress, speed and size. The **D!** circle on the right edge shows
what's playing, with Previous, Play/Pause and Next; close it and the download carries on.

Home and Back are locked during a download. Use **Cancel** to stop: finished files are kept and the unfinished one is
deleted. Quick Settings and the screensaver still work, but downloads don't continue in the background. When you
replace a file, the old one stays until the new one has arrived safely. Disc Shelf doesn't rescan your library; Disco
picks up new files the usual way.

## File names

From Navidrome, files are saved as `Artist/YYYY - Album/NN. Track name.ext`, for example
`Björk/1997 - Homogenic/01. Hunter.flac`. A missing year becomes `0000`, and two files that would get the same name
get a short suffix instead of overwriting each other. Characters that aren't allowed on the card are replaced; other
Unicode is kept. Files you downloaded earlier keep their names. From SMB3, files keep their original names.

## Passwords

- **Remember password** is **off** by default: the password is kept only while Disc Shelf is open.
- Turned **on**, the password is saved **as plain text** in a protected settings file on the Disc. Anyone with root
  access to the Disc or a firmware backup could read it. Passwords saved by earlier versions stay saved until you
  change this setting.
- SMB3 is encrypted. Navidrome logins use a token instead of the password, but the token can be reused if someone
  sees it, so use HTTPS.

## Good to know

- Downloads keep the Disc from powering off when idle, and turn off Wi-Fi power saving while they run.
- Nothing happens while Disc Shelf is closed: no searching, syncing or checking in the background.
- Disc Shelf keeps track of its downloads in a `.shelf` folder inside your download folder. Don't change it while the
  app is open.
- **Older SD cards:** on some FAT/exFAT cards, a finished download can't simply be moved into place. Disc Shelf then
  copies it instead (you'll see **Saving … to SD…**), which briefly needs room for a second copy of that file. It
  never overwrites an existing file this way. If the power fails during this step, delete the half-saved file before
  trying again.
- The old standalone **Disc Shelf 1.0.4** (Navidrome only) was last shipped with
  [3.3.1](https://github.com/zmd22/diskos-disco/releases/tag/v3.3.1). Use the built-in app instead; it reads the old
  app's settings.

For developers: [implementation and limits](../archive/docs/plans/disc-shelf-smb3.md) ·
[validation notes](../archive/docs/performance/disc-shelf-native.md)
