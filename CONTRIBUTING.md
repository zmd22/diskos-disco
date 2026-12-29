# Contributing

Disco runs on real hardware that a bad change can stop from starting. These rules keep contributions safe and legally clean.

## Rules

1. **Say what you tested and where:** in the simulator, or on a real Disc. Changes to startup, updates, power, the card or sound need a real Disc before
   they're called working.
2. **Be honest about limits.** Don't imply something works until it's verified.
3. **Problems in the system underneath** (Wi-Fi, Bluetooth, sound output, the updater, the flasher) usually belong to
   [discfw](https://github.com/olegantonyan/discfw).

How to build, look and test: [CLAUDE.md](CLAUDE.md), which holds for people and for coding assistants alike. Branch from `dev-discfw`; `main` holds releases.

## Licensing

- `ui/`, `sonic/` and what they contain: **GPL-3.0-or-later**, unless a file or [NOTICE.md](NOTICE.md) says otherwise. Everything else is **MIT**.
  Contributions take the licence of the files they touch. Sign off commits (`git commit -s`, DCO).
- Never upload FiiO's firmware or anything taken from it.
- New third-party code, fonts or data: add the licence to [licenses/](licenses/README.md) and a line to `NOTICE.md`.
- No serial numbers, MAC addresses, passwords or keys in commits.

## Issues

Include the version and build id from **Settings › System › About**, what you did, and what you expected. Don't post serials, MACs or firmware.
