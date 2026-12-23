# Disco on discfw: progress

[Why Disco is moving to discfw](SWITCH_TO_DISCFW.md) · [Install, update and build](DISCFW.md)

What has been done on the discfw version of Disco so far, what has been checked and how, and what is still open. It is a
**development preview**, planned as Disco! 5, with no date. Last updated 23 December 2026, for build `ddf6317`.

**On this page:** [Where it stands](#where-it-stands) · [Test versions](#test-versions) · [What was done](#what-was-done) ·
[Decisions](#decisions) · [Still open](#still-open)

## Where it stands

Disco runs on discfw 1.0.2 with all ten themes. The newest test version is `ddf6317`. It is in use on a real Disc, where the
memory fault of `774c3c2` hasn't come back so far (20 minutes of heavy use).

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
| **Fault:** the flash read back wrong once, and the interface crashed five times in 8 seconds before discfw read it again. The installed files are fine. The next version needs one restart | `ddf6317` |

### Only seen in the simulator, or not tried at all

| What | State |
|---|---|
| Sendspin in Working mode and a long Sendspin session (`ddf6317`) | Simulator only. |
| Queue and Play next (`774c3c2`) | Tested against a real MPD. Play next hasn't been looked at in Zune's menu or the folder menus. |
| Glittering name while Disco loads (`774c3c2`) | Seen in the simulator, with an artificial delay. |
| Building most screens after startup (`774c3c2`) | Little tested: the finished version started in 9 themes and 12 screens were opened in Dunkel. How much time it saves isn't known. |
| Zune's speed and crash fix, letter picker, Dunkel's volume popup (`0674e0b`) | Simulator only. |
| MPD Remote Control (`1ed34e5`) | Simulator only. Whether the port really opens and closes on a Disc hasn't been checked. |
| Which codec headphones get, and how it sounds | Not confirmed. |
| Finding Music Assistant without typing its address | Works on a virtual network, not confirmed on a real one. |
| Power button, battery life | No results. Battery life with Disco hasn't been measured. |
| FiiO's V2.73 kernel | Its files were compared with V2.57's and no problem was found. Disco hasn't run on it. |

## Test versions

All built on 23 December 2026 (times in UTC). "Online" means it was published in the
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

If `774c3c2` crashes or shows an empty screen in the first seconds after a start, suspect the later building of screens
(`1c65d14`) first. `0674e0b` is the one to go back to.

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
- **Music Assistant as a receiver only.**
- **The maintainer's Disc stays on FiiO's V2.57 kernel.** V2.73 brings almost nothing here: what it adds for users is in the part that discfw
  replaces.
- **Themes keep their look.** The speed work isn't a redesign.
- **Changes are collected into test versions**, published only in `discfw-dev`. Releases and "latest" stay with Disco 4.

## Still open

**To check on a real Disc**

1. With `ddf6317` and a large library: scroll through Zune for a while, and leave Sendspin playing for an hour.
2. Start it, then open Quick Settings, Settings, Search and the library within the first seconds.
3. Queue two songs and let them run out, once with Shuffle on. Try Next and Previous in between.
4. In Zune, flick quickly through Home and Settings.
5. Turn MPD Remote Control on and off while a song plays, and try an MPD app each time.
6. Clear the server address of Music Assistant and see if the Disc finds it.
7. The Power button, the Bluetooth codec and sound, and a battery run.

`/usr/data/diskos_boot.log` records how long the start takes, in the lines that begin with `boot:`, `splash:` and `screens:`. They decide what
to shorten next.

**Known problems**

- MPD sometimes notices a skip, seek or pause late, by up to 1.5 seconds. That needs a change in MPD.
- Time Zone "Automatic" does nothing on discfw. Choose the zone yourself.
- Adding a queued track of a CUE file to a playlist from Now Playing may add the whole file.
- The image contains the MIT `LICENSE` file, although the interface in it is GPL-3.0-or-later. `build-image.sh` has to be corrected.
- 13 of the 61 test scripts already failed on the unmodified 4.0.0 code. None has been confirmed as a bug in Disco, and not all have been
  looked into. Compare against unmodified code before blaming a change.

**Before it can become Disco! 5:** the checks above, measured battery life, and a decision on signing the images, which only carry a checksum
today.
