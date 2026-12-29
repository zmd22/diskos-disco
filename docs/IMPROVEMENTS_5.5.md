# What improved in 5.5, and how

[Release notes](releases/v5.5.0.md) · [Changelog](../CHANGELOG.md) · [What was tested](DISCFW_PROGRESS.md)

5.5.0 has one new feature you can see, an artist's albums in order of year. The rest is repair work: Bluetooth headphones that stayed silent, slow
downloads, jobs that ran for nothing, and a lot of code that no longer had a purpose. This page explains what was wrong, what we did about it, and how
we know.

"Measured" means on a real Disc, always the same one. What was only seen in the simulator (the real interface on a computer) says so.

**On this page:** [Bluetooth](#bluetooth-headphones-that-connect-by-themselves) · [Downloads](#downloads-from-a-network-share) ·
[Albums by year](#an-artists-albums-by-year) · [Less work](#less-work-for-nothing) · [Cleanup](#the-cleanup) ·
[One shared state](#one-shared-state-for-all-themes) · [Theme folders](#every-theme-in-a-folder-of-its-own) · [Testing](#testing) ·
[Damaged files](#damaged-files) · [The numbers](#the-numbers) · [Still open](#still-open)

## Bluetooth headphones that connect by themselves

**What was wrong.** Many headphones connect to the last player they know as soon as you switch them on. With one pair we tried, a Sennheiser MOMENTUM
True Wireless 4, there was no sound after that, and Play did nothing. Disconnecting and connecting again on the Disc helped.

**Why.** We recorded what the Disc and the headphones say to each other. Headphones that connect by themselves choose a codec and then open a channel for
the sound. Between those two steps, the Disc asked them which codecs they have. After that question, these headphones never opened the channel.

Our first two explanations were wrong: that Disco pressed Play too early, and that the sample rates didn't match. Only the recording showed the real order
of events.

**What changed**
- The Disc no longer asks in between. The question comes from the Bluetooth service of discfw 1.0.2, the system Disco runs on, so the fix changes one
  instruction there when the Disco image is built.
- Bluetooth runs at 44.1 kHz throughout. That is the rate these headphones choose, and the one of a CD. Before, the player sent 48 kHz.
- A song that plays while headphones connect waits a few seconds, then goes on in them. A paused song stays paused. When the headphones drop out, the song
  pauses instead of going on out loud.

**What it costs.** Headphones that connect by themselves keep the codec they chose. The one you set under Bluetooth Codec counts when you connect them from
the Disc.

**Result, measured:** before the fix, the Disc's log held 20 playback errors. With it, all four connections we looked at, some made by the headphones and some from
the Disc, had sound 5 to 10 seconds later, without an error. That's one pair of headphones, so if yours still stay silent, please
[tell us](https://github.com/zmd22/diskos-disco/issues).

We've also [offered a fix to discfw](https://github.com/olegantonyan/discfw/pull/22), which asks the same question a little later instead of leaving it out.
If it's taken up there, ours can go. (discfw's author found a better one, and Disco uses it since 5.5.1. The codec you set now counts for these headphones too. [Why](WHY.md))

## Downloads from a network share

**What was slow.** Everything on an SMB3 share arrives encrypted, and the Disc's processor has no instructions made for that. Disc Shelf also did one thing after
the other: receive, decrypt, write to the card, receive again.

**What changed**
- **Receiving and saving happen at the same time.** One part writes to the card while the next three pieces are already on their way.
- **Decryption uses the processor's vector unit,** which works on 16 bytes at once. That takes about a third of the instructions (counted, not timed). Before
  using it, Disco checks that it gives the same result as the ordinary way.
- **Navidrome downloads** no longer wait for the card at the end of every song. They write in small portions instead.
- **Your music goes first.** A download gives way to the player, on the processor and on the card.

**Result, measured:** SMB went from 2.3 to about 3.3 MB/s. Music through a cable played on without a problem during the download. Navidrome stayed the
same, at almost 4 MB/s, although our calculation on a computer had promised a little more.

**Bluetooth during a download** can still skip, because Wi-Fi and Bluetooth share one radio. Software can't change that, so Disc Shelf now says it while your
sound goes to Bluetooth.

Two smaller things in Disc Shelf: when you leave it during a download, it says "Downloading in background". And the Navidrome | SMB switch sits lower, because
touching it could pull down Quick Settings.

## An artist's albums by year

Artist › Albums now runs from the oldest album to the newest. Disco reads the year from the songs' tags. If the songs of an album
disagree, the most common year counts, and in a tie the later one. Albums without a year come last, by name. All other lists keep their order.

Disco didn't save the year before, so **it needs one Rescan Library after the update** (Settings › Library). If you use Rescan When Charging, the Disc does
it by itself the next time it charges.

## Less work for nothing

- **Covers with the screen off.** Disco prepares album covers in advance while the screen is dark. After every start, and after every change of theme, it went
  through all albums again, including the finished ones. With a large library, that kept 4.7 % of one processor core busy and read 1.5 MB per second from the
  card, for minutes on end (measured). Now it keeps a list of the finished albums. The first time after the update it still goes through all of them. In the simulator,
  the start after that read nothing from the card.
- **Album Art Cache on "Idle & Charging"** never did anything: it waited for a charging current that the Disc always reports as 0. It works now.
- **Quick Settings** repainted with every report from the player, and in Braun a timer ran even while they were closed. Now there is one timer for eleven themes, and it only
  runs while they're open. Null has its own. This also fixed a fault: in Zune and Graphite, Bluetooth stayed on "starting" while no music played.
- **Disc Shelf** wakes the processor 15 instead of 65 times a second while its page is open and nothing is loading (simulator).

We haven't measured what this does for the battery.

## The cleanup

Until version 4, Disco ran on FiiO's firmware. When it moved to discfw, much of the old code stayed: ways around faults in FiiO's player, guesses about things
that discfw simply tells you, and files for a player that is no longer there.

- **Commands go straight to discfw and to the player, MPD.** Before, Disco wrote every command the way FiiO's player wanted it, and another part translated it back.
- **Playing or paused comes from the player.** Disco used to guess it from whether the position moved, because FiiO's player reported it wrongly. A pause from another
  app now shows at once instead of after 1.6 seconds.
- **Battery, screen brightness, the USB DAC's sample rate and the clock** go through discfw. Before, Disco read or set them itself, next to discfw.
- **Disco 4's parts are gone:** its installer, flasher, updater and Windows app, unused fonts, drivers for other devices, old pictures. The source went from
  2,579 files and 182 MB to 1,662 files and 94 MB. It's all still in the Git history,
  and Disco 4 as a whole in its [tag `v4.0.0`](https://github.com/zmd22/diskos-disco/tree/v4.0.0).
- **What looks odd and stays** is written down with its reason, in [Why is it like this?](WHY.md)

**Faults found on the way, now fixed:**
- The Disc said "Shutting down" when it was restarting.
- A queued song from a CUE sheet showed the length of the whole file.
- Reset Disco Settings left Ring's settings behind.

## One shared state for all themes

Every theme used to keep its own copy of what the Disc is doing. The battery level alone was stored in 22 places, and every 3 seconds all of it was handed
out again, changed or not. Each new theme needed the same work once more, and each could get it wrong in its own way.

Now battery, Wi-Fi, Bluetooth, clock, weather, song and cover are kept in one place, and a screen is told when one of them changes. Nothing should look
different, and we compared the themes' pictures from before and after to make sure. [How it works](STATE.md)

## Every theme in a folder of its own

The code asked "is this Zune?" or "is this Ring?" in about 1,200 places in 80 files. Now each of the twelve themes has a folder with its colours, type,
settings and own screens, and the rest of Disco no longer knows them by name. Remove a folder, and Disco still builds and runs without that theme.

To check that nothing changed, we drew more than 4,000 screens across all twelve themes with the old and the new version and compared them pixel by pixel.
[How a theme is built](THEME_MODULES.md)

You won't notice this one today. It makes themes easier to add and repair.

## Testing

- **Every test passes.** Some had been failing for so long that a red result meant nothing. They're up to date now and run by themselves for every change.
- **Two robots use Disco in every theme.** One opens every screen it can find, the other taps, holds and swipes at random. They fail if Disco crashes, freezes, reads
  memory it shouldn't, or gets stuck on a screen. The idea comes from discfw.

**What they found, now fixed:**
- A playlist's menu, "Remove from Favourites?" and "Restart now?" stayed open over the next screen after a swipe back.
- Sendspin's pairing token stayed on the screen until you touched Close.
- The hint "Tap title for more" kept coming back after you had done it.
- Two places read memory they shouldn't have: the play buttons, and the drawing of shadows.

Two visible faults were found by using the Disc: Graphite's Music screen was hard to read if another theme was set to the full cover, and the Disc Shelf switch
sat too high.

## Damaged files

A broken file on your card, or a strange answer from a server, shouldn't bring Disco down. A new test takes good songs, covers, playlists, lyrics and server
answers, damages them thousands of times, and feeds them to the 14 parts of Disco that read such things. It found two harmless mistakes, both fixed.

The program also has a guard now that stops it when a fault overwrites part of its memory, instead of letting it carry on with wrong data. This makes it 0.6 % larger. Whether it
costs any speed hasn't been measured.

## The numbers

All measured on one Disc.

| | Before | Now |
|---|---|---|
| Download from an SMB share | 2.3 MB/s | about 3.3 MB/s |
| Download from Navidrome | almost 4 MB/s | the same |
| Headphones that connect by themselves (one pair) | no sound | sound after 5 to 10 seconds |

And in a test version shortly before 5.5.0, to see whether the rebuilding had made Disco heavier. It hasn't: at rest it needed 1 to 4 % and 13 to 17 MB five days earlier.

| | |
|---|---|
| Interface while a song plays, screen on, not touched | 1.4 to 1.6 % of one processor core |
| Interface while scrolling | 24 % on average, 44 % at most |
| Memory for the interface | 13 to 15 MB |
| Memory still available | 50 MB |

## Still open

- Battery life hasn't been measured.
- Stopping an SMB download and going on with **Continue** has only been tried on a computer.
- The shorter work on covers has only been seen in the simulator.
- Bluetooth was tried with one pair of headphones.
- The **DRE** switch under Audio has no effect. discfw has already fixed this in its source, and Disco will get it with discfw's next release.
