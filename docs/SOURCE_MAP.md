# Source map and upstream comparison

## Baselines

- **Disco 4.0.0**, tag `v4.0.0`. Shipped `mq_ui` SHA-256: `f6b550ec1f4b7879dd801f2b37463b8307237bacb9d7cc709f16141f233197b2` ([record](RELEASE_4.0.0.md)).
- Upstream reference: [b0hemia/diskOS @ `53a9cc5`](https://github.com/b0hemia/diskOS/tree/53a9cc512d7aec766fd7c5e304e78cac6ca9b7d3). Its docs shaped this documentation's structure, not Disco's feature set.

## Implementation owners

Paths are relative to the repo root. Read code together with its config and routing: dead functions or old presets in source aren't necessarily reachable.

| Area | Sources |
|---|---|
| Battery screen, history, time left and charge sessions | `ui/usage.c`, `ui/battmodel.c`, `ui/battcycle.c`; the readings come from `ui/discfw.c` |
| Startup, power, input and screen lifetime | `ui/main.c`, `ui/screenmgr.c`, `ui/screens.h`, `ui/controls.c`, `ui/battery.c` |
| Disco 5 on discfw ([guide](DISCFW.md)) | `ui/ipc_mpd.c`, `ui/discfw.c`, `ui/bt_discfw.h`, `ui/ss_alsa.h`, `ui/ss_net.h`, `discfw/` |
| Startup animation, screen glides, letter picker | `ui/splash.c`, `ui/fb_pan.c`, `ui/azjump.c` |
| Queue and song menus | `ui/queue.c`, `ui/upnext.c`, `ui/songmenu.c`, `ui/npmenus.c` |
| Playback IPC and persistence | `ui/ipc.c`, `ui/config.c`, `ui/musicdb.c` |
| Music, Immersive and track actions | `ui/ui.c`, `ui/songinfo.c`, `ui/npmenus.c`, `ui/disco_home.c`, `ui/null_theme.c` |
| Navigation, Quick Settings and Shade | `ui/disco.c`, `ui/home.c`, `ui/quicksettings.c`, `ui/screenmgr.c` |
| Library, albums, search and books | `ui/library.c`, `ui/albumwall.c`, `ui/search.c`, `ui/books.c`, `ui/playlistview.c`, `ui/scanner.c`, `ui/azjump.c` |
| Smart Playlists ([guide](SMART_PLAYLISTS.md)) | `ui/sonic.c` (scan, store, picks), `ui/instantmix.c` (Mix), `sonic/` (the program that analyses a song) |
| Settings hierarchy and visibility | `ui/settings.c`, `ui/settings_display.h`, `ui/settings_order.h` |
| Theme definitions and styling | `ui/theme.c`, `ui/theme_defs.c`, `ui/theme_kit.c`, `ui/theme_kits.c`, theme-specific modules and generated fonts |
| Standby and overlays | `ui/saver.c`, `ui/saver_style.c` (the styles every theme offers), theme saver modules, `ui/toast.c`, `ui/onboarding.c` |
| Network services | `ui/bt.c`, `ui/wifi.c`, `ui/weather.c`, `ui/lyrics.c`, `ui/lastfm.c`, Sendspin modules |
| Built-in apps ([guide](APPS.md)) | `ui/applist.c` (the list), `ui/appicon.c`, `ui/applanding.c`, `ui/apps.c`, `ui/appshelf.c`, `ui/discshelf/`, `ui/boomshine/`, SongSphere (`ui/sphere_ui.c` its screen, `ui/mood_draw.c` its pictures, `ui/moodtag.c` the tags in memory, `ui/songsphere/` data and colours) and Roulette modules |
| Artwork and caches | `ui/art.c`, `ui/artcache.c`, `ui/artdec_inproc.c` and helper/tool sources |
| Initial installation | `diskos_installer/`, `install.sh`, `src/launcher/`, `src/usbboot/`, `flash/`, `windows/` |
| Boot selection and signed updates | `payload/` boot/verification scripts, `diskos_installer/imagebuild.py`, `ui/tools/owner-keys/` |
| Build and packaging | `ui/Makefile`, `ui/tools/build_device.py`, `build/`, `tools/check-release.py`, `tools/package-release.py` (Disco 4); `discfw/build-image.sh`, `.github/workflows/publish.yml` (Disco 5) |
| Verification | `tests/`, `ui/tests/` |
| Third-party and legal source | `ui/lvgl/`, bundled libraries, `vendor/`, `corresponding-source/`, `spl-src/`, `licenses/` and notices |

## Relation to upstream

Shared with upstream: the stock-player boundary, hardware evidence, installer architecture, fail-closed update verification, licensing and the real-device testing requirement. Keep host renders, static/ABI checks and device results separate.

Disco-specific: theme selection, settings hierarchy, Wheel lists, Shade, track menus, integrated apps. Don't document upstream themes, Beam/casting, online updates or hot reload without checking the implementation. UI deployment on FiiO's firmware is via signed SD update only; Disco 5 updates over Wi-Fi ([how](DISCFW.md#updates)).

## Scope

This map covers first-party runtime, config/routing, apps, installer and build. Vendored code, generated glyphs and old research weren't re-audited. Current docs live here; old plans are in [archive](../archive/README.md). Why docs inside `ui/` are frozen: [UI.md](UI.md).
