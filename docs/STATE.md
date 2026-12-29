# The shared state

Screens show what the Disc is doing. They don't find it out. This page says how that is meant, what has moved so far, and how to move the next piece.
It is done a piece at a time, without a rewrite, and without anything looking or behaving differently.

## How it was

- **Every theme kept its own copy.** The battery level was stored in 22 places. `home_set_status()` passed it on by asking for each theme in turn, a
  second function did the same for Quick Settings, and a screen built later had to be given everything again.
- **Everything was passed on every 3 seconds,** changed or not.
- **Songs are fetched, not passed on.** `ipc_get_state()` is called in about 110 places in 32 files. Each call copies 1.2 KB under a lock, and every screen works out
  for itself what changed.

## How it is meant

`ui/state.h` holds one small struct per group of values that belong together. Two sides use it:

| | |
|---|---|
| **Whoever finds something out** (main loop, a poll, a callback from discfw) | fills the struct and calls `state_set_...()`. Nothing happens if it is the same as before. |
| **A screen** | calls `state_watch_...(widget, show)` once, when the widget is complete. `show(widget)` runs right then, and after every change. It reads the struct and paints. |

- **A screen built late needs no extra step,** because `show` runs when it starts to watch.
- **A deleted widget stops watching** by itself. No list to keep, no `if (!widget) return`.
- **One call per change,** also when three values of the group change at once.
- **No timer.** The dark and hidden screens are only touched when something really changed, which is less than before.
- **Only the interface's own thread.** Other threads leave their result where the main loop or a poll picks it up, as they do now. That is why
  `ui_net_up()` still has its own atomic value: the weather needs it without a screen.

Underneath are LVGL's subjects and observers, which are part of the LVGL 9.2.2 in this repository and were already switched on. One subject per group, without a
value of its own. Its ready-made bindings for single numbers aren't used: LVGL reports every set, changed or not, and a screen showing four values would be
painted four times. A watcher costs less than 100 bytes. `ui/tests/state_test.py` checks the rules above.

What does **not** belong here: settings (they stay in `config.c` and `sysconfig.c`, with their apply functions), and what only one screen knows, such as an
open menu. The song's position isn't announced either, or every screen would wake each second; a screen that shows it asks while it is visible.

## Moving a piece over

1. List who stores and who paints the value: `git grep` for the setter and for every `static` copy.
2. Write down where a screen **differs on purpose**. Null, Braun, Stone and Disco keep the last battery level when it isn't known for a moment; Squash
   and Dunkel show a question mark. Such a copy stays, with a comment.
3. Look for passengers: something that only works because the old way called it all the time. Quick Settings in Disco and Stone refreshed their
   play button, mode and brightness with every battery reading. That is now in their own timer, which only works while they are open.
   The screensaver's clock came every 10 seconds, changed or not, and drew the song's progress in Graphite, looked for a damaged GIF and reread the
   settings of Zune's lock screen. That is `saver_tick()` now.
   Home's title came with every report of the player. With it came the play mode icon (now in the timer that moves the progress line), the page for
   "nothing playing" 10 seconds after the start, the number of songs on that page (now told by the scan and the song list), and the play button's way back
   after a tap that did nothing (`icon` in `disc_play_t`, which the main loop works out).
   The screensaver's song came with every new cover, and it paints the cover too, so it watches both.
4. Add the struct and its two functions, move **every** reader, and delete the old setters, copies and entries in `own_theme_t`. Two ways side by side are
   worse than the old one.
5. Compare all 12 themes with `tools/disco shots home quick saver --before origin/dev-discfw`, also with a value that changes while the screen is
   open. Only the clock may differ.

## Pieces, in this order (all done, December 2026)

| | State | Why here |
|---|---|---|
| 1 | **Battery, charging, Wi-Fi, Bluetooth** (moved) | Small, in every theme, easy to compare. |
| 2 | **Time, date and weather line** (moved) | Went the same way through `home.c` and `saver.c`. |
| 3 | **Song and playing or paused**: Home, Quick Settings, screensaver (moved) | The play button's icon and what MPD says are two values: for 2 seconds after a tap the button shows the expected answer. |
| 4 | Volume (nothing to move) | It already goes one way: the main loop notices another level, `ui_show_volume()` shows it, and nobody else keeps it. |
| 5 | **Cover and accent colour** (moved) | Only the word that they changed. Pictures and colour stay in `ui.c`, which makes them. |
| 6 | **Radios, mode and brightness in Quick Settings** (one timer) | No other screen shows them, so they are not in the shared state. Nothing reports them either: one timer in `quicksettings.c` looks, only while Quick Settings are open and the screen is lit. Before, it was the player's reports, which don't come while nothing plays, and a timer per theme, one of them always running. |

About 100 calls of `ipc_get_state()` remain, and they are meant to. They were looked through one by one (December 2026): they ask once, right before an
action or when a menu opens, where the answer has to be the newest, or they ask for the position (and take the title along), for which there is no word on purpose.

`home.c` no longer asks which theme runs to pass something on. After this a theme can become a description plus its own screens.
