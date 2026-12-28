# Security policy

Disco runs with full rights on the player and talks to your network, so security and safety reports are prioritised. Problems in the system underneath, the
updater or the flasher also concern [discfw](https://github.com/olegantonyan/discfw).

## Reporting

**Don't open a public issue.** Use GitHub private vulnerability reporting (**Security › Report a vulnerability**).

Include the issue and reproduction steps, impact (code run on the Disc, data or
passwords exposed, a Disc that no longer starts) and the version from Settings › System › About. Redact serials, MAC addresses and network credentials.

## Especially in scope

- **Untrusted input:** crafted songs, covers, playlists, lyrics or answers from a server that run code or write where they shouldn't.
- **The network:** Sendspin, Last.fm setup, Disc Shelf and Update Disco. What Disco sends: [Privacy](docs/PRIVACY.md).
- **Bricking:** any sequence that leaves a Disc unrecoverable.

## Debug Mode

**Settings › System › Debug Mode** (off by default) lets you in over Wi-Fi by SSH with **root access**. Each time it is turned on it makes a new random
password and hands it to discfw, which runs the SSH server. Turning it off removes the password. Without one, SSH accepts only a key you put on the Disc.

The password is also stored **in plain text** in `/usr/data/sshd/current_pw` (0600, root), so that the screen can still show it after a restart.

In scope: leaking that password, or a password that still works after Debug Mode was turned off.

## Response

Hobby project, no SLA. Expect acknowledgement within about a week; confirmed device-safety fixes are called out in
release notes.

## Supported versions

Latest release only; no backports. Disco 4 is no longer supported: [move to Disco 5](docs/INSTALL.md).
