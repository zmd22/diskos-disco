# Disco 5: what was done and tested

[Install and update](INSTALL.md) · [Why discfw](SWITCH_TO_DISCFW.md) · [How it's built](DISCFW.md)

The record of the work on Disco 5: every test version, what changed, what has been checked and how, and what is still open.
Last updated 29 December 2026, for 5.5.1. The story behind 5.5: [What improved in 5.5, and how](IMPROVEMENTS_5.5.md).

**On this page:** [Where it stands](#where-it-stands) · [Test versions](#test-versions) · [What was done](#what-was-done) ·
[Decisions](#decisions) · [Still open](#still-open)

## Where it stands

Disco runs on discfw 1.0.2 with twelve themes. The releases and most test versions have been in use on a real Disc.

"Real Disc" below means one Disc, used by the maintainer. "Simulator" means the real interface with a real MPD and discfw's
`discsys` on a computer, without the Disc's processor, screen, radios or sound chip.

### Confirmed on a real Disc

| What | Build |
|---|---|
| Installing over USB, starting, playback, Wi-Fi | `0bff8f9` |
| Music Assistant (Sendspin): pairing and playback, with the server's address typed in | `0bff8f9` |
| Updating over Wi-Fi from GitHub | `e08e6e2` |
| Pairing Bluetooth headphones | `e08e6e2` |
| Dunkel's faster menus and screen changes feel good | `ee7d941` |
| Better again with the faster Squash (overall impression, no details) | `1ed34e5` |
| No black gap before the startup animation any more | `1ed34e5` or later |
| Zune's scrolling feels smooth; about 24 % processor use while scrolling, 1.4 % at rest | `774c3c2` |
| Sendspin plays, with a good connection and about 9 % processor use | `774c3c2` |
| **Fault:** with 28,000 songs the memory runs out. The interface froze during Sendspin, and it was restarted twice in Zune | `774c3c2` |
| Fix for that fault: the interface takes 13 to 17 MB instead of 35 to 39 MB. 1 to 4 % processor use at rest, 18 % on average while in use | `ddf6317` |
| **Fault:** the flash read back wrong once, and the interface crashed five times in 8 seconds before discfw read it again. The installed files are fine. From `f5fb452` on, one restart is enough | `ddf6317` |
| Tide looks right and works | `f5fb452` |
| Blink works | `b994aed` |
| Album Roulette with a wheel of your own covers works, and updating from one test version of the same number to the next | `5f0fbdb` |
| The corrected DAC filters: music plays with each of them, with no difference to be heard. Not measured; a processor emulator shows the right value for all six | `5f0fbdb` |
| Tide with fixed colours, gestures and larger artist: liked | `42fb744` |
| Charging Limit: tried, no problem reported. Not measured | `42fb744` or later |
| Peek: the strips move well (seen in Spotlight). The interface takes 1.6 to 2.2 % of one core while music plays, 3.0 % at most, and 15 MB of memory | `cd9889b` |
| Peek at 30 pictures a second instead of 20: the interface takes 2.6 % of one core in Middle, 1.9 % in Curtain, 2.8 % in Spotlight (8 seconds only). Other songs than before | `a8d087c` |
| The smaller image installs over Wi-Fi where the one before it didn't fit | `cd9889b` |
| Smart Playlists, scan at full speed: about 53 songs a minute, both cores together 86 % busy, at least 43 MB of memory available, no playback errors, battery from 33.0 to 34.5 °C in 3 minutes | `cd9889b` |
| Smart Playlists, Only When Charging: goes on 4 to 8 seconds after plugging in, stops 6 to 10 seconds after unplugging, keeps its count. Tried once each | `cd9889b` |
| Smart Playlists with 40 % of 28,000 songs scanned: the picks sound great | 5.3.0 or a test after it |
| Ring: 1.2 % of one core for the interface on Now Playing (54 seconds, 24-bit FLAC, screen on), 25 % on average and 67 % at the most in 90 seconds of busy use, 15.5 to 21 MB of memory, no crash. "Might be our best work yet" | `42d4e562` (About) |
| Sendspin Out: the Disc's music plays on a Sendspin speaker, and the volume buttons set it | `7a5a107` |
| Disc Shelf: downloads from SMB at up to 2.3 MB/s, from Navidrome at almost 4 MB/s | a 5.4.0 test of 28 December |
| Disc Shelf after the work on speed: SMB at about 3.3 MB/s (2.3 before), Navidrome unchanged. Music through a cable plays on during an SMB download | `e635d8e` |
| Navidrome downloads stop and continue properly | 5.4.1 |
| Playback and quick skips after the cleanup, with song and play state from the shared state | `e635d8e` |
| **Fault:** a MOMENTUM True Wireless 4 that connects by itself gets no sound. The Bluetooth messages, recorded on the Disc, show why ([WHY.md](WHY.md)) | `f8e6d3b` |
| Fix for that fault: 4 connections, some made by the headphones and some from the Disc, each with sound after 5 to 10 seconds. No playback error since the update, 20 in the log before | `77287e3` |
| discfw's own fix for it, from its author, put into the running system for a trial: 2 of 2 connections by themselves with sound, aptX at 44.1 kHz, no crash (headphones' firmware 5.15.4) | `ed7c8bb` with the `bluetoothd` of the version after it |
| One volume for the Disc and Bluetooth headphones, and the change to the codec set in Disco after headphones connect by themselves: work as intended, no details given | `c3049a2` |
| The interface takes 1.4 to 1.6 % of one core while a song plays with the screen on, 24 % on average and 44 % at most while scrolling, and 13 to 15 MB of memory. 50 MB are available. No crash | `77287e3` |
| **Fault:** paused with the screen off, the check of all album covers takes 4.7 % of one core and reads 1.5 MB/s from the card, over several minutes. Fixed in `26af0fb`, so far seen in the simulator only | `77287e3` |
| Weather over an encrypted connection, quick taps, covers, Peek's volume bars, Browse Files asking after deleting | `c9f312d` |
| **Fault:** one seek failed and MPD logged "Decoder failed to seek". MPD does that at the very end of a FLAC, in 5.2.0 too. Fixed in `d0f869a`, in the test version after it | `cd9889b` |
| **Fault:** "Couldn't save settings". There was room for 512 settings, and a Disc that had tried many themes had used them all. Fixed in `38469e4` (2048), not yet confirmed on the Disc | `b994aed` |

### Only seen in the simulator, or not tried at all

| What | State |
|---|---|
| Disc Shelf: Continue after stopping an SMB download, power loss while saving (5.4.1) | Tests, a real Samba server and the simulator only. |
| Longer rests with the screen off, and the buttons then (5.4.1) | Simulator only. Any effect on the battery is an estimate: too small to measure. |
| Volume, sound settings and buttons after the cleanup (5.5.0) | The test versions with it ran on a real Disc, without a word on these yet. |
| Battery, cable, Wi-Fi and Bluetooth icons from the shared state, in every theme (5.5.0) | The test versions with it ran on a real Disc, without a word on these yet. |
| Artist albums by year; prepared covers that are remembered; the protected stack's effect on speed (5.5.0) | Tests and the simulator only, or not measured. |
| Less work for the volume in Ring (5.4.0) | Processor emulator only: 54 instead of 140 million instructions a second while it changes, with the same pixels as before. |
| Screensaver styles, Weather, Zune's new type, the equalizer's Reset, Follow Recent Songs (5.4.0) | The test versions with them ran on a real Disc, without a word on these yet. |
| Sendspin Out to Bluetooth or USB headphones' levels, and its processor load (5.4.0) | Not tried on a real Disc. |
| Peek's strips in time with Bluetooth headphones, and with an equalizer preset on (5.3.0) | Not tried. In a processor emulator, the Disc's own sound programs give the same sound bit for bit with and without Peek's library. |
| "Mix", the shorter name of Instant Mix (5.3.1) | Simulator only. |
| Fixes in 5.3.1: Import Playlists, library after a rescan, garbled titles, very long names, Reset Disco Settings, Sendspin at rest | Tests and simulator only. |
| Smart Playlists (5.3.0): Background speed, a whole scan, and the varied lists of 5.3.1 | Simulator only, or not tried at all. |
| Japanese in every theme (5.3.0) | Simulator only; the test version with it runs on a real Disc, without a word on this yet. |
| Rescan When Charging, and the fix for a late low-battery countdown (5.3.0) | Tests and simulator only. In the simulator, music started before, during and after a rescan of 16,000 songs. |
| Skip Limit Once, Gentle charging, Heat Limit and the countdown on an empty battery (5.2.0) | Simulator only, with a made-up battery. |
| The new Braun, SongSphere's cards, the Disco theme's motion, tighter menus, Device Info (5.2.0) | The test versions with them run on a real Disc, without a word on these screens yet. |
| Immersive, Wi-Fi, Bluetooth, Shade and Dunkel's gestures (5.1.0) | The test version with them runs on a real Disc, without a word on these screens yet. |
| Album Roulette in ten of the twelve themes (5.1.0) | Rendered on a computer. The Disc's own program was tried in Dunkel and Disco. |
| The new equalizer and the reworked search (5.0.4) | Simulator only, no result from a real Disc recorded. |
| Faster start (5.0.4) | Started in the simulator and on a real Disc. The seconds saved aren't measured. |
| Sendspin in Working mode and a long Sendspin session (`ddf6317`) | Simulator only. |
| Queue and Play next (`774c3c2`) | Tested against a real MPD. Play next hasn't been looked at in Zune's menu or the folder menus. |
| Glittering name while Disco loads (`774c3c2`) | Seen in the simulator, with an artificial delay. |
| Building most screens after startup (`774c3c2`) | Little tested: the finished version started in 9 themes and 12 screens were opened in Dunkel. How much time it saves isn't known. |
| Zune's speed and crash fix, letter picker, Dunkel's volume popup (`0674e0b`) | Simulator only. |
| MPD Remote Control (`1ed34e5`) | Simulator only. Whether the port really opens and closes on a Disc hasn't been checked. |
| Which codec headphones get, and how it sounds | One pair that connects by itself chooses aptX. Nothing else confirmed. |
| Headphones that connect by themselves, other than the one pair above | Not tried. |
| Finding Music Assistant without typing its address | Works on a virtual network, not confirmed on a real one. |
| Sound through a USB DAC; Working mode as USB DAC, Bluetooth DAC or USB storage | No results from a real Disc recorded. |
| Power button, battery life | No results. Battery life with Disco hasn't been measured. |
| FiiO's V2.73 kernel | Its files were compared with V2.57's and no problem was found. Disco hasn't run on it. |

## Test versions

Built on 23 December 2026 unless a date is given (times in UTC). "Online" means it was published in the
[`discfw-dev` pre-release](https://github.com/zmd22/diskos-disco/releases/tag/discfw-dev), where older images stay for going back.

| Build | Time | Online | What was new |
|---|---|---|---|
| `0bff8f9` | 01:29 | no | The first image: Disco with MPD, Wi-Fi updates. Installed over USB. |
| `de11ec3` | 01:58 | no | Music Assistant: three ways to find it, pairing window. Became part of the next one. |
| `e08e6e2` | 02:18 | yes | Bluetooth left to discfw, plus everything from `de11ec3`. The first update over Wi-Fi. |
| `17b8e19` | 03:28 | no | Replaced by the next one before it went out. |
| `ee7d941` | 03:37 | yes | Faster Dunkel, startup animation, the same menus in every theme, app icons and landing screen. |
| `1ed34e5` | 04:08 | yes | Faster Squash, no black gap at startup, MPD Remote Control. |
| `0674e0b` | 04:53 | yes | Faster Zune and a crash fix, new letter picker, Dunkel's floating volume popup. |
| `774c3c2` | 05:34 | yes | Queue rework and Play next, livelier and shorter startup. |
| `ddf6317` | 12:41 | yes | Much less memory for large libraries, Sendspin in Working mode, smooth scrolling in all themes, faster covers. |
| `f5fb452` | 13:46 | yes | The Tide theme, Apps in every main menu, one restart instead of several after a crash. |
| `b994aed` | 14:13 | yes | The Blink theme. |
| `60eb2d7` | 14:32 | yes | Room for 2048 settings, which fixes "Couldn't save settings". |
| **5.0.0** | 14:40 | release | `60eb2d7` with the release number. **Update Disco** offers releases; a Disc that ran a test version keeps getting those too. The update check was tested with a stand-in release server and the simulator, not on a Disc. |
| `4925f8b` | 24 Dec, 00:42 | yes | Clearer text in Dunkel, Tide and Blink, wider rows in the menu for the playing song, Tide's Quick Settings names fit. |
| **5.0.1** | 24 Dec, 01:10 | release | `4925f8b` with the release number. Seen in the simulator; no result from a real Disc yet. |
| `5cb8d87` | 24 Dec, 02:16 | no | Hide Duplicates. Sent to one Disc over Wi-Fi. |
| **5.0.2** | 24 Dec, 14:25 | release | GIF screensaver, new Up Next in Dunkel, Tide and Blink, battery times from the measured current, folders play in order, Hide Duplicates, the Disco theme's circle stays on top. Each part was tried in the simulator by itself; the finished version wasn't, and nothing here has a result from a real Disc yet. |
| **5.0.3** | 24 Dec, 15:10 | release | 5.0.2 with the built-in mirror ball fixed: it was empty in the version built for the Disc, so the theme's own screensaver showed. Checked by running the Disc's own program in the simulator, then on a real Disc: works fine. |
| **5.0.4** | 24 Dec, 16:26 and 19:00 | release | One menu order in every theme, Listening stats that fit every theme and Scroll setting, less work before the first picture. The second build adds the equalizer with PEQ, a search that ignores accents, and Dunkel's Music screen without the Search button. The first build ran on a real Disc: works so far. The second was checked by running the Disc's own program in the simulator, then went out unchanged as the release. |
| **5.0.5** | 24 Dec, 19:38 | release | 5.0.4 with a rescan that also removes deleted songs when the card has hidden folders. Scanner tests with 28,000 songs, and the Disc's own program in the simulator, then offered to one real Disc before the release. |
| **5.1.0** | 25 Dec, 02:00 and 02:30 | release | Immersive with larger text, lyrics that stay inside the round screen and controls that fade; one new look for Wi-Fi and Bluetooth in every theme; the Shade over three quarters of the screen; gesture control in Dunkel. The second build adds Album Roulette with a wheel of your own covers and the corrected DAC filters. Both were called 5.0.6 and ran on a real Disc: Album Roulette and the DAC filters work. The release is the second build with its new number, run once more in the simulator. |
| 5.1.0 test | 25 Dec, 13:20 | yes | Device Info with the model and versions, the Disco theme's own typeface and livelier motion, SongSphere as a stack of cards with Mood in every song menu, and one new Braun instead of Braun and Braun 2.0. Checked by running the Disc's own program in the simulator. |
| 5.1.0 test | 25 Dec, 22:50 | yes | The one before plus tighter settings menus in Dunkel, Tide, Blink and Disco, fixed colour mixes and gestures in Tide, and a Charging page with limit, speed and heat limit. Checked by running the Disc's own program in the simulator. Charging itself can only be tested on a Disc. |
| 5.1.0 test | 25 Dec, 23:20 | yes | The one before plus Tide's gesture feedback: the water answers a swipe or a double-tap. Checked by running the Disc's own program in the simulator. |
| **5.2.0** | 25 and 26 Dec | release | The third 5.1.0 test with its new number, nothing else changed in the program. On a real Disc with these tests, Tide is liked and the Charging Limit was tried without a problem reported. The release was run once more in the simulator. |
| 5.2.0 test | 26 Dec | yes | `0324645`: 5.2.0 plus the new theme Peek, Smart Playlists and one Japanese font for all themes. Checked by running the Disc's own program in the simulator. |
| 5.2.0 test | 26 Dec | yes | `cd9889b`: the one before didn't fit: it needed 36 MB free on the Disc, 5.2.0 needed 32. The same with unused parts of discfw left out: it needs 29 MB. Runs on a real Disc. |
| 5.2.0 test | 26 Dec | yes | `a8d087c`: the one before plus: Peek's strips at 30 pictures a second and the cover on every strip of its Quick Settings, a notice when the sound scan pauses, and dragging to the end of a FLAC. Runs on a real Disc. |
| **5.3.0** | 26 Dec | release | `a8d087c` plus Rescan When Charging, "experimental" beside the switch for Smart Playlists, and two fixes: the late low-battery countdown, and Smart Playlists that kept saying "Finding..." after a restart once every song was scanned. Checked by running the Disc's own program in the simulator, not on a real Disc. |
| 5.3.0 test | 27 Dec | yes | `c9f312d`: 5.3.0 plus Peek's volume bars, Browse Files asking before a rescan, and ten fixes from going through the code (all in the [changelog](../CHANGELOG.md) under 5.3.1). Checked by running the Disc's own program in the simulator. |
| 5.3.0 test | 27 Dec | yes | `2b08de7`, then `f6d706b`: plus Instant Mix, a shorter menu for held songs, and playlists that vary. Checked by running the Disc's own program in the simulator. |
| **5.3.1** | 27 Dec | release | `f6d706b` with Instant Mix renamed to Mix. Checked by running the Disc's own program in the simulator, not on a real Disc. |
| 5.3.1 test | 27 Dec | yes | `d40010c`, then `7a5a107`: 5.3.1 plus one weather screen, Reset in the equalizer, Follow Recent Songs, the new Sendspin screen and Sendspin Out, then the speaker's own volume. Runs on a real Disc. |
| 5.3.1 test | 27 Dec | yes | `44c0f99`: the one before plus the new Ring, screensaver styles for every theme, and a Zune that's easier to read. Runs on a real Disc. |
| **5.4.0** | 27 Dec | release | `44c0f99` with less work for the volume in Ring. Checked by running the Disc's own program in the simulator, not on a real Disc. |
| 5.4.0 test | 28 Dec | yes | `6455ce4`, then `412b350`: 5.4.0 plus the new Disc Shelf, then fewer looks for work with the screen off (PR 170). Runs on a real Disc. |
| **5.4.1** | 28 Dec | release | `412b350` with the new number. Checked by running the Disc's own program in the simulator, not on a real Disc. |
| 5.4.1 test | 28 Dec | yes | `2643825`: 5.4.1 after the cleanup: Disco 4's leftovers are gone, and sound, volume, buttons and playback go straight to discfw and MPD (PR 178, 179). Checked by running the Disc's own program in the simulator, not on a real Disc. |
| 5.4.1 test | 28 Dec | yes | `7defc80`: the one before plus artist albums by year, battery, screen light and clock through discfw, "Restarting" on restarts, and what the robots found (PR 180 to 187). All tests and both robots pass. Runs on a real Disc. |
| 5.4.1 test | 28 Dec | yes | `e635d8e`: the one before plus faster Disc Shelf downloads that give way to the music, a note about Bluetooth there, and song, cover, battery, Wi-Fi and time from one shared state in every theme (PR 189 to 198). All tests and both robots pass, and the Disc's own program ran in the simulator. Installed on a real Disc: the first try ended in "Update failed" after a misread block of flash, the second worked. |
| 5.4.1 test | 28 Dec | yes | `f8e6d3b`: the one before plus songs that wait for Bluetooth headphones and go on in them by themselves (PR 201), and every theme in a folder of its own (PR 200, 202 to 207). All tests pass, and 23 of 24 robot runs; the 24th gave up on Screen Rotation's question before it closed itself, and passed when repeated. The Disc's own program ran in the simulator. Runs on a real Disc; headphones that connect by themselves get no sound (fixed in the next one). |
| 5.4.1 test | 28 Dec | yes | `77287e3`: the one before plus Bluetooth headphones that connect by themselves and can play (PR 210), and Disc Shelf's "Downloading in background" (PR 209). All tests pass; the robots were left out, nothing visible changed but that message. The Disc's own program was only started in the simulator. The changed Bluetooth service had run on a Disc before, from memory, with MPD at 44.1 kHz: 2 of 2 connections played. BlueALSA held to 44.1 kHz: not on a real Disc yet. |
| 5.5.0 test | 28 Dec | yes | `63e82ad`: the one before plus covers that are checked once instead of after every start, Disc Shelf's title and switch lower, Graphite's own player screen (PR 212), damaged files tested for 14 readers and a guard for the stack (PR 211). All tests pass; the robots were left out. The Disc's own program was only started in the simulator, in Tide and Braun, with play and skip. Not on a real Disc yet; whether the guard costs speed isn't measured. |
| **5.5.0** | 29 Dec | release | `ed7c8bb`: the one before with the release number, nothing else changed in the program. All tests and both robots pass, and the Disc's own program ran in the simulator. Not run on a real Disc. |
| 5.5.0 test | 29 Dec | yes | `c3049a2`: 5.5.0 plus one volume for the Disc and Bluetooth headphones (PR 217) and Oleg Antonyan's Bluetooth fix in place of ours (PR 218). All tests pass, and 21 of 24 robot runs; the other three kept touching the volume display, which closes 1.8 seconds after the last touch, and passed with a robot that waits for it. The Disc's own program ran in the simulator. Runs on a real Disc: works as intended. |
| **5.5.1** | 29 Dec | release | The one before with the release number, nothing else changed in the program. Checked by running the Disc's own program in the simulator, not on a real Disc. |

**Going back to `b994aed` or older:** from reading the code, those versions save no settings at all once the settings file has more than 512 entries.
Reset Disco Settings (Reset diskOS Settings before 5.0.4) shortens it.

## What was done

### The move to discfw

- **Player:** Disco's player commands are translated to MPD (`21e206c`). Quick skips go straight to the last song asked for
  (`0309868`).
- **System:** buttons, screen, volume, Wi-Fi and power go through discfw's service `discsys`. The touchscreen is found by name, because
  its number differs from FiiO's firmware (`0bff8f9`).
- **Updates over Wi-Fi**, from GitHub or a computer, on discfw's own updater with its trial start and way back (`0882faf`).
- **Image build** from discfw's released image, with a patch, an overlay and Disco's two programs (`2355163`).

### Music Assistant and Bluetooth

- **Music Assistant (Sendspin)** plays through the Disc's normal output. Disco asks for the server, announces itself, and searches the
  home network if both fail. It has a pairing window that shows the code, comes back after server restarts and Wi-Fi gaps, and
  says when Wi-Fi is off (`de11ec3`).
- **Bluetooth:** the first image still ran Disco's old Bluetooth code next to discfw's. The switch failed and the screen showed the wrong
  state. Now only discfw controls Bluetooth, and Disco shows what it reports (`e08e6e2`).

### Speed

The looks stayed the same. New screens are drawn once and then slid in as finished pictures, and the drawing code does less
work for the same pixels. Measured in the simulator, in full-screen redraws; **not** seconds on a Disc:

| | Before | After |
|---|---|---|
| Dunkel: open the menu | 6.3 | 1.8 |
| Dunkel: open the library from it | 8.1 | 1.1 |
| Dunkel: volume popup | 5 | 0.8 |
| Squash: open the launcher | 4.3 | 1.1 |
| Squash: open the library from it | 8.2 | 1.5 |
| Zune: open a settings category | 6.8 | 1.0 |
| Zune: back | 3.2 | 1.2 |

- **All themes:** a full redraw takes 38 to 60 % fewer processor instructions (`62940a7`); arcs are cheaper to draw (`aa97d47`).
- **Dunkel** (`62940a7`): menus react during the swipe. A swipe up no longer presses the button it started on (`ee7d941`).
- **Squash** (`5a8e5a1`): Quick Settings and Shortcuts react during the swipe. Pulling down on the clock no longer opens Weather. Turning
  the launcher's wheel still redraws about half the screen, and list scrolling is unchanged.
- **Zune** (`aa97d47`): scrolling is drawn up to twice as often. Clock and battery are right from a screen's first frame (`10c4fa5`).
  Fixed a crash on repeated quick flicks, which every earlier version with Zune has too.

- **All themes** (`ddf6317`): Zune's scrolling rhythm and the sliding screen changes.
- **Covers** (`ddf6317`): every size comes from one decode, in about half the time. The cover cache on the card has small folders, because the
  Disc needed over a minute to list the single large one.

### Memory

The Disc has 120 MB. Its kernel can set 16 MB aside until the next restart, and `774c3c2` kept a large record for every song. With
28,000 songs too little was left: program code was read from flash again and again, or the system stopped the interface (`ddf6317`).

- **Song list:** small rows that share their texts, instead of 864 bytes per song.
- **Covers** need less memory at the peak, and the check before decoding counts what the kernel holds back.

### Interface

- **Tide** (`7bce180`) and **Blink** (`fd4686c`) are new themes. [Tide](themes/tide.md) · [Blink](themes/blink.md)
- **Apps** is a fixed entry of every main menu (`b18d35f`).
- **Working mode** (`ddf6317`) has Sendspin, in every theme.
- **Menus** (`3095abb`): every theme has the same options, names and order, each in its own look. What only FiiO's firmware
  used is gone. [The shared lists](SETTINGS_TEMPLATE.md#menus-shared-by-every-theme)
- **Apps** (`8c85b63`): one icon and one landing screen per app, in the colours of every theme. [Guide](APPS.md)
- **Letter picker** (`a4a66c4`): the letters along the edge glide with the finger, take less room and hide less of the list. The list
  jumps when the finger rests.
- **Dunkel's volume popup** (`d0b9ce7`) is a small see-through pill over the cover instead of a sheet with a dimmed screen.
- **MPD Remote Control** (`b051fb7`): discfw leaves MPD's port open on the home network without a password. Disco closes it, and a switch
  in Settings › Connectivity opens it.

### Queue

On FiiO's player, Disco had to replace the playing list once the next song had begun. On discfw, queued songs are lined up in
MPD right behind the current one (`1a94067`). They play in order, then the album, playlist or shuffle goes on where it was.

- **Play next** puts songs at the front of the queue, **Add to queue** at the end: for songs, albums, artists, genres and folders.
- **Up Next** shows queued songs, marked *Queued*.
- **Repeat One:** the queue plays, then the repeated song returns. **Single:** playback stops after the queue.
- **Previous** in a queued song goes back to the album's or playlist's song.

### Startup

- **An animation:** the name Disco! glitters, spins at you and opens onto the music screen, in 1.9 seconds (`c111809`). Zune and
  Graphite keep their own.
- **No black gap** before it (`bbbe7d0`). After that fix the name stood still for a few seconds on the real Disc while Disco loaded.
- **So it glitters while loading** (`6949008`), and only Home, Now Playing and the library are built before it ends. The other screens
  follow, or are built when you open them; the song list loads in the background (`1c65d14`).

## Decisions

- **discfw instead of FiiO's firmware**, giving up DSD, SACD, DTS, the gain switch, Roon, DLNA, FiiO's phone app and AirPlay.
  [The full list](SWITCH_TO_DISCFW.md#what-you-lose)
- **Music Assistant both ways:** first as a receiver only, since 5.4.0 also as a source (Sendspin Out).
- **The maintainer's Disc stays on FiiO's V2.57 kernel.** V2.73 brings almost nothing here: what it adds for users is in the part that discfw
  replaces.
- **Themes keep their look.** The speed work isn't a redesign.
- **Changes are collected into test versions**, published in the pre-release `discfw-dev`.

## Still open

**To check on a real Disc**

1. A battery run, with and without Wi-Fi. Also compare the time left on the Battery screen with how long it really lasts.
2. The Bluetooth codec real headphones get, and how it sounds.
3. Sendspin for an hour or more with a large library.
4. Queue two songs and let them run out, once with Shuffle on. Try Next and Previous in between.
5. Turn MPD Remote Control on and off while a song plays, and try an MPD app each time.
6. Clear the server address of Music Assistant and see if the Disc finds it.
7. The Power button, a USB DAC, and each Working mode.
8. Installing on a Disc with FiiO's V2.73.
9. Smart Playlists: a whole scan, once in Background and once at full speed, and whether the picks sound alike.
10. Peek with Bluetooth headphones: do the strips keep time with the music?
11. Drag to the very end of a FLAC song (from the next test version on).

`/usr/data/diskos_boot.log` records how long the start takes, in the lines that begin with `boot:`, `splash:` and `screens:`, and
`/run/boot.log` when each service started and ended before that (seconds since the kernel started). They decide what to shorten next.

**Known problems**

- MPD sometimes notices a skip, seek or pause late, by up to 1.5 seconds. That needs a change in MPD.
- Time Zone "Automatic" does nothing on discfw. Choose the zone yourself.
- Adding a queued track of a CUE file to a playlist from Now Playing may add the whole file.
- Every test passes on unmodified code since 2026-12-28 (63 scripts).
- The DRE switch has no effect: discfw 1.0.2 writes to the wrong register. Fixed in its source, not in a release yet ([more](WHY.md)).

**Not decided:** signing the images. They only carry a checksum today.
