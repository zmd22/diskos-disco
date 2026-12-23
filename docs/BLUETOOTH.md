# Bluetooth audio

[README](../README.md) · [Settings](DISPLAY_SETTINGS.md)

This page is about Disco 4 on FiiO's firmware. The discfw preview works differently: see [Disco on discfw](DISCFW.md).

> [!WARNING]
> Codec selection, aptX, Quiet Wi-Fi and everything else on this page are experimental. They were tested on one Disc
> with two pairs of headphones. Wired is the reliable choice.

Pair headphones in **Settings › Connectivity › Bluetooth**. Sound follows them automatically when they connect.

## Codecs

Choose in **Settings › Connectivity › Bluetooth › Bluetooth Codec**. The choice applies from the next connection.

| Choice | Codecs tried, best first |
|---|---|
| **aptX/LDAC Mobile / Standard / High** | LDAC, aptX HD, aptX, AAC, SBC. Mobile, Standard or High sets the LDAC quality. |
| **AAC** | AAC, then SBC. Worth a try if LDAC stutters. |
| **SBC** | SBC only. |

Each pair of headphones gets the best codec it supports; Disco learns this the first time it connects. **Song Info**
shows the codec in use, such as *Bluetooth · LDAC*.

## aptX and aptX HD

FiiO's own Bluetooth only does SBC, AAC and LDAC. Disco brings its own open-source aptX support (BlueALSA with
libfreeaptx), built into the interface, so it arrives with a normal SD update.

1. Turn on **Settings › Connectivity › aptX (experimental)** and wait until it says it's ready.
2. Choose a **Bluetooth Codec** that starts with *aptX/LDAC*.
3. Turn Bluetooth off and on again.

The first connection with new headphones may use SBC while Disco learns what they support. With the aptX switch off
(the default), Bluetooth works exactly as FiiO made it.

- **LDAC runs on FiiO's Bluetooth, aptX on Disco's**, because LDAC on Disco's side froze the Disc in testing. When
  Disco has to swap between them, it pauses and reconnects once (*Reconnecting for LDAC…* or *…for aptX…*). Press
  Play afterwards.
- **No aptX Adaptive or aptX Lossless:** there's no open-source encoder for them. Such headphones get classic aptX.

## When a codec fails

- A codec that fails steps down to the next one, for that connection only. The next connection tries the best one
  again.
- If the Disc restarts just as a codec plays for the first time on some headphones, Disco skips that codec for them
  from then on and tells you. Choose the Bluetooth Codec again to retry.

## Quiet Wi-Fi for Bluetooth

Wi-Fi and Bluetooth share one 2.4 GHz radio. **Settings › Connectivity › Quiet Wi-Fi for Bluetooth** (on by default)
turns on Wi-Fi power saving during Bluetooth playback, and stops Wi-Fi searching for networks while it's
disconnected, so the headphones get more airtime. LDAC benefits most. Wi-Fi keeps
working, and goes back to normal when sound leaves Bluetooth.

## Known limits

- Press **Play** after switching headphones.
- LDAC drops out? Keep Quiet Wi-Fi on, or choose **aptX/LDAC Mobile**, which uses about half the bitrate of Standard.
- Codec selection needs firmware V2.57.
