<!-- DRAFT for the version after 5.2.0. Not released, no number yet. For the release: rename to vX.Y.Z.md, fill in the number, bring "Good to know" up to
date with docs/DISCFW_PROGRESS.md, point the links in CHANGELOG.md here, and take this comment and the note below out. -->

# Disco!, the version after 5.2.0

> [!NOTE]
> A draft. This version isn't out yet, and things may still change.

**Peek, a theme that moves with the music, Japanese in every theme, and a few fixes. Smart Playlists come along as a highly experimental extra that stays
off unless you want it.** Everything here is new since 5.2.0.

## Peek, a new theme

![Peek: the three main screens, Quick Settings, volume and the menu](https://raw.githubusercontent.com/zmd22/diskos-disco/main/docs/img/peek.webp)

The cover shows only through strips, and the music opens and closes them: bass on the left, treble on the right. Pause, and you see the whole cover.

- **Three main screens:** Middle, Spotlight and Curtain.
- **Two colours**, from the cover or from one of twelve fixed mixes.
- **Buttons or gestures**, as in Dunkel and Tide.
- **Quick Settings as five strips:** Wi-Fi, Bluetooth, brightness, one you choose, and Settings.
- **Light on the Disc:** on a real one, the interface took 1.9 to 2.8 % of one processor core while music played.

That makes twelve themes. [More](https://github.com/zmd22/diskos-disco/blob/main/docs/themes/peek.md)

## Smart Playlists (highly experimental)

> [!WARNING]
> **Highly experimental, and you never have to use it.** Smart Playlists are off until you switch them on, and you can switch them off again at any time in
> **Settings › Library › Smart Playlists**. While they're off, nothing is scanned and they aren't in the Library. Everything else works the same without them.

![Like This Song, Albums Like This and the settings](https://raw.githubusercontent.com/zmd22/diskos-disco/main/docs/img/smart-playlists.webp)

Playlists of songs that sound alike, starting from the song you're hearing: **Like This Song**, **Song Journey** and **Albums Like This**. The Disc works them
out itself, without the internet or an account.

- **It has to hear your songs first.** By default that runs in the background and only while the Disc charges. You can pause it at any time, and the playlists
  work with what it has heard so far.
- **It takes a while:** at full speed about 53 songs a minute on a real Disc, so about 9 hours for 28,000 songs. The default, Background, is much slower.
- **Not read:** Opus, WavPack, APE and WMA. They play as always, but don't appear in these playlists.

[How it works, all settings, and what isn't known yet](https://github.com/zmd22/diskos-disco/blob/main/docs/SMART_PLAYLISTS.md)

## Fixed and improved

- **Japanese shows in every theme.** Before, four in five kanji were empty boxes, and the song menu in Tide, Blink and Dunkel showed none at all. Large
  titles show Japanese larger, long titles break in the right places in Tide and Blink, and Null no longer cuts characters off.
- **Dragging to the very end of a FLAC song** no longer stops the music with an error. Its last second plays, then the next song.
- **Updates need less room on the Disc:** about 29 MB instead of 32, although there is more in them. Parts of discfw that Disco never used are left out.
- **"Not enough space on the Disc"** now says how many MB must be free. Before, it called that number "missing".

## Where to turn things on

| | Settings › |
|---|---|
| Peek | Display › Theme |
| Peek's main screen, colours and gestures | Display › Peek settings |
| Smart Playlists, on and off | Library › Smart Playlists |

**On Disco 5 already?** Settings › System › **Update Disco**, over Wi-Fi. On 5.0.3 or older: Settings › System › Maintenance › Update Disco.

> [!IMPORTANT]
> **Coming from Disco 4? Please move to Disco 5.** Flash it once over USB with discfw's flasher. The SD card update and the Disco 4 apps for Windows and
> Linux can't install it; the Windows app ends in a download error. After that, updates come over Wi-Fi.
> **[Install Disco 5](https://github.com/zmd22/diskos-disco/blob/main/docs/INSTALL.md)** ·
> [What changes, and what you lose](https://github.com/zmd22/diskos-disco/blob/main/docs/SWITCH_TO_DISCFW.md)
>
> Disco 4.0.0 keeps working, but it's no longer supported.

## Good to know

- A test version with Peek, Smart Playlists and the Japanese font runs on one real Disc. Peek and the scan's speed and load were measured there, for a few
  minutes each. Pausing the scan when unplugged worked there too, within 10 seconds.
- Not tried on a real Disc yet: a whole scan, the scan's Background speed, Peek with Bluetooth headphones, and the FLAC fix.
- To go back, install the [5.2.0 image](https://github.com/zmd22/diskos-disco/releases/tag/v5.2.0) with discfw's flasher.
- The image isn't signed. Downloads are checked with SHA-256.
- [What was tested, and what is still open](https://github.com/zmd22/diskos-disco/blob/main/docs/DISCFW_PROGRESS.md)

The interface and discfw are licensed under GPL-3.0-or-later; the program that listens for Smart Playlists is GPL-3.0-only. Source: this tag, and discfw's tag
[`1.0.2`](https://github.com/olegantonyan/discfw/tree/1.0.2).
