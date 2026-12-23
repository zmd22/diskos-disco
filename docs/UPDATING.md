# Updating from the SD card

[README](../README.md) · [Windows](WINDOWS.md) · [Linux](LINUX.md)

> [!IMPORTANT]
> **This page is only about Disco 4,** which keeps working but is no longer supported. Please move to Disco 5: one flash over USB with
> discfw's flasher, then updates over Wi-Fi. **[Install Disco 5](INSTALL.md)**

After the first install, new versions of Disco go on through the SD card: no reflashing, no cables. Each update is
signed with your own keys, and the Disc checks the signature before it installs anything. The new version then
starts on trial, and if it doesn't work out, the Disc goes back to the previous one by itself.

**Using the Windows or Linux app?** Its Update tab does steps 2 to 4 for you. Go straight to
[step 5](#5-install-and-accept). This page covers the command line and what happens underneath.

An update replaces the Disco interface (`mq_ui`), built-in apps included. It doesn't touch FiiO's player, the boot
scripts, your music or your settings.

## Before you update

- **Use the keys you installed with.** A Disc only accepts updates signed by the keys it was flashed with. Lost them?
  See [Switching](SWITCHING.md#common-situations).
- **Coming from 1.4.0 or older?** Reflash once with the same `--ota-key` ([step 1](#1-make-keys-and-flash-once)).
  Every version since 1.4.1 updates from the SD card.
- **Coming from 3.4.0 or older and using Music Assistant?** After the update, the Disc shows up as a new Sendspin
  player. Remove the old entry.
- `mq_ui` and `mq_ui.build.json` must come from the same release.
- Low on internal storage? Remove unused source archives, never the active or rollback update folders.

## 1. Make keys and flash once

Skip this if you already installed Disco with keys: reuse that keys folder. A Disc won't trust a new key without a
reflash.

From the repository folder, starting from stock V2.57:

```sh
sh ui/tools/owner-keys/diskos-keys.sh
cp diskos-keys/diskos-root.pub.pem payload/
sha256sum diskos-keys/diskos-root.pub.pem
./diskos-installer install \
  --firmware SNOWSKY_DISC_update_20260909_v257.zip \
  --variant public \
  --ui payload/mq_ui \
  --ota-key payload/diskos-root.pub.pem
```

Switch the Disc off, hold Volume Down and plug in USB when asked. Only confirm if the `ota: ON` line shows the hash
printed above; otherwise answer **N**. Use `public`: `dev` turns off USB storage.

What's in the keys folder:

| File | What it is |
|---|---|
| `root.key` | Private. Keep a backup offline. Only used to authorise leaf keys. |
| `leaf.key` | Private. Keep a backup. Signs every update. |
| `diskos-root.pub.pem` / `root.pub.pem` | Public. Installed on the Disc. |
| `leafpub.pem`, `keyauthz`, `keyauthz.sig` | Public. Included in every update. |

Back up the whole folder, and keep the private keys out of the repository, your downloads and the SD card. If an
update is refused, restore the folder from your backup rather than making new keys: new keys mean reflashing.

## 2. Get and check `mq_ui`

Download `mq_ui` and `SHA256SUMS` from the [4.0.0 release](https://github.com/zmd22/diskos-disco/releases/tag/v4.0.0),
then check it:

```sh
awk '$2 == "mq_ui" { print }' SHA256SUMS | sha256sum -c -   # expect: mq_ui: OK
```

Built it yourself? Use `ui/mq_ui` ([build workflow](DEV_WORKFLOW.md)). Never put a `host-render` build on the Disc.

## 3. Sign

```sh
sh ui/tools/owner-keys/diskos-sign.sh path/to/mq_ui 4.0.0    # keys in ./diskos-keys, output in ./diskos-update/
```

The full form is `diskos-sign.sh <binary> [label] [keys-folder] [output-folder]`. The label (up to 32 characters of
`A-Za-z0-9._-`) only names the package; **About** shows the version built into `mq_ui`. The output folder is emptied
first, so never point it at your keys or source.

Each update also carries a timestamp from your computer's clock (whole minutes since 2026-01-01, UTC). The Disc only
accepts a newer timestamp than the last update it accepted, so keep your clock right. To test the same build twice,
sign it again a minute later.

Optionally, check the package (this doesn't prove the key matches your Disc):

```sh
sh payload/diskos-verify.sh /path/to/diskos-keys/diskos-root.pub.pem 1 1 ./diskos-update ./diskos-update/mq_ui
# expect: OK component=mq_ui ...
```

## 4. Copy to the card

Copy the six files from one signing run into `diskos-update/` at the root of the SD card: `mq_ui`,
`update.manifest`, `update.manifest.sig`, `leafpub.pem`, `keyauthz` and `keyauthz.sig`. Don't mix files from
different runs.

> [!IMPORTANT]
> Copy the files one by one, overwriting the old ones. Don't copy the whole folder over an existing one: on some
> exFAT cards, deleting the old folder quietly fails and the new one ends up nested inside it. The Windows and Linux
> apps copy file by file for you.

Eject the card safely. If you used the Disc's USB storage mode, eject on the computer first, then switch the Disc
back to Playback.

## 5. Install and accept

1. On the Disc: **Settings › System › Maintenance › Update from SD Card › Update**. Restart when asked.
2. Check the version in **Settings › Help › About**.
3. Play music for about three minutes and the update is accepted automatically. You can also answer **Keep** (or
   **Go back**) when asked. Just browsing doesn't count.
4. Restart once more to be sure.

An update that hasn't been accepted gets two starts before the Disc rolls it back; repeated crashes roll it back
sooner. Rolling back goes to the previous kept version, then to the one you flashed, then to stock. Avoid restarting
over and over during the trial.

## Troubleshooting

| What you see | What to do |
|---|---|
| No update key installed | The Disc was flashed without `--ota-key`. Reflash with it; signing alone can't add a key. |
| FiiO's interface appears while you're using Disco | Disco stopped. Attach the end of `/usr/data/diskos_crash.log` to an issue. |
| Starts in FiiO's interface after every install | An old "Default UI: Stock" survived. Hold Volume Up at power-on, then **Settings › System › Controls › Default UI › diskOS**. |
| Odd behaviour after upstream diskOS | **Settings › System › Maintenance › Reset diskOS Settings**. Restoring stock doesn't clear diskOS data. |
| Update folder not found | `diskos-update` must be at the root of the card, with all six files. |
| Refused or damaged | Verify the package on the computer, compare the key hashes (below), copy the files again and check the timestamp. |
| Same or older timestamp | The Disc has already accepted a newer one. Compare the device's floor with the package; waiting won't help. |
| "This exact build was rolled back before" | The Disc remembers rolled-back builds; signing again won't help. Use a different build. |
| Not enough space | The Disc's internal data space is full; free space on the SD card doesn't matter here. |
| Old version after the trial | The trial was rolled back or never accepted. Check About. |
| Old version after flashing | Check which file you passed to `--ui`. Flashing clears updates waiting on the card. |

To look closer, turn on **Settings › System › Maintenance › Debug Mode**, which shows the Disc's IP address:

```sh
DISKOS_IP=192.168.1.50  # shown in Debug Mode
ssh "root@$DISKOS_IP" 'cat /usr/data/updates/last_result'
ssh "root@$DISKOS_IP" 'cat /tmp/.diskos_run; cat /usr/data/updates/accepted; cat /usr/data/updates/rejected'
ssh "root@$DISKOS_IP" 'tail -n 30 /usr/data/diskos_install.log'
ssh "root@$DISKOS_IP" 'sha256sum /etc/diskos-ota/root.pub.pem'
```

`/tmp/.diskos_run` describes the running build, and `rejected` lists rolled-back builds. The last hash must match
`sha256sum diskos-keys/diskos-root.pub.pem`. Some of these files only appear after the first update. Never copy
`mq_ui` over SSH or edit the boot manifest: the Disc rejects it and falls back to stock.

### About the timestamps

`diskos-sign.sh` uses the current minute, raised above the last one recorded in your keys folder
(`keys/last-epoch`) if needed. It can't see what the Disc has already accepted, so if you sign from two different
copies of the keys folder, the Disc may refuse a package that looks newer. Keep one keys folder, compare the
manifest's timestamp with the device's before installing, and never lower the Disc's floor or edit a signed manifest.

## Going back to stock

**Settings › System › Controls › Default UI › Stock** makes FiiO's interface the default; holding Volume Up at
power-on starts the other one, once. Boot scripts and keys only change when you reflash. See
[Going back](https://github.com/zmd22/diskos-disco/blob/v4.0.0/README.md#going-back) and [Switching](SWITCHING.md).
