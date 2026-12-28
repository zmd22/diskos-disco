# How Disco 5 is built

[README](../README.md) · [Install and update](INSTALL.md) · [Why discfw](SWITCH_TO_DISCFW.md) · [What was tested](DISCFW_PROGRESS.md)

This page is for people who want to build Disco 5 or change it. [discfw](https://github.com/olegantonyan/discfw) is an open system for the Snowsky Disc:
MPD plays the music, and BlueZ and BlueALSA do Bluetooth. It replaces FiiO's root filesystem and keeps FiiO's boot loader and kernel. Disco takes the
place of discfw's own interface.

## What is different from Disco 4

- Gone with FiiO's player: DSD, SACD and DTS, the gain switch, Roon, DLNA, the FiiO phone app, AirPlay.
- Settings and menus leave out what does nothing here: Gain, Gapless, DSD Output, Play Through Folders and Default UI; Working mode has
  Playback, Sendspin In, Sendspin Out, USB storage, Bluetooth DAC and USB DAC. `settings_hidden()` in `ui/settings_order.h` holds the list of hidden settings.
- New: aptX and aptX HD without extra files, output to a USB DAC as soon as it is connected, gapless playback always on.
- Bluetooth is discfw's: it pairs, reconnects and picks the codec (aptX HD, aptX, AAC, SBC; LDAC when chosen under
  Bluetooth Codec), and Disco shows it. Headphones paired under FiiO's firmware have to be paired once more.
- Music Assistant (Sendspin) works as a receiver (Sendspin In), as before, and as a source (Sendspin Out, below). discfw does not take over the Wi-Fi password: set up Wi-Fi first.
- Updates come over Wi-Fi.
- MPD's network port is closed. Settings > Connectivity > MPD Remote Control opens it for MPD apps, without a password.

## Install

See [Install and update](INSTALL.md).

## Updates

**From GitHub:** Settings > System > Update Disco (up to 5.0.3: Settings > System > Maintenance). It offers the newest release, by its version number.

A Disc that has run a test version from before 5.0.0 keeps getting test versions, from the `discfw-dev` pre-release, and each release
too. To change that, turn on Debug Mode and run this on the Disc over SSH; `stable` is releases only, `nightly` adds test versions:

    discfw set ota.channel stable

**From your computer:** turn on Settings > System > Debug Mode, which shows the Disc's address and a password. Then:

    python3 discfw/send-update.py discfw-disco-....squashfs 192.168.1.50

The Disc takes any build that is newer than its own this way, whatever its version number.

Either way the Disc keeps the old version until the new one has proved itself. It downloads the image, checks its SHA-256, and
starts it once from the data partition. Only if Disco draws its screen and runs for 30 seconds without a crash is it written to
flash. Otherwise the Disc restarts into the version it had. It needs more than 40 % battery or a cable. Downloads from GitHub are
protected by HTTPS and the SHA-256 in the release; the images are not signed.

## Build

    make -C ui clean
    make -C ui CROSS=/opt/mipsel-n2008-musl-cross/bin/mipsel-linux-musl- mq_ui
    make -C ui CROSS=/opt/mipsel-n2008-musl-cross/bin/mipsel-linux-musl- diskos-artdec
    sonic/build-disc.sh /opt/mipsel-n2008-musl-cross/bin/mipsel-linux-musl-
    sudo discfw/build-image.sh discfw-1.0.2.squashfs OUTDIR

`discfw/slim-image.py` takes out what only discfw's own interface and AirPlay used (fonts, picture libraries, shairport-sync). To update over Wi-Fi a Disc
needs room for the whole image plus 2 MB on its own storage, so `build-image.sh` refuses an image larger than 5.2.0's.

