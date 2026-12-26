# bliss-audio, the analysis only

The part of [bliss-audio](https://github.com/Polochon-street/bliss-rs) 0.14.0 that turns decoded music into 23 numbers, by Polochon-street
and its other authors, [GPL-3.0-only](LICENSE). blissify, the MPD program for playlists of similar songs, is built on the same library.

Left out: decoders, the song library, playlists, CUE sheets, Python bindings, tests and benchmarks. `sonic/src/main.rs` decodes with symphonia, and
`ui/sonic.c` keeps the songs and picks the playlists.

Changed for a player with 120 MB of memory and two slow cores. None of it changes how a value is worked out:

- `src/lib.rs` is new: one `Analyzer` that takes samples piece by piece and returns the 23 values.
- Smaller buffers between the analysis threads (`CHANNEL_CAPACITY`, `CHUNK_SIZE`) and in the chroma analysis (`FIFO_FRAMES`, `BLOCK_FRAMES`).

Checked against the unchanged library with 166 songs: 95 of 100 of the ten closest songs are the same, correlation of the distances 0.997.
Decoding and resampling, outside this folder, are not the library's own either.
