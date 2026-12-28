# Why is it like this?

Disco grew out of diskOS on FiiO's player and moved to discfw later. This page lists what looks odd, where it comes from and what should happen to it.
Looked at on 2026-12-28, commit `412b350` (the code of Disco 5.4.1). **Nothing here is ordered work:** the maintainer decides. Correct an entry when it no longer holds.

## Worth changing

| What | Why it is like that | Proposal |
|---|---|---|
| **The DRE switch in Audio does nothing.** DRE is always on. | FiiO's kernel driver writes the wrong register, and discfw 1.0.2 used it. discfw fixed that on 2026-12-27 (`333540e`), after its last release. Read in both sources, not measured on a Disc. | Take discfw's next release (1.0.3) as the base. discfw then turns DRE off by default; Disco sends "on" (`audio_dre`, 1), because FiiO's player had it on. Decide which it should be. |
| **`fix-dac-filter.py` changes machine code** inside discfw's finished program. | The filter fix existed only in discfw's source. | Goes with the same step. `rootfs.patch` and `slim-image.py` already work on the nightly image of 2026-12-27; nothing was started or published from it. |
| **Disco 4 is still in here.** At least 7,821 of 125,446 lines in `ui/` are functions that never get into the Disco 5 program: most in `bt.c` (1,368), `ota.c` (805), `eqcustom.c` (671), `main.c` (615), `musicdb.c` (581), `ipc.c` (545). Around it 63 MB: installer, flasher, Windows app, `payload/`, `vendor/`, source archives. | Both versions were built from one tree while the move to discfw was tried. | Remove it from `dev-discfw`, in steps, with the tests that check only that code. The build for FiiO's firmware no longer compiles here anyway (`ui/sendspin.c`). Disco 4 stays complete in tag `v4.0.0` and branch `dev`. Before the archives go: make sure the 4.0.0 download still points to its GPL sources. |
| **Disco still speaks FiiO's language.** A switch becomes `"0812000C0000"` (0 means on), and `ipc_mpd.c` translates it back. About 70 places send such frames. | Those were the commands of FiiO's player, found by taking it apart. The translator let the interface move over unchanged. | One named function per command, whenever that area is worked on. |
| **Settings live in three places:** `diskos.conf`, discfw's own, and a database shaped like FiiO's that Disco creates for itself (`SYSCONFIG`, `discfw.c`) only to read values back. | FiiO's player owned that database. | discfw owns what discfw does, `diskos.conf` the rest. Needs care: play mode, rotation, volume keys and idle power-off are read back from it at start. |
| **The simulator's programs have no recipe.** MPD and discsys come out of an archive in the project files, built by hand once. | Quickest way at the time. | Build them with discfw's own `scripts/host-build`, from the version in our image. |
| **No test looks at every screen by itself.** | Disco's screens can only be touched by position. | discfw's interface has a socket for tests: "tap the row called X", "what is on screen", and a crawler that opens everything. The strongest idea to take over. |

## Odd, but right

| What | Reason |
|---|---|
| Disco reads the card itself instead of using MPD's library. | Duplicates, books, moods, folder order and search need more than MPD offers, and Disco's list is made for 28,000 songs in 120 MB. |
| The library is in `/usr/data/fiio/db/song.db`, in FiiO's format, and the card is also at `/tmp/sdcard`. | Libraries and favourites from Disco 4 stay valid. Only the name is old. |
| Disco is installed as `discui`. | discfw starts, watches and updates its interface by that name. |
| The status check every 3 seconds goes on with the screen off. | It kept FiiO's player from freezing the Disc. Probably not needed on discfw, but it costs next to nothing, and only a long run on a Disc could prove it. |
| 176 font files, 51 MB of source. | Generated, one per theme and size, because LVGL draws fixed sizes. The three Japanese ones are 5 MB of the program's 16. New themes: as few sizes as possible. |
| `main()` with 1,091 lines, `ui.c` with 7,000. | Grown. It works, and splitting it brings only risk while nobody works on it. |

## Cleared up on 2026-12-28

- **Tests nobody could trust.** 13 "always failed", so nobody ran them all. Most of the noise was the way they were started: against FiiO's build, sharing files,
  without the Sendspin library. `tools/disco test` runs all 79 separately in about 3 minutes; nine fail for reasons noted in `tools/dev/known-failures.txt`.
- That run found a real fault: **Reset Disco Settings left Ring's settings behind.** Fixed.
- **Three ways to take a picture,** each with fixed themes and paths: replaced by `tools/disco shots`.
- **Pages that sent people to the wrong branch** (`handoff.md`, `docs/DEV_WORKFLOW.md`): `CLAUDE.md` is the one place to start.
