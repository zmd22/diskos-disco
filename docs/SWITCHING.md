# Flashing and switching

[README](../README.md) · [How-to](HOWTO.md) · [SD updates](UPDATING.md)

> [!IMPORTANT]
> **This page is only about Disco 4,** which keeps working but is no longer supported. Please move to Disco 5: one flash over USB with
> discfw's flasher, then updates over Wi-Fi. **[Install Disco 5](INSTALL.md)**

What stays and what goes when you install, update, switch interfaces or go back to stock.

## Quick answers

| Question | Answer |
|---|---|
| I installed Disco, but FiiO's screen still shows. | Hold **Volume Up** while switching on, then set **Settings › System › Controls › Default UI** to **diskOS**. No need to reinstall. |
| How do I switch between Disco and FiiO's interface? | Once: hold Volume Up at power-on. For good: **Default UI**. |
| Will I lose my music? | No. Installing, updating and restoring never touch it. |
| My old settings came back after reinstalling. | That's expected: settings live in a separate data area that flashing doesn't touch. |
| A FiiO update removed Disco. | Expected. Go back to V2.57 and install again; your settings return. |
| Things look odd after trying upstream diskOS. | **Settings › System › Maintenance › Reset diskOS Settings** (keeps music, Wi-Fi, Bluetooth and audio settings). |
| The computer can't find the Disc. | Switch it off, hold **Volume Down**, plug in (the screen stays black). Use a data cable, straight into the computer. |
| Can I delete `.diskos/` or `diskos-update/` on the SD card? | Yes. |
| Should I keep anything on my computer? | Yes: the stock backup the installer made. You need it to restore stock. |

## Where things live

Flashing never touches the data area, which explains most surprises.

| Area | What's there | What changes it |
|---|---|---|
| **System** | FiiO's firmware, plus Disco's boot scripts, interface and update key once installed | Flashing (installing Disco, restoring stock) and FiiO updates replace it. SD updates replace only the interface. |
| **Data** (`/usr/data`) | Settings, the Default UI choice, queue, battery history, SongSphere, apps, update state, the Last.fm queue, FiiO's library with play history | None of the above. |
| **SD card** | Your music; `.diskos/` (cover cache and Album Roulette data, rebuilt automatically); `diskos-update/` | Only you. |

That's why a fresh install of Disco keeps your old settings, including a "Default UI: Stock" choice.

## What each action does

| Action | Disco | Settings and Default UI | Update key | History and music |
|---|---|---|---|---|
| Install Disco | Freshly installed | Kept | Replaced by the key you flash with (no key: no SD updates) | Kept |
| SD update | Interface replaced | Kept | Unchanged | Kept |
| Default UI › Stock | Installed, not started | Kept | Unchanged | Kept |
| Volume Up at power-on | Other interface, this time only | Kept | Unchanged | Kept |
| Restore stock | Switched off; its data stays, unused | Kept, unused | Removed | Kept |
| FiiO firmware update | Removed | Kept, unused | Removed | Kept |
| Reset diskOS Settings | Unchanged | Interface settings reset; music, Wi-Fi, Bluetooth, Last.fm, EQ and audio kept | Unchanged | Kept |

## Common situations

**It keeps starting in FiiO's interface.** Usually a leftover **Default UI: Stock**, from Disco or upstream diskOS.
Hold Volume Up at power-on, then set Default UI to **diskOS**. If Volume Up doesn't help either, Disco failed to start
and the Disc fell back to stock: install again from stock V2.57 and check the installer log or
`/usr/data/diskos_install.log`.

**Is Disco installed?** **Settings › Help › About** in Disco shows its version.

**Trying upstream diskOS, or coming back from it.** Restore stock first, then install the other one. Both leave data
behind, so use **Reset diskOS Settings** if things look off. Each brings its own update key, so install Disco again
with **your** keys to get SD updates back.

**A FiiO update removed Disco.** Go back to V2.57 (the only supported version) and install again.

**Lost your keys, or using a new computer.** SD updates must be signed with the keys you flashed with. Copy your
`diskos-keys` folder over, or make new keys and install once more. Settings and music stay.

**Removing Disco completely.** Run **Reset diskOS Settings** first if you want a clean slate, then restore stock. The
files left behind are small and harmless.

## Keep the stock backup

The installer saves the Disc's original system on the computer you installed from:

- Linux: `~/.local/share/diskos-installer`
- macOS: `~/Library/Application Support/diskos-installer`
- Windows app: `%LOCALAPPDATA%\diskOS-Disco\backup`

Keep a second copy somewhere else. The installer's `remove` command deletes these files, so restore stock or copy
the backup first.
