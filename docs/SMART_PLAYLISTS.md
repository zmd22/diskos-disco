# Smart Playlists

Playlists of songs that sound alike, made on the Disc. No internet and no account: Disco listens to your files, and nothing leaves the player.
They don't go by tags, dates or play counts.

**Off by default.** Turn them on in **Settings › Library › Smart Playlists**. Off stops the scan and hides them from the Library; what was
scanned is kept for the next time.

## The playlists

**Library › Smart Playlists** starts from the song in the player, playing or paused:

- **Like This Song:** the songs that sound closest to it, closest first.
- **Song Journey:** each song is the closest to the one before it, so the music drifts slowly away from where it began.
- **Albums Like This:** albums whose songs, taken together, sound like the album of this song.

A song is never in a playlist twice, not even as a copy on another album, and an artist gets three places at most. Play, shuffle, or keep the
list with **+ Playlist**. **Playlist Length** sets 20, 30, 50 or 100 songs.

## The sound scan

Disco has to hear every song once. The last row of the page shows how far it is and how long the rest will take, and a tap pauses it or lets
it go on. The playlists work from the start, with the songs scanned so far, and the scan jumps about in your library, so every part of it is there early on.
The song in the player is heard on the spot if it hasn't been yet.

| Setting | |
| --- | --- |
| Only When Charging | On by default: the scan stops a few seconds after you unplug the Disc, with a short notice, and goes on when you plug it in. |
| Scan Speed | **Background** (default) takes a quarter of one of the two processor cores. **Full speed** takes whatever nothing else wants. |
| Listen To | **30 seconds** from the middle of each song (default), **1 minute** or the **Whole song**. Songs already scanned stay valid when you change it. |

It can stop at any time, also when the battery runs out: every finished song is saved, and only the one it was at is heard again. It waits
during a library scan, in the other working modes and while memory is short. New and changed songs are scanned after the next Rescan Library.

Read: FLAC, ALAC, WAV, AIFF, MP3, AAC and Ogg Vorbis. **Not read:** Opus, WavPack, APE, WMA and DSD; those songs play as always but don't appear in
smart playlists.

## How it works

The analysis is that of [bliss](https://github.com/Polochon-street/bliss-rs), the library behind blissify for MPD: 23 numbers for a song's tempo,
timbre, loudness and harmony. The distance between two songs is the distance between their numbers, with bliss's own weights.

- `sonic/` is the program that listens to one song at a time (Rust, GPL-3.0-only). It runs with the lowest priority and is the first to go when memory runs out.
- `ui/sonic.c` keeps the numbers in `/usr/data/diskos_sound.db` (108 bytes a song), runs the program and picks the songs.
- `ui/tests/sonic_test.py` tests stopping, resuming, damaged files and the picks.

Measured with 166 songs on a computer: of the ten songs closest to a song by its whole length, about 8 are found with 30 seconds and 9 with one
minute. How long a scan takes on a real Disc has not been measured yet.
