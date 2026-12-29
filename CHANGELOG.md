# Changelog

User-facing changes in diskOS Disco!. Details of each release are in [docs/releases](docs/releases/); everything else is in the Git history. diskOS is beta software.

## 5.5.1

**One volume for the Disc and Bluetooth headphones, and a better fix for headphones that connect by themselves.** [Release notes](docs/releases/v5.5.1.md)

- **One volume for the Disc and Bluetooth headphones:** the buttons on both move the same level. Before, each had its own. The first time, headphones start at
  30 % at most, because the same number is louder this way. Headphones that can't do it keep their own volume. **Settings › Connectivity › Shared BT Volume**
  switches it off. [More](docs/BLUETOOTH.md#one-volume)
- **Your Bluetooth Codec also counts for headphones that connect by themselves.** In 5.5.0 they kept the one they chose. The fix behind it comes from discfw's
  author, Oleg Antonyan, and replaces ours; headphones that connect by themselves have sound as before.
- **Fixed:** the details of connected headphones didn't scroll, so Battery was out of reach.

## 5.5.0

**Bluetooth headphones that connect by themselves get sound, faster downloads from a network share, an artist's albums by year, and a thorough cleanup.**
[Release notes](docs/releases/v5.5.0.md) · [What improved, and how](docs/IMPROVEMENTS_5.5.md)

- **An artist's albums run from the oldest to the newest,** by the year in their tags. Those without a year come last, by name. This needs one **Rescan Library**
  after the update; Rescan When Charging does it by itself.
- **Bluetooth headphones that connect by themselves:** some got no sound, and Play did nothing, until you disconnected and reconnected them:
  the Disc asked them for their codecs while they were still setting up the sound. It no longer does, so they keep the codec they chose
  themselves; your choice in Bluetooth Codec counts when you connect them from the Disc. Bluetooth now runs at 44.1 kHz throughout. A song that plays while they
  connect waits a few seconds, then goes on in them. A song you paused stays paused, and one that loses its headphones doesn't go on out loud.
- **Faster downloads from a network share (SMB):** about 3.3 instead of 2.3 MB/s, measured on one Disc. Receiving and saving happen at the same time, and decryption
  uses the processor's vector unit. Navidrome stays at almost 4 MB/s.
- **Music goes first during a download:** Disc Shelf gives way to the player on the processor and on the card.
- **Disc Shelf says when it can disturb Bluetooth:** a short note while your sound goes to Bluetooth, because Wi-Fi and Bluetooth share one radio. When you
  leave it during a download, it says "Downloading in background".
- **Disc Shelf:** the title and the Navidrome | SMB switch sit lower, away from the edge where a pull down opens Quick Settings.
- **Less work with the screen off:** Disco remembers which albums it has prepared covers for and only looks at new ones. Before, it checked every album again
  after each start and each change of theme, and with a large library it read the card for minutes. The first check after this update is a full one.
- **Less work while Disc Shelf is open:** Disco wakes up 15 instead of 65 times a second there, counted in the simulator.
- **A pause made elsewhere shows at once,** for example from an MPD app. Before, the button changed after 1.6 seconds.
- **Fixed:** the Disc said "Shutting down" when it restarts, for example into Bluetooth DAC. It says "Restarting" now, and the menu no longer shows through that screen.
- **Fixed:** a queued song from a CUE sheet showed the length of the whole file instead of its own.
- **Fixed:** Reset Disco Settings left Ring's settings behind.
- **Fixed:** Album Art Cache on "Idle & Charging" never prepared any covers.
- **Fixed:** in Zune and Graphite, Quick Settings kept saying that Bluetooth is starting while no music played, also when it was on already.
- **Fixed:** Graphite's Music screen was hard to read when another theme was set to the full cover.
- **Fixed:** the hint "Tap title for more" kept coming back after you had done it.
- **Fixed:** a playlist's menu stayed open over the next screen when you swiped back. The same goes for the questions "Remove from Favourites?" and "Restart now?", and for Sendspin's pairing token.
- **Under the hood:** what only FiiO's firmware needed is gone, and commands go straight to discfw and MPD. All themes read battery, clock and song from one
  place, and each has a folder of its own. Damaged songs, covers and playlists are tested automatically.

## 5.4.1

**Disc Shelf with new screens, downloads that run in the background, and network share downloads that continue where they stopped.**
[Release notes](docs/releases/v5.4.1.md)

- **New Disc Shelf screens:** one start page in every theme, with a pill that switches between Navidrome and SMB, the progress of a download, and a
  result page that says what was saved.
- **Downloads run in the background:** leave the app, play music or do something else. A message says when they end and offers to rescan the library.
  The theme can't be changed while a download runs.
- **SMB downloads continue:** when you stop one, the unfinished file stays and **Continue** goes on from there. Before, it was deleted although
  the screen said files were kept.
- **Less work for SMB downloads:** files are no longer written to the card twice, larger pieces are asked for two at a time, and decryption takes about
  a seventh of the instructions.
- **Less work with the screen off:** Disco wakes up 2.3 instead of 5.5 times a second while paused, counted in the simulator. Touch, buttons and the player still wake it at once.

## 5.4.0

**Ring, a new theme with a sun that travels around the cover; six screensavers for every theme; one weather screen; an easier to read Zune; the Disc's music on
Music Assistant's speakers.** [Release notes](docs/releases/v5.4.0.md)

- **Ring is a new theme:** the cover is a planet, and a sun travels around it from the start of the song to its end. The light on the cover
  follows, golden in the morning and evening and brightest at noon, and the buttons throw small shadows. Drag the sun to move in the song.
  Levels are phases of the moon. Now Playing is the home screen and the menu is a swipe up, as in Dunkel and Tide. It replaces the old Ring. [More](docs/themes/ring.md)
- **Six screensavers for every theme:** Cover, Analog, Minimal, Digital, Vinyl and Ring were only there in Ring and Stone. Now every theme offers
  them next to its own (Display › Screensaver & lock › Screensaver style), redrawn, in the theme's type and accent. Vinyl is a real record now,
  with the cover as its turning label. Your theme's own screensaver stays until you pick another.
- **Fixed in the screensaver:** it could show "--:--" instead of the time, and boxes instead of Japanese titles.
- **Zune is easier to read:** stronger thin type, larger names in the lists, settings, song info and on the lock screen, more room between rows
  and clearer greys, at every text size. Long names step down in size instead of being cut early.
- **Fixed in Zune:** after a start the menu could go blank while scrolling, and a tap could open something else. Letters like g and y under a
  menu entry are no longer cut off.
- **Weather has one look:** the same screen in every theme, in the theme's own colours, type and header. New pictures for each kind of weather,
  and the next hours over a temperature line. Tapping the place to type a city works again, and the forecast follows a new place right away.
- **Mix can follow your mood:** with **Follow Recent Songs** on (Settings › Library › Smart Playlists, off by default), what the last songs you let
  play have in common counts more. The song a mix starts from still leads.
- **Reset in the equalizer:** at the bottom of the editor. It asks first, then sets the five sliders or every PEQ gain to 0 and switches cuts off.
  Bands stay where they are, and the other mode keeps its values.
- **New Sendspin screen:** a record that turns into the cover, with waves that follow the sound, in every theme. The gear at the bottom opens the
  Sendspin settings, and a sliding pill at the top switches between In and Out. Working mode now says **Sendspin In** for playing Music Assistant's sound on the Disc.
- **Sendspin Out:** a working mode that plays the Disc's music on Music Assistant's speakers. Use the Disc as always: play, skip, seek and the
  volume buttons work on the speakers, and the Disc itself stays silent. With a Sendspin speaker the Disc shows and sets the speaker's own
  volume. The first time, allow the Disc and choose a speaker in Music Assistant. The volume you had in your headphones comes back when you
  switch it off. Music Assistant shows the Disc's name instead of the song: Sendspin has no way to send titles or covers yet.

## 5.3.1

**Mix, smart playlists that vary, Peek's moving volume, and many fixes.** [Release notes](docs/releases/v5.3.1.md)

- **Mix:** with Smart Playlists on, the first item when you tap the title of the playing song. The song plays on, and songs that sound
  like it follow. It takes the place of View queue in the round menus. Hold any song in a list and it stands in place of Play next: that song
  plays, and the mix follows.
- **Smart playlists vary:** the same song no longer gives the same list every time, and songs you heard lately stay out.
- **Fixed:** Albums Like This took albums with the same name, such as two "Greatest Hits", for one.
- **Tags is gone from the menu of a held song:** Song info has it as Auto-tag. Only Zune, whose Song info has no such button, keeps it.
- **Peek's volume opens and closes:** every other bar slides up and the rest down as the volume rises, and they shut again towards 0. The cover shows
  faintly through the bars.
- **Browse Files asks before a rescan.** After you delete, rename, move or copy something, you choose whether to look through the card now.
- **Import Playlists no longer freezes the screen**, however large the library and the lists. It runs in the background and says what it found.
- **Covers take far less room on the card.** Songs with the same cover now share one stored picture instead of keeping up to 1 MB each. Covers
  stored by older versions are taken over as their songs come up.
- **Less work for battery and flash memory:** touches are written to the log only while Debug Mode is on, and Sendspin wakes up about four
  times a second instead of 27 while it is connected and nothing plays.
- **The weather is asked for over an encrypted connection**, so others on the network no longer see your place.
- **Removed:** a leftover from development that could start remote access at every start, if its file was there. Debug Mode is the only way.
- **Fixed:** quick taps got lost while the screen was busy.
- **Fixed:** the library could look empty after a rescan, until the next restart. It now keeps what it has and tries again.
- **Fixed:** songs with very long file and folder names (from about 85 Japanese or 125 Cyrillic letters) counted as a new song every few seconds
  and couldn't be queued.
- **Fixed:** titles, artists and albums came out as rubbish with some MP3 tags ("unsynchronised" ones). Rescan Library once to correct them.
- **Fixed:** Reset Disco Settings left out about 70 settings, most of them from the newer themes.
- **Fixed:** the one-time hint on Peek's volume page is no longer painted over when the volume changes.

## 5.3.0

**Peek, a theme that moves with the music; Japanese in every theme; new music found while charging; Smart Playlists as a highly experimental extra.**
[Release notes](docs/releases/v5.3.0.md)

- **Peek, a new theme.** The cover shows through strips that open and close with the music; paused, you see all of it. Three main screens (Middle,
  Spotlight, Curtain), colours from the cover or Tide's fixed mixes, buttons or gestures. Quick Settings has five strips: Wi-Fi,
  Bluetooth, brightness, one you choose and Settings. [More](docs/themes/peek.md)
- **Japanese shows properly in every theme.** One shared font has all 6,355 standard kanji, the extra ones in names (髙, 﨑), all kana and the usual
  signs, in their Japanese shapes. Before, four in five kanji were empty boxes, and Tide's, Blink's and Dunkel's song menu showed none at all.
- Large titles show Japanese larger. In Tide and Blink, long Japanese titles break where a line may end.
- Null no longer cuts off the bottom of Japanese characters, and names starting with full-width letters are no longer taken for icons.
- **Smart Playlists (highly experimental, off by default, and you never have to use them):** songs that sound like the one you're hearing, a journey from song to song, and albums that sound alike. The Disc listens to
  your music itself, without the internet. **Settings › Library › Smart Playlists** turns them on, and off again at any time; only while on are they
  in the Library. The scan runs in the background, by default only while charging, shows its progress and the time left, and stops and
  goes on at any point. [More](docs/SMART_PLAYLISTS.md)
- **Rescan When Charging (Settings › Library, off by default):** a minute after you plug the Disc in, it looks for new, changed and deleted
  music, once and quietly in the background. It reads only files that are new or have changed, music can be started meanwhile, and it stops when you unplug
  and goes on the next time. The first one reads every song. With Smart Playlists on, the sound scan follows, as after every rescan.
- **Fixed:** the low-battery countdown could come late, because a change of battery level or cable did not always reach the part of the system that counts down.
- **Fixed:** dragging to the very end of a FLAC song no longer stops the music with an error; its last second plays, then the next song.
- **Smaller updates:** parts of discfw that Disco never uses are left out, so an update needs less room on the Disc than 5.2.0 did. When there is
  too little, the message now says how much must be free; the number was right before, but it was called "missing".

## 5.2.0

**One new Braun, your own colours and gestures in Tide, finer control over charging, a livelier Disco theme, tagging by mood with one push, tighter menus.**
[Release notes](docs/releases/v5.2.0.md)

- **Tighter menus in Dunkel, Tide, Blink and Disco.** The settings rows sit closer together, so more fit on the screen, and they follow
  **Text size**: Small shows about six instead of four. Disco's menu text is a size larger, and a long name no longer runs under its arrow.
- **Tide: your own colours.** **Tide settings › Colours** has twelve fixed mixes for those who don't want the cover's, from Peach & Blue to
  Black & White. [More](docs/themes/tide.md)
- **Tide: gesture control.** With **Tide settings › Controls** set to **Gestures**, title and artist are the gesture field, as in Dunkel: swipe right for
  next, left for previous, double-tap to play or pause. It replaces **Playback buttons**; a Disc that had them off gets Gestures.
- **Tide: gestures you can see.** A large sign with small bubbles swims through the water at the bottom the way you swiped; play and pause rise
  from below. The small icon on the cover and the play/pause sign are gone.
- **Tide:** the artist on Now Playing is larger, and a long name gets a second line.
- **Tide and Blink** take their colours from the cover even if you had picked a fixed accent colour in another theme.
- **Charging** (**Settings › Battery & power**) is a page of its own. **Charging Limit** goes from 50 to 100 % in steps of 5, **Skip Limit Once**
  charges to 100 % until you unplug, **Charging Speed › Gentle** charges at 0.6 A instead of 1.3 A, and **Heat Limit** pauses charging while the battery is
  warmer than 40, 45 or 50 °C. The Battery screen counts towards your own limit.
- **Charging Limit** switched on under FiiO's firmware now really limits: Disco showed it as on, but discfw charged to 100 %.
- **Empty battery:** a 30 second countdown shows before the Disc switches off. Plug it in and it goes on.
- **Braun, new:** Braun and Braun 2.0 are now one theme with the best of both. A wall clock with a printed battery scale, your cover as a record
  on the loudspeaker grille above a radio dial, round keys that light a small lamp when they are on, plain lists on a white panel, and orange only
  where it means something. Light and dark, two music layouts (**Record** and **Radio**), buttons or gestures. A Disc set to either old theme shows it
  after the update and keeps its Quick Settings. [More](docs/themes/braun.md)
- **Device Info** (**Settings › System › About**) shows the model, the discfw version and the FiiO version underneath, instead of "--".
- **Disco theme:** its own typeface, rounder and stronger over covers, and accented letters look like the rest of the word. Running times no longer
  shake, the standby clock is sharp, and long names in the navigation circle stay clear of its dots.
- **Disco theme, motion:** a new cover dissolves in, title and artist glide in from the side you skip to, and buttons light up in the accent under your
  finger. The navigation circle grows out of its tab, and icon, name and dot move along with your swipe.
- **SongSphere:** tagging is one push now. The cover is a card: push or flick it towards one of eight moods on the rim, or tap the mood, and
  you're back where you were. **Mood** is in the playing song's menu and in every held song, album and artist, in every theme, and for several
  picked at once. **Moods** is in the Library, where a coloured dot marks tagged albums and artists. Your existing tags stay.

## 5.1.0

**Album Roulette with your own covers, a clearer Immersive, new Wi-Fi, Bluetooth and Shade screens, gestures in Dunkel, corrected DAC filters.**
[Release notes](docs/releases/v5.1.0.md)

- **Immersive** is easier to read, in every theme. Time, format and artist are larger and follow **Font Size**, long titles get two lines, and
  lyrics, buttons, progress ring and small text use the theme's own font and one accent colour.
- **Immersive lyrics** stay inside the round screen, the upcoming words are easier to see, and the shade behind them no longer jumps with every line.
- **Immersive** controls fade in and out, and the record slows down when you pause and spins up again when you play.
- **Dunkel: gesture control.** With **Music screen › Controls** set to **Gestures**, title and artist are the gesture field. They take the room
  of the buttons, with larger text and two lines for the title. Swipe for next or previous, double-tap to play or pause; an icon on the cover
  confirms it and the text slides with your finger.
- **Wi-Fi** and **Bluetooth** have one new look in every theme, in your accent colour: the top of the screen is the switch, rows run from edge to
  edge with larger names, and the bottom scans again. Bluetooth shows the codec and the battery of your headphones, and which devices are saved.
  The details of a network or device look the same way.
- **Shade** (Quick Settings style) is new: three quarters of the screen, larger cover, title and buttons, and a moving tab that shows you can pull
  further for Quick Settings. It opens while you swipe and moves smoothly. A tap on the cover or title opens the album.
- **Accented letters:** Œ and œ are right in Tide, which showed a C with a dot instead, and the Shade shows accents in every theme.
- **Album Roulette** is new inside, and the wheel is now made of your own album covers. The ball runs against the wheel, slows down and drops into
  a pocket, that cover lights up, turns to the top and becomes your album. **Play** or a tap on the cover starts it from the first song, the arrows
  or a hold on the cover spin again, and swiping back leaves. It uses the fonts and colours of every theme and much less memory.
- Albums without an album artist show their artist in Album Roulette instead of "Unknown artist".
- **DAC Filter** (**Settings › Audio**): every option now sets the filter it names. Until now only **Fast LL** did, and the
  default, **Slow LL**, didn't. You may not hear a difference.

## 5.0.5

**Deleted songs leave the library.** [Release notes](docs/releases/v5.0.5.md)

- **Rescan Library** removes songs that are gone from the card, also when the card has hidden folders from a computer or phone on it. Before, one
  such folder kept every deleted song in the library.
- Songs in a computer's trash folder on the card (`$RECYCLE.BIN`, `.Trashes`) are no longer added.
- A card that is pulled out during a scan can't make songs disappear from the library.

## 5.0.4

**Sorted menus, a new equalizer, a better search, a faster start.** [Release notes](docs/releases/v5.0.4.md)

- **Menus, sorted:** settings, main menu and song menus have one clear order in every theme. The things you need most are first and last, and what
  belongs together is together. Library has its own settings page, Help and About are in System, the Sleep timer is in Playback, and the
  screensaver, screen-off and lock settings share one page. Your settings, saved menus and Quick Settings stay as they are.
- **Settings** no longer shows switches that do nothing in your theme.
- **Null:** page names fit the top of the screen.
- **Equalizer, new:** a page with the curve of your sound, in every theme. **Simple** has five faders (Bass, Warmth, Voice, Detail, Air).
  **PEQ** has up to ten bands you drag on the graph, each with its own frequency, gain up to 10 dB either way, Q and shape: bell, low shelf,
  high shelf, low cut or high cut. Tap a value to type it. Ten presets are yours, with names; changing a built-in one makes a copy of it.
  You hear a change while you drag. Your presets from before are taken over.
- **Listening stats** keep their layout and now fit every theme, text size and Scroll setting. Rows no longer fade or get cut off with Wheel,
  counts always stay visible, and theme decoration keeps off the lists.
- **Listening stats** count better: copies of a song in several folders are one song, songs inside one CUE file are counted separately, and plays
  keep counting while an app has the screen. Your history so far stays.
- **Start:** Disco does less before its first picture, and the memory card is read while the other services start.
- **Dunkel:** the Search button is gone from the Music screen, so title and artist have the full width. Search is in the menu.
- **Search** finds names whatever the accents and punctuation: "beyonce" finds Beyoncé, "acdc" finds AC/DC. Words can be spread over title, artist
  and album. The best fitting songs come first, artists stay in order of most songs, and the full number of matches shows.
- **Search** is tidier in every theme: the text field is clear of the round edge, the space key is wider (Zune has one now), long names end in "..."
  and tapping the page that says "No results" goes back to the keyboard. The fifth artist opens now.

## 5.0.3

**The mirror ball shows.** [Release notes](docs/releases/v5.0.3.md)

- **Screensaver GIF:** the built-in mirror ball shows on the Disc. In 5.0.2 the theme's normal screensaver came up instead; GIFs from the SD card
  were not affected.

## 5.0.2

**A mirror ball, a better Up Next and battery times you can trust.** [Release notes](docs/releases/v5.0.2.md)

- **Screensaver GIF:** a GIF as the screensaver, in every theme, with the time on top. Disco brings a turning mirror ball; your own GIFs (up to
  360 x 360 and 4 MB) go in a Screensavers folder on the SD card. Display › Screensaver GIF, off at first. The idea and the GIF decoder's repairs
  come from [b0hemia's diskOS](https://github.com/b0hemia/diskOS).
- **Albums** show and play a song once when it is also in other folders, such as playlist folders. Songs, search, playlists, favourites and
  Browse Files still have every file. System › Library management › Hide Duplicates turns it off.
- **Browse Files** plays the folder: after the song you tap come the other songs in the same folder, in the order shown. Before, the next song
  came from anywhere on the card.
- **Battery** goes by the current the battery really delivers, not by how fast the percentage falls. The time left shows at once instead of
  after 30 minutes, fits what you're doing (music or not), counts down to the 3 % where the Disc switches off, and adjusts to how much your
  battery still holds. The time until full is worked out the same way.
- **Battery:** a cable, a full battery and the Charging Limit show right away. "Playing" and "screen on" count seconds, not whole minutes, and
  music from Music Assistant or a phone counts as playing.
- **Dunkel, Tide and Blink:** Up Next shows four songs at once instead of two or three. Shuffle and Repeat are on the screen itself, one tap
  each, and Browse opens Songs, Albums, Artists, Playlists, Folders and the Library as icons.
- **Disco theme:** the navigation circle stays in place, on top of every screen you reach with it, while the screens move beneath it. Queue and
  Search no longer hide it. Screens come in from the side opposite the circle: from the left, or from the right with the circle on the left.
- **Waking the screen:** a tap that wakes the screensaver or a dark screen no longer also presses what is behind it. That happened now and then
  in every theme, and could open Library in the Disco theme.

## 5.0.1

**Clearer text.** [Release notes](docs/releases/v5.0.1.md)

- **Dunkel, Tide and Blink:** clearer text. Dunkel's names in lists and menus are larger and bolder. Small text is bolder in Dunkel and Tide,
  and second lines are brighter in all three.
- **Dunkel, Tide and Blink:** in the menu for the playing song, "Add to playlist" is no longer cut off with large text. The rows are wider, and
  Shuffle and Repeat sit where the screen is widest.
- **Tide:** names in Quick Settings fit their bubbles, and the bubbles are further apart.

## 5.0.0

**Disco runs on discfw, and has two new themes.** [Release notes](docs/releases/v5.0.0.md)

**Coming from Disco 4:** flash it once over USB. It can't be installed from the SD card or with the Disco 4 apps. [Install](docs/INSTALL.md).
Disco 4.0.0 keeps working, but it's no longer supported.

- **Underneath:** [discfw](https://github.com/olegantonyan/discfw) by Oleg Antonyan replaces FiiO's system. MPD plays the music, aptX and aptX HD are built in,
  and updates come over Wi-Fi. [Why](docs/SWITCH_TO_DISCFW.md)
- **Gone with FiiO's player:** DSD, SACD, DTS, the gain switch, AirPlay, DLNA, Roon and the phone app. [The full list](docs/SWITCH_TO_DISCFW.md#what-you-lose)
- **Tide, a new theme:** the song, the volume, the brightness and the battery are water that rises and falls, in two colours picked by the
  cover. [More](docs/themes/tide.md)
- **Blink, a new theme:** the Disc is a face. The cover is in its eyes and colours its skin, the title is in its mouth, and the tongue shows
  how far the song has played. Quick Settings are its teeth. [More](docs/themes/blink.md)
- **Queue:** queued songs play right after the current one, then your list goes on. Play next is new.
- **Smoother** scrolling and screen changes in every theme, with the same looks.
- **Large libraries** need much less memory. **Working mode** has Sendspin.
- **Menus** offer the same options in every theme, always with Apps next to Settings. **Apps** have icons and one landing screen.
- New letter picker along the edge, new startup animation, and a floating volume popup in Dunkel.
- **MPD Remote Control** in Connectivity lets MPD apps control the player. Off by default.
- Fixed: a crash in Zune on repeated quick flicks, and "Couldn't save settings" on a Disc that has tried many themes.

## 4.0.0

**Dunkel, the new default theme.** [Release notes](docs/releases/v4.0.0.md)

- **Dunkel:** modern, efficient design. Near-black with clean white type, one accent colour taken from the cover and
  a background that fades from it. Now Playing is home: swipe up for the menu, in from the right edge for Next up, tap
  the title for the track menu. Swipe the cover to skip, double-tap it to play or pause, hold it to show the clock.
  Menus slide up as sheets; lists, Search, Working mode and Settings use large rows and black keys. New installs start
  in Dunkel; updates keep your theme. [More](docs/themes/dunkel.md)
- **Working mode:** USB-C out is in the list in every theme, not only Zune.
- Cleaner code underneath: one copy of shared helpers, zero warnings in the device build. Nothing else changes.

## 3.7.2

**Screensaver modes, a black-screen fix, more Opus covers.** [Release notes](docs/releases/v3.7.2.md)

- **Screensaver:** shows USB DAC (with the rate), BT DAC (codec and the phone's song), AirPlay or USB storage instead
  of the last local song (#36, by @powahbeng).
- **Screen Off:** a power press on a screen that had turned off by itself no longer leaves the Disc black (#37, by @ericklv).
- **Covers:** Opus / Ogg pictures with line-wrapped or unpadded data, and Ogg files with an ID3 tag in front.

## 3.7.1

**Fix for 3.7.0.** [Release notes](docs/releases/v3.7.1.md)

- After Queue, Up Next, Search or Quick Settings was opened from Immersive's shortcuts, the Back swipe, the Quick
  Settings pull-down and the Home swipe stopped working on every screen. Fixed; please update from 3.7.0.

## 3.7.0

**Immersive shortcuts, Back in Search, USB DAC rate, Ogg covers.** [Release notes](docs/releases/v3.7.0.md)

- **Immersive shortcuts:** with the controls showing, hint arrows at the bottom and right open the Queue (or Up Next)
  and Search, by a tap or an inward pull; a pull down from the top opens Quick Settings without the Shade. Back
  returns to Immersive. **lyrics on / off** sits a little higher.
- **Search:** a Back swipe in every theme, including over the keyboard Zune opens Search into.
- **USB DAC** mode shows the sample rate the computer sends (#34, by @powahbeng).
- **Ogg Opus / Vorbis** embedded cover art (#35, by @mean-ui-thread).

## 3.6.1

**Graphite.** [Release notes](docs/releases/v3.6.1.md)

- **Graphite**, a new theme: a monochrome LCD look with a title bar, one fixed menu column and inverted selection, in
  the ChicagoFLF font. Light offers a White, Grey or Amber backlight; Dark is ink on black. Optional spectrum bars on
  Now Playing (#31, by @ericklv).

## 3.6.0

**Progressive lyrics and Cat Dash.** [Release notes](docs/releases/v3.6.0.md)

- Lyrics and Immersive: smooth line motion and word-by-word highlights (exact Enhanced LRC timing, or an optional
  estimate for line-timed lyrics); tap a timed line to seek. **Settings › Display › Text & layout › Progressive
  lyrics / Estimate word timing**, both On (#29, by @Grippy98).
- **Cat Dash**, a built-in endless runner, in Apps and Shortcuts (#26, by @ericklv).
- Zune no longer gets stuck in Light after Outdoor mode was turned on in another theme (#27, by @ericklv).
- Disc Shelf SMB downloads finish on older FAT/exFAT cards; errors name the failed step (#28, by @Grippy98).

## 3.5.1

**Lock on timeout.** [Release notes](docs/releases/v3.5.1.md)

- New **Settings › Battery & power › Lock on timeout** (Off by default). On: a screen that turns off by itself locks
  like the power button. Touches can't wake it, and one press of the power button does (#18).

## 3.5.0

**A polish pass:** clearer text, less wasted space and a round of fixes. [Release notes](docs/releases/v3.5.0.md)

- Nothing playing: every theme shows the song count with Shuffle all / Browse.
- Squash: larger text and less empty space on Music, Equalizer, Date & Time, lists and captions.
- Zune: larger Now Playing text and transport, a compact file info line, larger Quick Settings captions and keyboard.
- Shade: fixed progress on long songs, 12 / 24-hour clock, light themes; it closes on navigation and keeps its touches.
- Screen Off now acts with Screensaver Off; Home clears the Back history; a show / hide button for passwords.
- Layout fixes across Ring, Braun, Braun 2.0, Disco, Null and Zune.

## 3.4.4

**Battery life back to 3.4.1.** Large fonts are stored uncompressed again: 3.4.2's compression made the Disc unpack
every big glyph on each redraw (scrolling Now Playing titles, large clocks). Same look, Cyrillic in Zune kept; `mq_ui`
is about 790 KB larger. [Release notes](docs/releases/v3.4.4.md)

## 3.4.3

**The Shade, made for the round screen**, and Disc Shelf fixes for Zune (thanks to @ericklv,
[PR #25](https://github.com/zmd22/diskos-disco/pull/25)). [Release notes](docs/releases/v3.4.3.md)

- Shade (Display › QS style › Shade): round cover in a progress ring, a visible play / pause on the ring, previous /
  next as nav-shard ovals on the rim, larger clock with battery %, a title on the widest line, a curved lower edge.
- Disc Shelf in Zune: the home page no longer goes blank; Navidrome in the Server form no longer hits Back; clearer
  server errors (`http://` added to a bare Navidrome address); the title lines up with the back ring.

## 3.4.2

**Cyrillic in Zune** (thanks to Mihail Dyusov, [PR #24](https://github.com/zmd22/diskos-disco/pull/24)), with Disco's
large fonts redone in a compressed format: `mq_ui` is about 680 KB smaller than 3.4.1. Battery totals restart after a
full charge again. [Release notes](docs/releases/v3.4.2.md)

- Zune: Cyrillic in all 21 font cuts (PR #24 by @meekieD).
- Fonts of 32 px and up compressed, Boomshine glyphs run-length encoded; pixel-identical renders.
- Battery: charges followed from the level, charging flag and voltage; "since full charge" restarts after a full
  charge, also one that stops below 100 % by itself; idle power-off works right after an unplug. New details screen
  with a 24-hour graph.
- Squash: Accent colour picker in Squash settings › Appearance; Orange keeps Squash's orange, anything else follows
  the shared Accent colour.
- Disc Shelf always uses the A-Z keypad.

## 3.4.1

**MA Sendspin speaks Sendspin 1.0, with code pairing, album art and FLAC** (experimental; needs Music Assistant 2.10.7
or newer). Fresh Bluetooth and Wi-Fi screens for Squash and Disco, and fixes for shuffle. [Release notes](docs/releases/v3.4.1.md)

- MA Sendspin: end-to-end encrypted (Noise; Monocypher); pairing with the 6-digit code or QR code the Disc shows, or the
  Pairing Token QR in Settings; Allow Unpaired and Forget Servers; album artwork in Music; FLAC first, PCM still offered.
- Sync Delay: 10 ms steps, − / + buttons, double-tap the slider for 0.
- Squash and Disco: new Bluetooth and Wi-Fi screens (the icon's shade says on or off, a ring that spins while scanning,
  big "Scanning…", taller rows). Disco Quick Settings bubbles sit on an oval.
- A real AirPlay icon instead of the Wi-Fi fan; Working mode shows the same icons in every theme. Sendspin on the Zune
  home dial.
- Fixed: opening Up Next on a large shuffled queue froze the Disc (a 28,619-song shuffle took it down).
- Fixed: Previous on shuffle played some other song: it now goes back to what played, and Next retraces it.
- A stall reporter in the crash log, for hangs that never end.

## 3.4.0

**aptX and aptX HD on the Disc** (experimental). [Release notes](docs/releases/v3.4.0.md) · [Bluetooth guide](docs/BLUETOOTH.md)

- aptX / aptX HD through Disco's own open-source BlueALSA build; Settings › Connectivity › aptX (experimental).
- Bluetooth Codec: SBC, AAC or aptX/LDAC Mobile / Standard / High (LDAC → aptX HD → aptX → AAC → SBC, by what each pair has).
- LDAC always on FiiO's Bluetooth audio; a pair is reconnected once when its best codec needs the other stack.
- Codec badge in Song Info; crash guard; Quiet Wi-Fi for Bluetooth (fewer dropouts).
- Fixed: headphones stuck on AAC after one slow codec switch.
- New Linux app with Fedora and Arch packages; the Windows app redesigned with tabs (both experimental).

## 3.3.1

- Fixed main Settings retaining Wheel geometry after changing List motion in Squash, Disco and Null; ordinary returns preserve scroll position.
- Corrected Braun 2.0/Disc Shelf documentation, package links and licences, and screenshot provenance.
- Fresh matching MIPS UI build. [Release notes](docs/releases/v3.3.1.md)

## 3.3.0

**Braun 2.0**, a new light and dark theme. [Release notes](docs/releases/v3.3.0.md)

- Warm panels, shaded keys with orange icons, Inter type that follows Font Size.
- Home: a wall clock with date, weather, battery and Wi-Fi/Bluetooth glyphs.
- Music: artwork beside or above the text, a radio-dial seek scale with scrubbing, an optional gesture zone.
- Quick Settings with battery and brightness scales; matching Working mode, Shortcuts, Weather, menus and EQ.
- Braun's volume dial with a high/low gain switch.
- Fixed: the colon in Braun's large times and the A–Z wheel's large letter.

## 3.2.2

- Default artwork for songs without a cover.
- Wheel lists open albums and artists with Play and Shuffle in view.
- Fixed: Queue always starts and returns to the list it interrupted; Now Playing with quotes in tags; Squash wheel pills; Zune search and shortcuts (#22).

## 3.2.1

- Smoother Wheel lists; Disco's buttons get some depth.
- Fixed: idle power-off on the charger, power-button shutdown saving stats, Queue under Wheel mode.

## 3.2.0

- Wheel lists, the QS style *Shade*, a letter wheel and A–Z keypad, round track menus, Auto-tag in Song info.
- One header line on every screen; tidier Queue, EQ, Search and volume.
- Fixed: idle power-off, vertical text scrolling, battery use while idle.

## 3.1.0

- Automatic light/dark appearance, menu-edge fades, idle timer and queue/history fixes.

## 3.0.1

- A–Z Focus wheel; Settings reorganised the same way in every theme; idle shutdown fixes.

## 3.0.0

- The **Zune** theme (by namastecoconut-imagined), Immersive 3.0, USB-C audio output in Zune, USB recovery, a new website.

## Older releases

- **2.7.0** — Shuffle! in Disco, Null and Squash; Navidrome downloads.
- **2.6.x** — Fast skipping, Bluetooth headphone handling, Help, crash log.
- **2.5.x** — Windows app, bulk queue and folder queueing, playlists, Immersive and battery improvements; Squash (2.5.0).
- **2.4.0** — The **Null** theme, clearer settings, calmer scrolling.
- **2.3.0 – 2.0.0** — Library, Queue and display additions; the Windows app can flash.
- **1.5.0** — Disc Shelf.
- **1.4.x** — Quick Settings, faster track changes, optional apps; security fixes.
- **1.3.x** — Left-handed mode, list scroll styles, album hold menu, Song info.
- **1.2.x** — Album Roulette built in, smoother scrolling, navigation drawer.
- **1.1.x** — Folder A–Z, MA Sendspin (experimental), Opus, AirPlay and Bluetooth streaming.
- **1.0** — The fork becomes **diskOS Disco!** with the Disco theme.
- **Fork 1.2.x** — SD card updates, hold menus, Ring fixes.
- **diskOS 1.2.0 and earlier** (upstream) — V2.57 support, signed updates, Books view, weather and Last.fm.
