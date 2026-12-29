# Source map

Paths are relative to the repo root.

| Area | Sources |
|---|---|
| Battery screen, history, time left and charge sessions | `ui/usage.c`, `ui/battmodel.c`, `ui/battcycle.c`; the readings come from `ui/discfw.c` |
| Startup, power, input and screen lifetime | `ui/main.c`, `ui/screenmgr.c`, `ui/screens.h`, `ui/controls.c`, `ui/battery.c` |
| What the Disc is doing, for every screen ([guide](STATE.md)) | `ui/state.c` |
| The link to discfw and MPD ([guide](DISCFW.md)) | `ui/ipc_mpd.c`, `ui/discfw.c`, `ui/bt_discfw.h`, `ui/ss_alsa.h`, `ui/ss_net.h`, `discfw/` |
| Startup animation, screen glides, letter picker | `ui/splash.c`, `ui/fb_pan.c`, `ui/azjump.c` |
| Queue and song menus | `ui/queue.c`, `ui/upnext.c`, `ui/songmenu.c`, `ui/npmenus.c` |
| Playback IPC and persistence | `ui/ipc_mpd.c`, `ui/config.c`, `ui/musicdb.c` |
| Music, Immersive and track actions | `ui/ui.c`, `ui/songinfo.c`, `ui/npmenus.c`, `ui/disco_home.c`, `ui/themes/null/null.c` |
| Navigation, Quick Settings and Shade | `ui/disco.c`, `ui/home.c`, `ui/quicksettings.c`, `ui/screenmgr.c` |
| Library, albums, search and books | `ui/library.c`, `ui/albumwall.c`, `ui/search.c`, `ui/books.c`, `ui/playlistview.c`, `ui/scanner.c`, `ui/azjump.c` |
| Smart Playlists ([guide](SMART_PLAYLISTS.md)) | `ui/sonic.c` (scan, store, picks), `ui/instantmix.c` (Mix), `sonic/` (the program that analyses a song) |
| Settings hierarchy and visibility | `ui/settings.c`, `ui/settings_display.h`, `ui/settings_order.h` |
| Themes with a folder of their own ([guide](THEME_MODULES.md)) | `ui/themes/`, `ui/theme_module.h`, `ui/theme_modules.c` |
| Theme definitions and styling | `ui/theme.c`, `ui/theme_kit.c`, `ui/theme_kits.c`, each theme in `ui/themes/NAME/` |
| Standby and overlays | `ui/saver.c`, `ui/saver_style.c` (the styles every theme offers), theme saver modules, `ui/toast.c`, `ui/onboarding.c` |
| Network services | `ui/bt.c`, `ui/wifi.c`, `ui/weather.c`, `ui/lyrics.c`, `ui/lastfm.c`, Sendspin modules |
| Built-in apps ([guide](APPS.md)) | `ui/applist.c` (the list), `ui/appicon.c`, `ui/applanding.c`, `ui/apps.c`, `ui/appshelf.c`, `ui/discshelf/`, `ui/boomshine/`, SongSphere (`ui/sphere_ui.c` its screen, `ui/mood_draw.c` its pictures, `ui/moodtag.c` the tags in memory, `ui/songsphere/` data and colours) and Roulette modules |
| Artwork and caches | `ui/art.c`, `ui/artcache.c`, `ui/artdec_inproc.c` and helper/tool sources |
| Build and packaging | `ui/Makefile`, `tools/disco`, `discfw/build-image.sh`, `.github/workflows/publish.yml` |
| Tests | `ui/tests/`; damaged files for every reader: `ui/tests/broken/` |
| Third-party and legal source | `ui/lvgl/`, `ui/vendor/`, `licenses/`, `NOTICE.md` |
