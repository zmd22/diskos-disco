# Smart Playlists

> [!WARNING]
> **Highly experimental.** Expect mistakes, odd picks and changes. **You never have to use this:** it's off until you switch it on, and you can switch it
> off again at any time in **Settings › Library › Smart Playlists**. While it's off, nothing is scanned and it isn't in the Library. Everything else on the
> Disc works the same without it.

Playlists of songs that sound alike, made on the Disc. No internet and no account: Disco listens to your files, and nothing leaves the player.
They don't go by tags, dates or play counts.

![Like This Song, Albums Like This and the settings](img/smart-playlists.webp)

## On and off

One switch, off by default: **Settings › Library › Smart Playlists**.

- **On** adds Smart Playlists to the Library and starts the [sound scan](#the-sound-scan), by default only while the Disc charges.
- **Off** stops the scan and hides them. What was scanned stays on the Disc for the next time, about 3 MB for 28,000 songs. Your music files are only
  read, never changed.

## The playlists

**Library › Smart Playlists** starts from the song in the player, playing or paused:

- **Mix:** Like This Song without leaving the music: tap the title of the playing song, it is the first item there. The song plays on
  and the mix follows it, after anything waiting in your queue. Hold any other song in a list to start a mix from that one; Mix stands
  there in place of Play next.
- **Like This Song:** songs that sound close to it, the closest more often and earlier.
- **Song Journey:** each song is one of the closest to the one before it, so the music drifts slowly away from where it began.
- **Albums Like This:** albums whose songs, taken together, sound like the album of this song. Two albums with the same name, such as
  "Greatest Hits", count as two.

Every list and mix comes out a little different, and the last 200 songs you heard stay out while there are others to choose from.
A song is never in a playlist twice, not even as a copy on another album, and an artist gets three places at most. Play, shuffle, or keep the
list with **+ Playlist**. **Playlist Length** sets 20, 30, 50 or 100 songs.

**Follow Recent Songs** (off by default) is for Mix alone. It looks at the last five songs you let play, at least halfway and within the last three
hours, and what they have in common counts more: after a few warm, quiet songs, warm and quiet matters more than the key. The song the mix
starts from still leads. Songs that are nothing like it are left out, and with fewer than three others Mix works as usual.

## The sound scan

**The first scan is slow, but it only happens once.** Disco has to listen to every song before it can compare them, and that is a lot of work for the
Disc's processor. With 28,000 songs it takes about 9 hours at Full speed, and by calculation days at Background, the speed it starts with. After that,
only new and changed songs are scanned.

- **You don't have to wait for the end.** The playlists use the songs scanned so far. On our Disc with 28,000 songs, the picks already sounded great at 40 %.
- **Leave the Disc plugged in overnight.** It scans while it charges and goes on where it stopped.
- **In a hurry?** Set **Settings › Library › Smart Playlists › Scan Speed** to **Full speed**.

Disco has to hear every song once. The last row of the page shows how far it is and how long the rest will take, and a tap pauses it or lets
it go on. The playlists work from the start, with the songs scanned so far, and the scan jumps about in your library, so every part of it is there early on.
The song in the player is heard on the spot if it hasn't been yet.

| Setting | |
| --- | --- |
| Only When Charging | On by default: the scan stops when you unplug the Disc and goes on when you plug it in, each within about 10 seconds. A short notice says when unplugging paused it. |
| Scan Speed | **Background** (default) takes a quarter of one of the two processor cores. **Full speed** takes whatever nothing else wants; the Disc gets warmer and uses more power. |
| Listen To | **30 seconds** from the middle of each song (default), **1 minute** or the **Whole song**. Songs already scanned stay valid when you change it. |

It can stop at any time, also when the battery runs out: every finished song is saved, and only the one it was at is heard again. It waits
during a library scan, in the other working modes and while memory is short. New and changed songs are scanned after the next Rescan Library, or by
themselves with **Settings › Library › Rescan When Charging**.

Read: FLAC, ALAC, WAV, AIFF, MP3, AAC and Ogg Vorbis. **Not read:** Opus, WavPack, APE and WMA; those songs play as always but don't appear in
smart playlists. (DSD files don't play on Disco 5 at all.)

## What was measured

On one real Disc with 27,922 songs, at **Full speed** with **30 seconds** per song, over 3 minutes on battery with music playing:

| | |
|---|---|
| Speed | About 53 songs a minute, so about 9 hours for the whole library |
| Processor | Both cores together 86 % busy, music and screen included |
| Memory | Up to 8 MB for the scan; at least 43 MB stayed available |
| Battery temperature | From 33.0 to 34.5 °C |
| Playback | No errors logged |

Plugging in and unplugging was tried once each: the scan went on after 4 to 8 seconds and stopped after 6 to 10, and kept its count.

**Not known yet:** how long **Background** takes on a Disc (by calculation, days for a library this size), what a whole scan does to battery and
temperature. How good the picks are is a matter of taste: on this Disc they sounded great with 40 % of the songs scanned.

## How it works

The analysis is that of [bliss](https://github.com/Polochon-street/bliss-rs), the library behind blissify for MPD: 23 numbers for a song's tempo,
timbre, loudness and harmony. The distance between two songs is the distance between their numbers, with bliss's own weights.
Follow Recent Songs moves those weights as bliss's `variance_based_weight_matrix` does, but starts from bliss's own weights, compares with how much
your library differs, limits how far each one can move, and never lets tempo count more than usual.

- `sonic/` is the program that listens to one song at a time (Rust, GPL-3.0-only). It runs with the lowest priority and is the first to go when memory runs out.
- `ui/sonic.c` keeps the numbers in `/usr/data/diskos_sound.db` (108 bytes a song), runs the program and picks the songs.
- `ui/tests/sonic_test.py` tests stopping, resuming, damaged files and the picks.

A small test of our own, with 166 lo-fi tracks on a computer: of the ten songs closest to a song by its whole length, about 4 are found with
30 seconds and about 6 with one minute. Most of the other picks are close as well: with 30 seconds, 82 % are among the 40 closest. Your library
will give other numbers.
