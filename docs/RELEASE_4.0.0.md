# 4.0.0 release record

Fresh static MIPS32r2/o32/FP64/NaN2008 build using GCC 11.2.0 / musl 1.2.6 / binutils 2.44 (the versions pinned in `ui/toolchain/mcm-config.mak`), with `-ffp-contract=off`. Built from a clean export of commit `07eee6c1e0e699db03590e17a158c11972699d8f` (version 4.0.0, empty test label); the exact tracked UI snapshot is recorded in `payload/mq_ui.build.json`.

Binary size: 8294060 bytes (3.7.2: 8111948).
Binary SHA-256: `f6b550ec1f4b7879dd801f2b37463b8307237bacb9d7cc709f16141f233197b2`
Binary MD5: `37c0d97fd2be3a62e837b0e051d66481`

What changed from 3.7.2: Dunkel (preset 16), a near-black theme with Inter type and one accent from the album art, is the default for a fresh configuration (`fork_config_migrate`); existing `theme_preset` values are kept. Its Music screen is home, with bottom sheets for the menu, track menu and library hold menu, Next up from the right edge, cover gestures (swipe to skip, double-tap to play or pause, hold for the clock) and a 192 px cover pre-scaled once per track into a 240 px buffer. A straight scroll pill, black Search keys and Dunkel-specific hints. USB-C out (row 100: source 0 with the USB route) is in every theme's Working mode list. The rest of the source was reformatted, de-duplicated and moved to headers with no intended behaviour change; the device build has no own warnings. No audio-path or update-path code changed. The separate `payload/diskos-artdec` helper is unchanged.

Validation: the ELF is static MIPS32r2/o32/FP64/NaN2008; release preflight checks source/version/ELF/binary checksums. Host: host-render, `check-theme` and the host test suite; renders of the other themes against 3.7.2 differ only on the Working mode, About and Theme detail pages. The same source labelled 4.0.0-test5 was tested on the maintainer's Disc; this exact binary has not itself been physically tested.

[Release notes](releases/v4.0.0.md).
