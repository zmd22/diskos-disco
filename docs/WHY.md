# Why is it like this?

Disco grew out of diskOS on FiiO's player and moved to discfw later. This page lists what looks odd, where it comes from and what should happen to it.
Last looked through on 2026-12-28, the entries about discfw on 2026-12-30. **Nothing under "Worth changing" is ordered work:** the maintainer decides. Correct an entry when it no longer holds.

## Worth changing

| What | Why it is like that | Proposal |
|---|---|---|
| **The DRE switch in Audio does nothing.** DRE is always on. | FiiO's kernel driver writes the wrong register, and discfw 1.0.2 used it. discfw fixed that in 1.0.3 (`333540e`). Read in both sources, not measured on a Disc. | Take discfw 1.0.3 as the base. Its own default is off, but Disco sends "on" (`audio_dre`, 1) at every start, because FiiO's player had it on. So the sound stays as it is and the switch starts to work. |
| **`fix-dac-filter.py` changes machine code** inside discfw's finished program. | discfw 1.0.2 has the fault, 1.0.3 has discfw's own fix. | Goes with the same step; the script refuses 1.0.3's `discd`. `rootfs.patch` and `slim-image.py` work on the released 1.0.3 image; nothing was started or published from it. |

## Odd, but right

| What | Reason |
|---|---|
| Settings live in three places: `diskos.conf`, discfw's own, and a database shaped like FiiO's (`SYSCONFIG`). | Play mode, rotation, volume keys, the time server and idle power-off are kept in that database, so they survive going back to FiiO's firmware. discfw is told of them at the start. One pair of functions reads and writes it (`sysconfig.c`). The maintainer turned down moving settings around, so it stays. |
| The charge limit is written there too (`CHARGE_PROTECT`), though Disco never reads it. | Only for someone who goes back to FiiO's firmware. |
| Disco writes the screen's light itself in two cases (`ui_backlight`): the screensaver's low light, and the dark after Screen Off. | discfw has no command for either. Its "off" also puts the touch panel to sleep, and then a touch couldn't wake the Disc. Everything else (level, waking, Lock on Timeout) goes through discfw. |
| A press of the power button on a screen that Disco had darkened makes Disco ask for "on". | discfw thinks that screen is lit, so its button switches off what was meant to wake. |
| While an app runs, Disco asks the kernel whether Volume Up is held (`discfw_volup_held`). | Holding it for 3 seconds closes a hung app. discfw reports a long press when it starts, never when it ends. It asks the kernel the same way for its own power button. |
| The USB DAC and USB storage screens read `/sys/class/udc`. | discfw's "usb" means power on the cable, not that a computer has found the Disc. |
| Wi-Fi networks are listed, joined and forgotten through `wpa_supplicant`'s socket, not discfw's `wifi` commands. | discfw does it the same way underneath, so nothing is gained for the user, and mistakes would lock people out of Wi-Fi updates. Its list is also in another order. Could go, about 350 lines, if someone tries it on a Disc with several networks. |
| libsmb2 has a second AES of ours for the processor's vector unit (`aes128ccm-msa.c`). | SMB3 encrypts everything and the Disc has no AES instructions; this takes about a third of the instructions of the table version (counted, not timed on a Disc). It is used only if the kernel reports the unit and a first check gives the tables' result. |
| The compiler guards the stack (`GUARD` in `ui/Makefile`), but the program isn't marked for a stack that can't run code, nor loaded at a random address. | Without the first, this processor's kernel may be stopped: Linux 4.4 on MIPS runs an instruction from the stack when it has to calculate a floating-point branch itself. The second makes every access to a global slower on MIPS. LVGL and SQLite have no guard: they run most, and no file from outside reaches LVGL unchecked. |
| Downloads wait for the card every 2 MB and drop what is written from memory (`ds_card_flush`). | Unwritten data fills the Disc's 120 MB: a fast copy to the card once made the kernel end MPD. A flush only at the end of a song also leaves the network idle. |
| A few settings are read but can't be set any more (`dunkel_art`, `simple_title_al`, `disco_imm`). | Choices made in older versions still count. |
| Disco counts the idle time before power-off itself. | discfw's own timer knows MPD, Bluetooth and buttons, but not Sendspin or a Disc Shelf download, which must keep the Disc on too. And Disco closes the library before it asks discfw to switch off. discfw's timer is set to 0. |
| Disco brings its own `bluetoothd` (`discfw/bluez/`), discfw 1.0.2's with two patches. | Headphones that connect by themselves choose a codec, then open the sound channel. discfw 1.0.2 asks for their codecs before it has answered their choice, and a MOMENTUM TW 4 then never opens it: no sound. Asking after the channel is open, our first idea, breaks a Lenovo LP23, says discfw's author. His patch asks right after the answer; the second one is BlueZ's fix for the crash he saw. Recorded on a Disc with the MOMENTUM: 2 of 2 connections with sound. 5.5.0 left the question out by changing one instruction, so the codec set in Disco didn't count. | Goes with discfw 1.0.3 as the base, which has both patches ([pull request](https://github.com/olegantonyan/discfw/pull/22)): code and data of its `bluetoothd` are the same as ours, byte for byte. |
| Bluetooth runs at 44.1 kHz, discfw's at 48, and Opus is off. | Headphones that connect by themselves choose the rate, and the MOMENTUM chooses 44.1. MPD asked for 48, which needs the sound set up again right after they connect. Now BlueALSA only offers 44.1 and MPD sends that (`S35radio`, `mpd-run` in `discfw/rootfs.patch`). Opus only exists at 48, and Disco never offered it. The `bluetoothd` above was tried on a Disc this way, not at 48. |
| Music waits about 5 seconds when Bluetooth headphones connect. | Made for the fault two entries up before its cause was known: waiting didn't help. It keeps a song from going on out loud when the headphones drop out (`dfw_hold` in `ui/bt_discfw.h`), and covers discfw changing to the codec set in Disco, 2 seconds after they connect. |
| On-screen skips go out at most every 300 ms. | Each new song starts a cover, lyrics and history. A burst of skips brought the interface down on a Disc with Disco 4; not tried again on discfw. |
| Books (`.m4b`) are moved out of the song table and play from a hidden playlist (id below 0). | They must not turn up in Shuffle or All Songs. Libraries from FiiO's firmware or old versions still have them there, so it is checked at every start. |
| Playlists have two tables of names. | One is FiiO's, one Disco's. Kept in step, so lists survive switching in both directions. |
| Disco reads the card itself instead of using MPD's library. | Duplicates, books, moods, folder order and search need more than MPD offers, and Disco's list is made for 28,000 songs in 120 MB. |
| The library is in `/usr/data/fiio/db/song.db`, in FiiO's format, and the card is also at `/tmp/sdcard`. | Libraries and favourites from Disco 4 stay valid. Only the name is old. |
| Disco is installed as `discui`. | discfw starts, watches and updates its interface by that name. |
| The status check every 3 seconds goes on with the screen off. | It kept FiiO's player from freezing the Disc. Probably not needed on discfw, but it costs next to nothing, and only a long run on a Disc could prove it. |
| About 160 font files. | Generated, one per theme and size, because LVGL draws fixed sizes. The three Japanese ones are 5 MB of the program's 16. New themes: as few sizes as possible. |
| `main()` with 1,091 lines, `ui.c` with 7,000. | Grown. It works, and splitting it brings only risk while nobody works on it. |

## Cleared up on 2026-12-28

- **Disco spoke FiiO's language.** A switch became `"0812000C0000"` (0 meant on), and `ipc_mpd.c` translated it back, in about 70 places. Now there is a function
  with a name for each thing (`ui/ipc.h`), and sound, volume and buttons go straight to discfw.
- **Playing or paused was guessed** from whether the position moved, because FiiO's player reported it wrongly. MPD says it, so a pause shows without the
  1.6 seconds the guess needed.
- **Nine places opened FiiO's settings database** on their own. Now `sysconfig.c` does.
- Gone with that: retries, health checks and waiting times for FiiO's player, and the takeover of its idle power-off.
- **Tests nobody could trust.** 13 "always failed", so nobody ran them all. Most of the noise was the way they were started: against FiiO's build, sharing files,
  without the Sendspin library. `tools/disco test` runs all of them separately in about 3 minutes; since then the last six that failed were brought up to date, so a red test means something.
- That run found a real fault: **Reset Disco Settings left Ring's settings behind.** Fixed.
- **Three ways to take a picture,** each with fixed themes and paths: replaced by `tools/disco shots`.
- **Pages that sent people to the wrong branch:** `CLAUDE.md` is the one place to start.
- **Disco 4 was still in here,** because both versions were built from one tree while the move to discfw was tried. Gone: the code only FiiO's firmware used
  and its tests, the installer, flasher, Windows app, prebuilt programs and source archives. The tag `v4.0.0` keeps all of it, also as the GPL sources of the
  4.0.0 downloads, so it must stay.
- **Disco read the hardware next to discfw.** The battery came from the kernel's files with rules that guessed whether the cable was in; now discfw's
  service says it. The same goes for the screen's level and waking, the USB DAC's sample rate and setting the clock. Volume Up was read from the chip's
  registers through `/dev/mem`.
- **The album art cache's "Idle & Charging" never ran on discfw:** it waited for a charging current that FiiO's kernel always gives as 0.
- **Files nobody used:** 13 fonts, LVGL's drivers and libraries for other devices, pictures of old versions, licence texts twice, design mock-ups. All of it is
  still in the Git history.