`make clean` is needed after a build for the simulator. `build-image.sh` starts from discfw's released image (its
checksum is in the script), applies `discfw/rootfs.patch`, adds `discfw/overlay/` and the three programs, and writes the image and a
`.txt` file beside it. `sonic/build-disc.sh` needs [rustup](https://rustup.rs) and fetches the Rust version it wants.

- **Without `release`** the image is named after its build time and commit. For your own Disc.
- **With `release`** added to the `build-image.sh` command it is `discfw-disco-5.0.0.squashfs` and carries the number in
  `DISCO_VERSION` (`ui/version.h`). Commit first.

### Publish

The [Publish job](https://github.com/zmd22/diskos-disco/actions/workflows/publish.yml) on GitHub does it. It runs only when a maintainer
starts it for one version (Run workflow), never on a push or merge. Set the version everywhere, write `docs/releases/vX.Y.Z.md` and merge
into `dev-discfw` first. Start the job from `dev-discfw`: it has the newest version of these checks.

1. **`test`:** give the version, the full commit and the SHA-256 of the `ui/mq_ui` you built from that commit and checked. The job builds it
   again, stops if the result differs, and offers the image in the pre-release `discfw-dev`, to Discs that take test versions.
   Until the version is released, a later commit can go in under the same number: it replaces the earlier test build.
   With `DISCO_TEST_LABEL` in `ui/version.h` set to `"test"` the build keeps the number of the last release, or takes the next one when the
   maintainer names it: About shows "5.4.1 test" and the image is `discfw-disco-5.4.1-test.squashfs`. For a version for everyone, set the
   new number, empty the label, check that build and offer it here once more; the `release` step refuses a build with a label.
2. **`release`:** give the same version and commit, and the SHA-256 of the image from the first step (in its `.txt` file). The job makes that
   same image the release `vX.Y.Z`, marked "latest": every Disc on Disco 5 is offered it.

By hand it is the same: the image and its `.txt` file as `ota.txt`, uploaded last, to `discfw-dev`, and for a release to `vX.Y.Z` as well.
Discs look for `ota.txt` in the latest release, so each one needs both files. Never mark `discfw-dev` as "latest".

## How it fits together

| Part | File |
|---|---|
| Player: Disco's queue and order of songs, played through MPD | `ui/ipc_mpd.c` |
| Buttons, screen, volume, radios, power-off, updates, through discfw's service `discsys` | `ui/discfw.c` |
| Queue: kept in `ui/queue.c`, lined up behind the current song in MPD | `ui/ipc_mpd.c`, `ipc_queue_set` |
| Equalizer: presets in `/usr/data/diskos_eq.txt`, sent to discfw as one preset named Disco; its screens | `ui/eqstore.c`; `ui/eqcurve.c` |
| Startup: animation; which screens are built later | `ui/splash.c`; `ui/screenmgr.c`, `LATER[]` |
| Startup before Disco: the card is mounted next to the services, Disco is read into memory early | `rcS` in `discfw/rootfs.patch`; `discfw/overlay/etc/init.d/S15disco` |
| Bluetooth screen and requests, on top of `discsys` | `ui/bt_discfw.h` |
| Sendspin sound, through `aplay` | `ui/ss_alsa.h` |
| Sendspin Out: the sender; the switch and the volumes; the copy of the sound | `ui/ss_source.h`; `ui/ma_send.c`; `discfw/soundtap/soundtap.c` |
| Sound for moving themes: a library in front of discfw's equalizer plugin copies it in a coarse form to `/run/disco.tap` while a theme looks | `discfw/soundtap/`, `ui/soundtap.c` |
| Finding Music Assistant (mDNS both ways, port search) | `ui/ss_net.h` |
| Update page | `ui/system.c`, `system_discfw_update_open` |
| Changes to discfw's root filesystem | `discfw/rootfs.patch`, `discfw/overlay/` |

- Disco is installed as `/usr/bin/discui`, the name discfw starts, watches and updates.
- discfw mounts the card read-only. Here it is writable (playlists, lyrics, covers) and also visible as `/tmp/sdcard`, the path Disco
  has always used, so an existing library and its favourites stay valid.
- Disco writes the uptime to `/run/disco.alive` every 2 seconds from its drawing loop. The updater uses that to tell that a new version
  really runs.
- MPD holds the sound card alone. Disco pauses it before Sendspin plays, and the other way round.
- Sendspin Out: the library in front of MPD's output plugin copies the whole sound, before the equalizer, into `/run/disco.send` and passes on
  silence. The Sendspin helper reads it and sends it as 24-bit PCM, 44.1 or 48 kHz. So the equalizer works only on the Disc's own outputs.
  The Disc joins the speaker's group as a controller and sets its volume; the Disc then shows what the speaker has. Speakers without that
  (not Sendspin's own), and Bluetooth or USB headphones without a volume of their own on the Disc: the sent sound gets quieter instead.
  A source can't tell the server a title or a cover: Sendspin has no message for it, so Music Assistant shows the Disc's name. Each output's own level is kept in `ma_owed` and is back before that output sounds again.
- Setting up Music Assistant for it, once: under Settings, Players, the Disc shows up and needs setup. Choose "Connect unpaired with audio
  input", then a speaker under "Automatically play line-in on". From then on music starts there as soon as it plays on the Disc.

## Tests

`tools/disco test` runs all of them, `tools/disco test NAME` one. The larger ones:

- `tools/disco robot` ([`tools/dev/robot.py`](../tools/dev/robot.py), [`ui/tests/robot.c`](../ui/tests/robot.c)): a crawler and random touches in the real interface, in every theme. `tools/disco setup sim` builds the simulator for it
  from source ([`tools/dev/sim/`](../tools/dev/sim/), 2 minutes) and keeps it until its recipe changes. On GitHub it is the workflow Robots, started by hand.
- `ui/tests/ipc_mpd_test.py`: the player link and the queue against a real MPD 0.24.
- `ui/tests/eqstore_test.py`: the equalizer's presets; with `DISCFW_SRC=<discfw>/src` also that discfw sounds as the graph shows.
- `ui/tests/touch_queue_test.c`: quick taps while the screen is busy; how to build it stands at its top.
- `ui/tests/artcache_share_test.py`: one stored cover for all songs that carry it, and entries of older versions.
- `ui/tests/playlist_import_test.py`, `id3_tags_test.py`, `reset_keys_test.py`: importing playlists, reading MP3 tags, what a reset clears.
- `ui/tests/folder_order_test.py`: a folder plays in the order Browse Files shows.
- `ui/tests/discfw_bt_test.py`: the Bluetooth switch, pairing, codecs and reconnecting, against a stand-in for `discsys`.
- `ui/tests/sendspin_connect_test.py`: finding the server, reconnecting and pairing, on a virtual network.
- `ui/tests/sendspin_output_test.py`: Sendspin timing, output switching and hand-over, with a sound card that runs fast or slow.
- `ui/tests/sendspin_source_test.py`: Sendspin Out against aiosendspin, with a stand-in player: every sample, timing, pause, skip, reconnect.

## Known limits

- MPD sometimes notices a skip, seek or pause late, up to 1.5 seconds with normal music. The bug is in MPD.
- Covers are kept on the card in `.diskos/artcache/`, each picture once: `XX/<picture>/`, and `XX/songs` says which song has which (24 bytes a
  song, `ui/artcache.c`). Folders made by older versions, one per song, are taken over as their songs come up. After going back to 5.3.0 or
  older the covers are decoded again.
- Linux on the Disc can set 16 MB of its 120 MB aside until the next restart (`HighAtomic` in `/proc/pagetypeinfo`). Disco notes it in
  its log and counts that memory as used (`ui/memlocked.h`). Keep the interface small.
- The Disc's flash rarely reads back wrong, which crashes the interface although the installed files are fine. discfw then reads the
  data again within 10 seconds, and Disco does so after its first crash.
- Time Zone "Automatic" does nothing. Choose the zone yourself.
- The equalizer's ten built-in presets are Disco's own approximations of FiiO's.
