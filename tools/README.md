# Tools

[`disco`](disco) is the one command for daily work: build, simulator, pictures, tests, discfw check, versions. `tools/disco --help`, and
[CLAUDE.md](../CLAUDE.md) for when to use which. `dev/` belongs to it.

## Look at a real Disc over Wi-Fi

`diskos-shot.sh` saves the Disc's screen as a PNG, `diskos-touch.sh` taps and swipes on it. They need `ssh`, `sshpass` and, for the picture, `python3` with
Pillow. Both were written for Disco 4 and haven't been tried on Disco 5, where the screen and the touch panel are the same devices.

Turn on **Settings › System › Debug Mode**. It shows the address and a password, which is new each time:

```sh
export DISKOS_IP=192.168.x.x DISKOS_PW=xxxxxxxxxx
tools/diskos-shot.sh home.png                    # reads /dev/fb0 (360 × 360, mounted upside down) and turns it upright
tools/diskos-touch.sh tap 180 116                # 0 to 359 from the top left, as in the picture
tools/diskos-touch.sh swipe 40 125 320 125
```

Touches need `tinj` on the Disc, once per Disc:

```sh
/opt/mipsel-n2008-musl-cross/bin/mipsel-linux-musl-gcc -O2 -static -o tinj tools/tinj.c
sshpass -e ssh root@"$DISKOS_IP" 'cat > /usr/data/tinj && chmod 755 /usr/data/tinj' < tinj     # with SSHPASS set to the password
```

A tap holds for about 90 ms; small buttons are missed now and then. To put a new build on the Disc use
[`discfw/send-update.py`](../docs/DISCFW.md#updates), never a copy over the running program.

## Website

`render-zune-site.py` draws the made-up covers for the Zune pictures on the website.
