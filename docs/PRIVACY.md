# Privacy and network use

Everything Disco 5 sends over the network. Based on the source in [`ui/`](../ui/) and [discfw](https://github.com/olegantonyan/discfw); a good-faith
summary, not a guarantee. For Disco 4, see [its privacy page](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/PRIVACY.md).

## Installing

discfw-flasher is a separate program. With **Use an image file** it writes your downloaded file. It contacts GitHub when you choose its download option, and
FiiO's server when you restore FiiO's firmware.

## On the Disc

Every request exposes the Disc's public IP to the contacted service.

| Feature | Endpoint | Transport | Sent / when |
|---|---|---|---|
| **Weather** (default **on**) | `wttr.in` | HTTPS (plain HTTP up to 5.3.0) | Your location, or none (wttr.in guesses from IP). Fetched at startup, on retry and periodically while Wi-Fi works, even without opening the app. Turning it off (**Connectivity › Online services › Weather**) stops automatic fetches; changing or resetting the location in the app still fetches. In-flight requests may complete. |
| **Online album art** (default off) | `itunes.apple.com` | HTTPS | Track/album metadata, when the playing track has no cover. |
| **Lyrics** (default on) | `lrclib.net` | HTTPS | Title and artist, only when the Lyrics page opens for a song without local/embedded lyrics. |
| **MA Sendspin** (experimental, default off) | Your Music Assistant server (LAN) | WebSocket, Noise-encrypted (Sendspin 1.0) | Player name, public key (player ID), Wi-Fi MAC, playback commands and timing. Auto mode asks for the server with mDNS, announces the Disc with mDNS (name, address; port 8928 is open meanwhile), and if both fail tries port 8927 on the addresses of your own home network. Keys and pairings stay in `/usr/data/diskos-sendspin.keys`. Unpaired connections are encrypted but unauthenticated; pair (tap Pair on the Disc, enter the shown code in MA) to rule out impostor servers. |
| **Disc Shelf** | Your Navidrome server or SMB3 share | Navidrome: per URL scheme. SMB3: encryption required. | Only while the app runs, one source at a time. Navidrome uses reusable salted tokens (prefer HTTPS). Remember password On stores credentials in plain text in a private config file. Old standalone builds send the raw Navidrome password. |
| **Last.fm scrobbling** (default off) | `ws.audioscrobbler.com` | HTTPS | `track.updateNowPlaying` and scrobbles (artist, title, album, timestamp) with API and session keys. |
| **Last.fm sign-in** | `ws.audioscrobbler.com/2.0/`, `www.last.fm/api/auth/` | HTTPS | `auth.getToken` / `auth.getSession` polling with API key and token. Approval happens on your phone via QR. `www.last.fm/api/account/create` is only displayed as text. |

### Last.fm setup uses plain HTTP on your LAN

Setup starts a temporary server at `http://<device-ip>:8080/<random-token>/` (Wi-Fi interface only, setup only);
your phone posts your **API key and shared secret** to it **unencrypted**. Use a trusted network. Key, secret and
session key are stored under `/usr/data`; offline scrobbles queue in `/usr/data/lastfm.queue`. Nothing goes anywhere
except the Disc, your phone and Last.fm.

> Last.fm is **beta**: transport and signing are tested, a full live scrobble round-trip is not.

### The system underneath

- **Update Disco** asks GitHub for the newest version when you open it, and downloads it when you agree.
- **Clock:** set from `pool.ntp.org` after Wi-Fi connects, unless Automatic Time is off.
- **On your home network** the Disc announces its name with mDNS, so that other devices can find it.
- **MPD Remote Control** (default off): when on, anyone on the same network can control playback on port 6600, without a password.
- **SSH** runs, but accepts a password only while Debug Mode is on. Otherwise it needs a key you put on the Disc.
- FiiO's player doesn't run, and neither do its update check, time zone lookup, DLNA, AirPlay, Roon and QPlay.

## Not done

- No analytics, telemetry or usage tracking.
- **Smart Playlists** (highly experimental, default off) are worked out on the Disc. Nothing is sent.
- No upload of your library, files or listening history (except Last.fm scrobbles if enabled).

## Reporting

Report unexpected network traffic via [`SECURITY.md`](../SECURITY.md).
