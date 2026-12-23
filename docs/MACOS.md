# Disco! on macOS

[README](../README.md) · [SD updates](UPDATING.md) · [Switching](SWITCHING.md)

> [!IMPORTANT]
> **This page is only about Disco 4,** which keeps working but is no longer supported. Please move to Disco 5: one flash over USB with
> discfw's flasher, then updates over Wi-Fi. **[Install Disco 5](INSTALL.md)**

There's no Mac app yet, so this is a command-line install. It's based on
[b0hemia's diskOS 1.2.0 install notes](https://github.com/b0hemia/diskos/tree/v1.2.0#install) and hasn't been tested
on a real Mac yet.

You need a Mac, a USB data cable, FiiO's unmodified **V2.57 firmware ZIP** and about 30 minutes. Install over stock
V2.57, not over upstream diskOS or another build. Run everything as your normal user, **without sudo**. Disco is a
hobby project, provided as-is: back up your music first.

## 1. Source and Python

Unpack the source from the [4.0.0 release](https://github.com/zmd22/diskos-disco/releases/tag/v4.0.0):

```sh
cd ~/Downloads/diskos-disco-*
python3 --version   # needs 3.8 or newer
uname -m            # arm64 (Apple Silicon) or x86_64 (Intel)
```

Python from [python.org](https://www.python.org/downloads/macos/) includes Tk, which the app window needs. With
Homebrew, install `python3` plus the `python-tk@<major.minor>` that `./install.sh` asks for; the command line works
without Tk. On Apple Silicon, use a native shell, not Rosetta.

## 2. Flash tools

### Apple Silicon: download them

From [b0hemia/diskOS 1.2.0](https://github.com/b0hemia/diskos/releases/tag/v1.2.0), download
[diskos-installer-macos-arm64.tar.gz](https://github.com/b0hemia/diskos/releases/download/v1.2.0/diskos-installer-macos-arm64.tar.gz)
and [SHA256SUMS](https://github.com/b0hemia/diskos/releases/download/v1.2.0/SHA256SUMS) to `~/Downloads`. Check the
download, then unpack only the tools into the Disco folder:

```sh
(cd ~/Downloads && shasum -a 256 diskos-installer-macos-arm64.tar.gz)   # must match SHA256SUMS
mkdir -p vendor
tar -xzf ~/Downloads/diskos-installer-macos-arm64.tar.gz \
  -C vendor --strip-components 2 diskos-installer/vendor/macos-arm64
```

That puts `usbboot`, `mksquashfs`, `unsquashfs` and their files in `vendor/macos-arm64/`. They're the same tools Disco
uses; keep using Disco's installer and payload.

### Intel: build them once

```sh
xcode-select --install     # if you don't have it; Homebrew is needed too
bash vendor/setup-macos.sh # builds vendor/macos-x86_64/
```

The script pins exact versions ([build inputs](../build/NATIVE_TOOLS.md#pinned-macos-arm64-build-inputs)). If it
reports a mismatch, follow its instructions rather than working around it.

## 3. Prepare

```sh
./install.sh                # sets up Python for the installer
./diskos-installer doctor   # "player missing" is expected until the Disc is in flash mode
sh ui/tools/owner-keys/diskos-keys.sh          # once: make update keys (optional, recommended)
cp diskos-keys/diskos-root.pub.pem payload/
```

Keep `diskos-keys` private and backed up, and reuse it if you already have one. Without keys, leave out `--ota-key`
below, but you won't be able to install updates from the SD card.

## 4. Install

Keep the Mac awake. Switch the Disc off, hold **Volume Down** and connect USB (the screen stays black). Allow the USB
accessory if macOS asks.

```sh
./diskos-installer install \
  --firmware ~/Downloads/SNOWSKY_DISC_update_20260909_v257.zip \
  --variant public \
  --ui payload/mq_ui \
  --ota-key payload/diskos-root.pub.pem
shasum -a 256 payload/diskos-root.pub.pem      # must match the key fingerprint in the summary before you confirm
```

Wait until flashing and verification finish. `public` keeps USB storage working. Prefer a window?
`./diskos-installer gui` does the same: choose Public, the firmware ZIP, `payload/mq_ui` as the custom UI, and your
public key.

## After installing

- **Starts in FiiO's interface?** Hold **Volume Up** at power-on, then set **Settings › System › Controls › Default
  UI** to **diskOS**.
- **Coming from another diskOS build?** If anything misbehaves, use **Settings › System › Maintenance › Reset diskOS
  Settings**.
- **Updates:** [from the SD card](UPDATING.md), signed with the same keys. You don't need to build anything.
- **macOS blocks a tool:** allow it in **System Settings › Privacy & Security**, and keep the tool folder complete,
  including `lib/`.
- **`usbboot` missing or error E102:** the tools are missing, or don't match your Python's architecture.
- **Back to stock:** `./diskos-installer restore-stock`. Keep the saved stock backup.
