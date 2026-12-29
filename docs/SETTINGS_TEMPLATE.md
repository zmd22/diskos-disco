# Settings and submenu template

The settings hierarchy for all themes. Styling may differ per theme; hierarchy, row order, action targets and saved
values must not. User-facing reference: [DISPLAY_SETTINGS.md](DISPLAY_SETTINGS.md).

## Root categories

1. Display
2. Playback
3. Audio
4. Library
5. Connectivity
6. Battery & power
7. System

`GROUPS` in `ui/settings.c` is authoritative; lists, circular menus and the Zune dial all use it. Every category must stay reachable.

## Which page, which place

`LAYOUT[]` in `ui/settings_display.h` is the one table that says on which page a row is, under which name and in which place. A row of `TABLE[]`
that isn't in it shows nowhere; the alignment test reports it. All themes read the same table. `settings_page()` holds the few exceptions, for
submenus that would have a single row in a theme: that row moves up instead. No theme-specific sorters, no alphabetical sorting.

1. What people need most comes first.
2. Rows that belong together are next to each other.
3. The last place is as easy to reach as the first: it holds something people look for (Theme, Sleep timer, Working Mode, Bluetooth, Shut down,
   About), never a leftover.
4. A submenu has at least two rows. Two rows never lead to the same place.
5. A row that does nothing in a theme isn't shown there. One that depends on another setting stays, dimmed, with its reason.
6. The header line has room for about 14 letters: a longer page name gets a short form in `settings_page_heading()`.

The order applies to rows only: never reorder preset IDs, stored indices, ordered actions (theme choices) or
user-ordered Shortcuts/QS editors. Keys, defaults and handlers survive moves. Library seek stays 0 = A-Z keys,
1 = A-Z wheel.

## Row presentation and routing

- Actions open the same screen in every theme. **Audio › Equalizer** opens `SCR_EQ`; don't bring back the old
  `eq_preset` cycler or a second Custom EQ row.
- Theme settings use the shared presentation/visibility map. Unavailable rows keep their explanation; disabled rows
  never change values.
- Info and unavailable values go under the title when two columns would clip. Keep the theme's fonts, colours, row style.
- Circular root captions may wrap.
- Subpage Back goes to its `SUBGROUP` parent; category Back goes to Settings (Zune too; don't flatten System for Zune).
- Keep `display_group_alias()`: it leads links with an old page name to the page that has its rows now.

## DSD information

**Audio › DSD Output** is read-only ("Player-managed"; hidden on discfw). The old Auto value was a placeholder with no key, callback or
command. There's no verified DSD mode control; stock-player capability doesn't prove a Native/DoP/PCM switch would
work. Don't invent a command, write a sysconfig DSD column or present this row as a selector.

## Menus shared by every theme

Themes keep their own look and way of moving about; the options, names and order are shared. Change all of them together.

- **Main menu:** Now Playing, Queue, Library, Search, Shuffle Songs, Equalizer, Modes, Sendspin, Bluetooth, Wi-Fi, Weather, Shortcuts,
  Apps, Settings. Now Playing, Apps and Settings are fixed: the editor can move them but not take them out, and a saved menu without Apps
  gets it just before Settings. Tables: `SEC[]` in `disco.c` (Disco, Squash, Null: eleven by default and at most, the rest in the editor), `MENU[]` in
  `dunkel_sheets.c`, `themes/zune/home.c`, `ITEMS[]` in `themes/graphite/graphite.c`, and `MAIN[]` in `apps.c` for the themes without a main menu (Braun,
  Stone), which reach it through Shortcuts > Menu. There Apps
  stands in place of Shortcuts, and Menu is always on the Shortcuts page, also when none of the slots has it. `SEC[]` is append-only: saved menus store its letters.
- **Quick Settings, default:** Wi-Fi, Bluetooth, Equalizer, Modes, Shuffle, Sleep, Search, Settings. With seven places Search is left
  out, with six Sleep too. A saved arrangement is never changed.
- **Track and song menus:** the rings have Favourite, Lyrics, Album, Artist, View queue, Info, Mood, +Playlist (Tags is Auto-tag in
  Song info; without SongSphere, +Queue stands where Mood is). A song held in the Library has Play next in place of View queue, +Queue,
  and Mood in place of Lyrics (the playing song: in place of Play next). The lists (Zune, Graphite) follow `SHEET_ORDER` in `npmenus.c`:
  Add to queue, Add to playlist, Favourite, Mood, Album, Artist, Lyrics, Immersive, Song info, Tags, Play mode, Equalizer, Sleep timer, View queue.
  The held song's list (`songmenu.c`) starts with Play next and otherwise goes the same way, without Tags (Zune keeps it: no Auto-tag there).
  With Smart Playlists on, Mix is first in the playing song's menu (in the rings View queue makes room) and replaces a held song's Play next.
- **Mood** is in every menu for a song, album or artist, and in the bar while picking several, as long as SongSphere is on. In the Library
  menu, Moods follows Genres. Albums and artists with a mood of their own carry a dot in its colour.
- **Shortcuts** is the name of that page in every theme; "All apps" is the list behind it.

## Verification before merging

```sh
make -C ui CROSS= host-render -j2
python3 ui/tests/settings_alignment_test.py
```

Check every theme in light and dark: row order, one Equalizer action, read-only DSD, Battery navigation, Back paths,
preserved preferences. Render root and changed submenus at 360×360 and inspect clipping, caption spacing, disabled
info and scrolling. This doesn't replace on-device audio testing or a target build.

## Approved hierarchy

`ORDER` in `ui/tests/settings_alignment_test.py` has every page in full. Rows a theme or firmware doesn't support are left out.

| Page | Ordered contents |
| --- | --- |
| Display | Brightness; Outdoor mode; Light / dark; Text & layout; Lyrics & Immersive; Screensaver & lock; Menus & gestures; theme settings; Theme |
| Playback | Play Mode; Resume Playback; Play Through Folders; Up Next; SongSphere; Sleep timer |
| Audio | Equalizer; Max Volume; Gain; Balance; ReplayGain; Gapless; DAC Filter; DRE; DSD Output (read-only); SPDIF; Working Mode |
| Library | Rescan Library; Rescan When Charging; Import Playlists; Smart Playlists; Hide Duplicates; Artists; Library seek; Album track numbers; Artwork cache; Album View |
| Smart Playlists | Smart Playlists; Sound Scan (while on); Only When Charging; Scan Speed; Listen To; Playlist Length; Follow Recent Songs |
| Connectivity | Wi-Fi; Sendspin; MPD Remote Control; Online services; Quiet Wi-Fi for Bluetooth; aptX; Bluetooth Codec; Shared BT Volume; Bluetooth |
| Battery & power | Battery details; Battery percentage; Charging (FiiO's firmware: Charging Limit); Idle Power-off; Restart; Shut down |
| Charging | Charging Limit; Skip Limit Once; Charging Speed; Heat Limit |
| System | Update; Language; Date & Time; Volume Keys; Default UI; Help; Debug Mode; Reset Disco Settings; About |
| Screensaver & lock | Screensaver delay; Screensaver style; Zune's lock screen; Screensaver GIF; Clock on GIF; Lock on timeout; Screen-off delay |
| Menus & gestures | Menu items; Quick Settings items, style and layout; Shortcuts; Navigation side; Menu timeout; Gestures |
| Theme settings | Colours, Music screen (with Show on screen) and the theme's own switches |

Startup disc colour and the preset-only Equalizer shortcut were removed.
