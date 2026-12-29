# Bluetooth

[README](../README.md) · [Settings](DISPLAY_SETTINGS.md)

For Disco 4, see [its Bluetooth page](https://github.com/zmd22/diskos-disco/blob/v4.0.0/docs/BLUETOOTH.md).

## Headphones and speakers

Pair them in **Settings › Connectivity › Bluetooth**. The top of that screen switches Bluetooth on and off, the bottom scans again. The list shows
which devices are saved, and the codec and battery of connected headphones if they report it. When they connect, the sound moves to them. When they disconnect, playback pauses instead of carrying
on through the headphone jack. A song that plays while headphones connect waits a few seconds, then goes on in them. Headphones paired under FiiO's firmware or Disco 4 have to be paired once more.

discfw does the Bluetooth work, with BlueZ and BlueALSA. Every codec is built in; there's nothing to switch on.

## Codecs

Choose in **Settings › Connectivity › Bluetooth Codec**.

| Choice | What you get |
|---|---|
| **Best available** (default) | The best the headphones have: aptX HD, then aptX, AAC, SBC. |
| **SBC, AAC, aptX, aptX HD** | That codec. Headphones without it use the best one they have. |
| **LDAC** | LDAC, only when you choose it, because it needs a strong connection. |

Headphones that connect by themselves choose the codec, and keep it. To get the one you set here, connect them from the Disc. Sound goes out at 44.1 kHz.

**Song Info** shows the codec in use. There's no aptX Adaptive or aptX Lossless: no open-source encoder exists for them, so such headphones get aptX.

**It stutters?** Choose AAC or SBC. LDAC is the first to suffer from a weak connection.

## Playing from a phone

**Settings › Audio › Working mode › Bluetooth DAC** turns the Disc into a Bluetooth receiver. It takes SBC, AAC, aptX and aptX HD, but not LDAC.

## What was tested

Pairing is confirmed on a real Disc, and so is one pair of headphones (Sennheiser MOMENTUM True Wireless 4) that connects by itself and plays, since 5.5.0. Which codec other headphones
get, and how it sounds, is not. If yours don't work,
[open an issue](https://github.com/zmd22/diskos-disco/issues) with their name and the codec Song Info shows.
