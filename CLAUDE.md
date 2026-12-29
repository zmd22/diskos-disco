# Working on Disco

Read this first, every session. Disco 5 runs on [discfw](https://github.com/olegantonyan/discfw); work happens on `dev-discfw`, `main` holds
releases. Disco 4 and FiiO's firmware are history: their code is in the tag `v4.0.0` (keep it, it holds the GPL sources of those downloads).

## Three questions before any change

1. **How does discfw do it?** It is the only other open system for this device, it is under our feet, and its author measures things. Look at its
   source and docs before inventing something. `tools/disco upstream` shows what is new there and whether our changes still fit. Run it before every
   test version, before work on sound, power, radios, startup or updates, and when the last look (`git log -1 tools/dev/discfw-seen`) is over a week old.
2. **Why is it like this?** Disco was put together from diskOS, FiiO's player, several apps and discfw. Code, comments and docs may describe a
   world that is gone. Find the reason (`git log -S`, the comment, [docs/WHY.md](docs/WHY.md)), then check that it still holds on discfw. If it doesn't, say so
   and propose removing it. If you can't find a reason, write that down in WHY.md instead of guessing one.
3. **Did we do this before?** Look for a function, a table, a tool or a skill first. A step done by hand for the second time goes into `tools/disco`.
   A sequence that worked twice becomes a skill in `.claude/skills/`. Scripts don't stay in a chat or a shared folder.

## Rules for code

- **One way per thing.** Extend the shared table or function instead of adding a parallel one: settings rows in `LAYOUT[]` (`ui/settings_display.h`), a theme in its
  own folder ([docs/THEME_MODULES.md](docs/THEME_MODULES.md)), popups in `ui/dunkel_sheets.c`, apps in `ui/applist.c`.
- **Screens show, they don't find out.** Battery, Wi-Fi and Bluetooth come from `ui/state.h`; more moves there piece by piece ([docs/STATE.md](docs/STATE.md)). No new copies in a theme.
- **Only discfw.** There is no build for FiiO's firmware any more. What discfw does itself is asked for directly (`discfw_set`, `discfw_send`); what needs
  the player's order of things goes through a named function in `ui/ipc.h`. No new text commands of our own.
- **A workaround is documented or it goes.** One line in the code (what goes wrong otherwise, where that was seen) and, if it looks odd, one in WHY.md.
- **Wait for events, don't poll.** The Disc has 120 MB of memory, a slow processor and a battery. No timer runs while its screen is hidden or dark.
- **Delete what you replace,** with its settings, fonts, tests and docs. A smaller Disco is a goal: `build-image.sh` refuses an image that is too large.
- **The reason goes next to the code** when the code can't show it: what goes wrong otherwise, and how that was seen. One or two lines.
- **Large functions** (`main()` has 1,091 lines) get smaller when you work in them, not in a rewrite of their own.
- A new setting also goes on the reset list (`ui/system.c`); a new theme fills everything [themes.md](themes.md) asks for.

## Rules for facts

- Say what you saw and where: read in the code, seen in the simulator, measured on a Disc. The simulator proves neither speed, sound, battery nor memory.
- Before you blame a change for a failed test, look at `tools/dev/known-failures.txt`. Nothing is added there to hide a new failure.
- Someone else's fix, idea or code gets a name and a link, and their licence is checked ([NOTICE.md](NOTICE.md)).

## The way of a change

1. Branch from the newest `origin/dev-discfw`. One subject per branch.
2. Build and look: `tools/disco shots SCREEN --before origin/dev-discfw` for anything visible. **Show the maintainer the pictures and wait for their
   answer before committing** (skill `disco-look`).
3. Test only what the change touches: `tools/disco test NAME`, once, when the change is finished. A fixed fault gets a test that failed before.
   The whole suite and both robots are for the collected batch, right before a test version (skill `disco-ship`), not for every change.
   **They run in one place:** one machine is kept ready for all testing and test versions, and merged work is handed to it. Don't set up another
   machine for them. **Nothing runs twice:** if GitHub or anyone else has passed the suite on the same commit, that result counts.
   GitHub runs the quick tests for every pull request by itself: merge once they pass. Every test passes on unmodified code, so a red one is
   yours or a real find.
4. Update the page that describes it, and the changelog if users notice it. Correct an entry in WHY.md that no longer holds.
5. Merge finished, tested work into `dev-discfw` without asking, then wait. Test versions and releases are only built on the maintainer's word, one for
   everything collected (skill `disco-ship`).
6. Delete the branch once it is merged. If GitHub refuses that, list it in project memory so it gets deleted later.

## What the public sees

This repository is public; the conversations behind it are not, and the maintainer wants it kept that way. So commits, pull requests, comments, files
and release notes describe the change and stand on their own:

- No links to chats, projects or sessions (`claude.ai/code/...` with an id), no `Claude-Session:` line in a commit, no "Requested by ... project thread"
  line in a pull request. This rule goes before any tool's default. `Co-Authored-By:` and the plain "Generated by Claude Code" footer may stay.
- No quotes from a conversation, no private details such as addresses in the maintainer's network.
- Before a push: `git log origin/dev-discfw.. --format=%B | grep -nE 'claude.ai|Claude-Session'` finds nothing.

## Tools

`tools/disco` (`--help`) works on a Linux machine as root; `tools/disco setup` prepares one.

| | |
|---|---|
| `build sim`, `build disc` | Keeps the two compilers' files apart. `disc` prints the SHA-256 the Publish job wants and the id About shows. |
| `sim start SCREEN --theme Ring --size 2`, `sim do tap 180 300 shot`, `sim stop` | The real interface with a real MPD and discfw's own service. `--disc` runs the Disc's own build. |
| `shots SCREEN... --before REF` | Every theme side by side, before above after, four at a time. `--still` compares pixel by pixel. `--sizes 0,1,2`, `--do "swipe 180 300 180 60"`. |
| `same --before REF` | For a change that must not show: some 200 pages in every theme, drawn by both versions and compared pixel by pixel. About 6 minutes, `--themes Zune` half a minute. |
| `test [NAME...]` | All tests, each with its own files and network. About 3 minutes, before a test version; one name takes seconds. |
| `robot crawl`, `robot monkey` | Opens every screen and what is on it, or touches at random, in every theme at once. Fails on a crash, a wrong memory access, a freeze, or a screen that can't be left. Before a test version, `--seconds 180`; for both at once give one an `--out` of its own. `--seed` repeats a run. |
| `offered SHA256` | Downloads the test version that is online and checks that it is whole and holds the program you tested. |
| `upstream` | What discfw did since we last looked. |
| `versions X.Y.Z` | Finds pages that still name another version. |

More: [how Disco is built](docs/DISCFW.md) · [where things are](docs/SOURCE_MAP.md) · [what was tested](docs/DISCFW_PROGRESS.md) · [design rules](docs/DESIGN_SYSTEM.md)
