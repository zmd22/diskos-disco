---
name: disco-upstream
description: Use to check in with discfw, the system Disco runs on - before a test version, before work on sound, power, radios, startup or updates, or when the last look is over a week old.
---
# Checking in with discfw

1. `tools/disco upstream` lists the changes since the commit in `tools/dev/discfw-seen`, sorts them by what is in our image, and tries our patch on their newest
   source. The source is then in `/var/tmp/disco/discfw`.
2. Read the diffs, not only the titles: first `src/discd`, `src/discsys`, `src/common`, `src/ota`, `board/`, `patches/`. Then `docs/`, which holds measurements
   of this device. `src/discui` is their interface: ideas, not code to copy unseen.
3. For each change that matters, one of these:
   - **We have the same fault.** Prove it in our tree, fix it or name the release that brings the fix.
   - **It replaces a workaround of ours.** Note in `docs/WHY.md` what can go, and when.
   - **It breaks us.** Settings we send (`grep -rn discfw_set ui/`), files we patch, files `slim-image.py` removes.
   - **Their way of working is better.** Propose it for `CLAUDE.md`.
   - **A feature worth having.** Tell the maintainer in one line. Don't build it unasked.
4. A new base image (`BASE_VERSION` in `discfw/build-image.sh`) is a change of its own: only a release, never a nightly build, in a test version the maintainer
   knows about, with sound, Wi-Fi, Bluetooth, power button, update and going back tried on their Disc.
5. Write the commit you looked at into `tools/dev/discfw-seen`, and report in a few lines. Found a fault in discfw itself? Offer the maintainer a report for its
   author; don't post one.
