# Disco on discfw

[README](../README.md) · [Why Disco is moving to discfw](SWITCH_TO_DISCFW.md) · [Progress](DISCFW_PROGRESS.md)

[discfw](https://github.com/olegantonyan/discfw) is an open system for the Snowsky Disc: MPD plays the music, and BlueZ and
BlueALSA do Bluetooth. It replaces FiiO's root filesystem and keeps FiiO's boot loader and kernel, V2.57 or V2.73. This build
puts Disco on it, in place of discfw's own interface. It lives on the branch `dev-discfw`.

**State: in use on a real Disc** (23 December 2026). Confirmed there: installing, playback, Wi-Fi, updates over Wi-Fi from GitHub, Music
Assistant (Sendspin), and pairing Bluetooth headphones. The newest test version, `ddf6317`, has no result from a real Disc yet. Not
confirmed either: which codec real headphones get and how it sounds, finding Music Assistant without typing its address, the Power
button, battery life. [What was tested in which build](DISCFW_PROGRESS.md#where-it-stands)

## What is different from Disco on FiiO's firmware

- Gone with FiiO's player: DSD, SACD and DTS, the gain switch, Roon, DLNA, the FiiO phone app, AirPlay.
- Settings and menus leave out what does nothing here: Gain, Gapless, DSD Output, Play Through Folders and Default UI; Working mode has
  Playback, Sendspin, USB storage, Bluetooth DAC and USB DAC. `settings_hidden()` in `ui/settings_order.h` holds the list of hidden settings.
- New: aptX and aptX HD without extra files, output to a USB DAC as soon as it is connected, gapless playback always on.
- Bluetooth is discfw's: it pairs, reconnects and picks the codec (aptX HD, aptX, AAC, SBC; LDAC when chosen under
  Bluetooth Codec), and Disco shows it. Headphones paired under FiiO's firmware have to be paired once more.
- Music Assistant (Sendspin) works as a receiver, as before. discfw does not take over the Wi-Fi password: set up Wi-Fi first.
- Updates come over Wi-Fi (below).
- MPD's network port is closed. Settings > Connectivity > MPD Remote Control opens it for MPD apps, without a password.

### New in Disco itself

These came with the discfw test versions and aren't in Disco 4.0.

- **Queue:** queued songs play right after the current one, then your album, playlist or shuffle goes on. **Play next** (hold a song, album,
  artist, genre or folder) puts them at the front, **Add to queue** at the end. Up Next shows them, marked *Queued*.
- **Menus** have the same options, names and order in every theme.
- **Faster screens** in all themes: the same smooth scrolling and sliding screen changes everywhere.
- **Working mode has Sendspin:** choosing it turns the receiver on and opens its page; choosing Playback turns it off.
- **Large libraries need much less memory.** With 28,000 songs, `774c3c2` ran the Disc out of memory: freezes and restarts of the
  interface. Not confirmed on a real Disc yet.
- **Letter picker:** lighter, closer to the edge, and it glides with your finger.
- **Dunkel's volume popup** floats over the cover. **Apps** have icons and one landing screen that follows the theme.
- **Startup:** a short Disco! animation. Most screens are built after it, so opening one in the first seconds can take a moment longer.

## Install

You need discfw's flasher, `discfw-flasher`, from the
[latest discfw release](https://github.com/olegantonyan/discfw/releases/latest), a USB-C data cable and a Disc with FiiO V2.57
or V2.73 underneath.

1. Start `discfw-flasher`, choose **Install** and **Use an image file**, and pick `discfw-disco-....squashfs`.
2. Turn the Disc off. Hold **Volume Down**, connect the cable, and let go after 3 seconds. The screen stays black.
3. Wait until the flasher says it is done (1 to 2 minutes). Don't disconnect the cable before that.
4. Disconnect the cable and hold **Power** for about 6 seconds.

**Back to FiiO's firmware:** choose **Restore stock firmware** in the flasher and do steps 2 to 4. Black screen after an install?
The same steps work, because this mode is in the chip and doesn't need anything on the Disc.

## Updates

**From GitHub:** Settings > System > Maintenance > Update Disco. It offers the newest release, by its version number.

A Disc that has run a test version from before 5.0.0 keeps getting test versions, from the `discfw-dev` pre-release, and each release
too. To change that, turn on Debug Mode and run this on the Disc over SSH; `stable` is releases only, `nightly` adds test versions:

    discfw set ota.channel stable

**From your computer:** turn on Settings > System > Maintenance > Debug Mode, which shows the Disc's address and a password. Then:

    python3 discfw/send-update.py discfw-disco-....squashfs 192.168.1.50

The Disc takes any build that is newer than its own this way, whatever its version number.

Either way the Disc keeps the old version until the new one has proved itself. It downloads the image, checks its SHA-256, and
starts it once from the data partition. Only if Disco draws its screen and runs for 30 seconds without a crash is it written to
flash. Otherwise the Disc restarts into the version it had. It needs more than 40 % battery or a cable. Downloads from GitHub are
protected by HTTPS and the SHA-256 in the release; the images are not signed.

## Build

    make -C ui clean
    make -C ui CROSS=/opt/mipsel-n2008-musl-cross/bin/mipsel-linux-musl- DISCFW=1 mq_ui
    make -C ui CROSS=/opt/mipsel-n2008-musl-cross/bin/mipsel-linux-musl- diskos-artdec
    sudo discfw/build-image.sh discfw-1.0.2.squashfs OUTDIR

`make clean` is needed when switching between this and the normal build. `build-image.sh` starts from discfw's released image (its
checksum is in the script), applies `discfw/rootfs.patch`, adds `discfw/overlay/` and the two programs, and writes the image and a
`.txt` file beside it.

- **Test version:** the image is named after its build time and commit. Upload it under its own name, and the `.txt` file as `ota.txt`,
  to the pre-release `discfw-dev`. Never mark that one as "latest".
- **Release:** set `DISCO_VERSION` in `ui/version.h`, commit, build, and add `release` to the `build-image.sh` command. The image is then
  `discfw-disco-5.0.0.squashfs` and carries its number. Upload it to the release `v5.0.0` with the `.txt` file as `ota.txt`, and mark
  the release as "latest": that is where Discs look, so every latest release needs both files. Put both in `discfw-dev` as well.

## How it fits together

| Part | File |
|---|---|
| Player: Disco's player commands, translated to MPD | `ui/ipc_mpd.c` |
| Buttons, screen, volume, radios, power-off, updates, through discfw's service `discsys` | `ui/discfw.c` |
| Queue: kept in `ui/queue.c`, lined up behind the current song in MPD | `ui/ipc_mpd.c`, `ipc_queue_set` |
| Startup: animation; which screens are built later | `ui/splash.c`; `ui/screenmgr.c`, `LATER[]` |
| Bluetooth screen and requests, on top of `discsys` | `ui/bt_discfw.h` |
| Sendspin sound, through `aplay` | `ui/ss_alsa.h` |
| Finding Music Assistant (mDNS both ways, port search) | `ui/ss_net.h` |
| Update page | `ui/system.c`, `system_discfw_update_open` |
| Changes to discfw's root filesystem | `discfw/rootfs.patch`, `discfw/overlay/` |

- Disco is installed as `/usr/bin/discui`, the name discfw starts, watches and updates.
- discfw mounts the card read-only. Here it is writable (playlists, lyrics, covers) and also visible as `/tmp/sdcard`, the path Disco
  has always used, so an existing library and its favourites stay valid.
- Disco writes the uptime to `/run/disco.alive` every 2 seconds from its drawing loop. The updater uses that to tell that a new version
  really runs.
- MPD holds the sound card alone. Disco pauses it before Sendspin plays, and the other way round.

## Tests

- `ui/tests/ipc_mpd_test.py`: the player link and the queue against a real MPD 0.24.
- `ui/tests/discfw_bt_test.py`: the Bluetooth switch, pairing, codecs and reconnecting, against a stand-in for `discsys`.
- `ui/tests/sendspin_connect_test.py`: finding the server, reconnecting and pairing, on a virtual network.
- `ui/tests/sendspin_output_test.py`: Sendspin timing, output switching and hand-over, with a sound card that runs fast or slow.

## Known limits

- MPD sometimes notices a skip, seek or pause late, up to 1.5 seconds with normal music. The bug is in MPD.
- Covers are kept on the card in `.diskos/artcache/`. Folders made by older versions are moved to the new layout as their songs come up.
- Linux on the Disc can set 16 MB of its 120 MB aside until the next restart (`HighAtomic` in `/proc/pagetypeinfo`). Disco notes it in
  its log and counts that memory as used (`ui/memlocked.h`). Keep the interface small.
- The Disc's flash rarely reads back wrong, which crashes the interface although the installed files are fine. discfw then reads the
  data again within 10 seconds, and Disco does so after its first crash.
- Time Zone "Automatic" does nothing. Choose the zone yourself.
- The equalizer presets are Disco's own approximations of FiiO's.
