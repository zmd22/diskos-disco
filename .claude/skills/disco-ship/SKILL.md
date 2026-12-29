---
name: disco-ship
description: Use when the maintainer orders a test version for their Disc or a release of Disco for everyone. Covers checks, version numbers, the Publish job and what to record.
---
# Getting Disco onto Discs

Only on the maintainer's word, each time. A **test version** goes to their Disc (pre-release `discfw-dev`) and keeps the last release's number with "test",
or takes the next one when they name it.
A **release** gets a new number and goes to everyone. The details are in `docs/DISCFW.md`, "Publish"; this is the order that has worked.

## Test version
1. Ask in the project whether another thread is about to merge. Then take the newest `dev-discfw`; everything in it goes along.
2. `tools/disco upstream`: is there a new discfw release, or a fix that touches us? Mention it, don't slip it in.
3. The whole batch is tested once, on the commit that will be built, on the one machine that is kept ready for testing (`tools/disco setup` prepares
   a new one in about 90 seconds). A result for the same commit counts, wherever it ran; nothing is run again to be sure:
   - The suite: GitHub runs it for every merge into `dev-discfw`. Take that result if it is for this commit:
     `gh api 'repos/zmd22/diskos-disco/actions/workflows/test.yml/runs?head_sha=FULL_COMMIT' --jq '.workflow_runs[]|[.event,.status,.conclusion]|@tsv'`.
     Only without one: `tools/disco test` (about 4 minutes).
   - `tools/disco versions` (it must say that builds call themselves "test").
   - `tools/disco robot crawl --seconds 180` and `tools/disco robot monkey --seconds 180 --seed MMDD`. Start the second when the first one has built
     its program, with an `--out` of its own; then both run side by side in under 4 minutes.
   - A red one is looked into, never just repeated: `--out DIR` holds its picture and last touches. If the fault is Disco's, fix it, then rerun only
     what failed; if it is the robot's, prove that and correct the robot. New merges into `ui/` start this step again.
4. `tools/disco build disc` on a committed, pushed tree. Run that build once in the simulator, `tools/disco sim start --disc`, and look at play, pause
   and what the batch changed (`sim do ... shot`): faults of the Disc's own compiler show only there. `mpc -h /run/mpd.sock next` or `pause` acts
   like another app. Don't `clear` or `add` that way: Disco names songs from its own list and then shows the wrong one.
5. Start the Publish job, `ref=dev-discfw`:
   `gh api -X POST repos/zmd22/diskos-disco/actions/workflows/publish.yml/dispatches -f ref=dev-discfw -f 'inputs[kind]=test' -f 'inputs[version]=X.Y.Z' -f 'inputs[commit]=FULL_COMMIT' -f 'inputs[sha256]=SHA_OF_MQ_UI'`
   It takes about 3 minutes, builds again and stops if the result differs. `kind=test` reaches only Discs that take test versions.
6. `tools/disco offered SHA_OF_MQ_UI` downloads it as a Disc would and compares. The latest release must still be the old one.
7. Tell the maintainer: what is new, what to try, the id About shows, which version to go back to, what no real Disc has run yet.

## Release
1. New number in `ui/version.h`, `DISCO_TEST_LABEL` to `""`, `docs/releases/vX.Y.Z.md`, changelog, README, guides, website. `tools/disco versions X.Y.Z` finds
   what is missing. The number is the only difference to the build the maintainer tested, unless they agreed to more.
2. Publish as `kind=test`, check the download, then `kind=release` with the SHA-256 of the image (in its `.txt` file).
3. Check "latest", merge `dev-discfw` into `main`, look at the website, then set the label back to `"test"` on `dev-discfw`.
4. Copy the image, `ota.txt` and sums to the project files.

## Always
Commits, pull requests and release notes carry no links to chats (`CLAUDE.md`, "What the public sees").
Add a row to `docs/DISCFW_PROGRESS.md` and to project memory: commit, id, contents, what is untested. If publishing fails, keep the built files in the project
files under `unpushed/` with a note, and say so.
