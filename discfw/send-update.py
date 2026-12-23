#!/usr/bin/env python3
"""Send a Disco image from this computer to the Disc over Wi-Fi.

    python3 send-update.py discfw-disco-....squashfs 192.168.1.50

On the Disc, turn on Settings > System > Maintenance > Debug Mode first: it shows the address and the password that ssh
asks for here. The Disc downloads the image through that one ssh connection (nothing on this computer has to accept
connections), then goes through the same steps as an update from GitHub: check, trial start, write. If the new version
doesn't start, the Disc goes back to the one it has.

SPDX-License-Identifier: GPL-3.0-or-later
"""
import argparse
import hashlib
import http.server
import os
import re
import shutil
import subprocess
import sys
import threading

REMOTE = r"""
field() { discfw ota status | sed -n "s/.* $1=\([^ ]*\).*/\1/p"; }
was=nightly
cleanup() { rm -f /run/ota.url; [ "$was" = nightly ] || discfw set ota.channel "$was" > /dev/null; }
trap cleanup EXIT INT TERM HUP
# an image from this computer is taken by its build time, whatever its number
was=$(discfw get ota.channel | sed 's/.*[= ]//')
[ "$was" = nightly ] || discfw set ota.channel nightly > /dev/null
echo http://127.0.0.1:18080 > /run/ota.url
discfw ota check > /dev/null
i=0
while sleep 1; do s=$(field ota); [ "$s" = checking ] && [ $i -lt 60 ] || break; i=$((i + 1)); done
case "$s" in
available) ;;
current) echo "The Disc already has this version or a newer one."; exit 1 ;;
*) echo "The Disc can't use this update ($s $(field otaerr))."; exit 1 ;;
esac
r=$(discfw ota install); case "$r" in err*) echo "$r" | sed 's/.*msg=//;s/%20/ /g;s/%25/%/g'; exit 1 ;; esac
last=
while sleep 1; do
	s=$(field ota); p=$(field otapct)
	case "$s" in
	downloading) [ "$p" = "$last" ] || echo "Sending: $p%"; last=$p ;;
	verifying) echo "Checking..." ;;
	ready) echo "Sent. The Disc restarts, tries the new version and writes it. Don't switch it off."; exit 0 ;;
	*) echo "Failed: $(field otaerr)"; exit 1 ;;
	esac
done
"""


class Handler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


def release_line(image):
    """name= sha256= ... as discfw's updater reads it; the build time and commit are in the file build-image.sh writes beside the image."""
    info = image + ".txt"
    if not os.path.exists(info):
        sys.exit(f"{info} is missing: it is made together with the image")
    with open(info) as f:
        line = f.readline().strip()
    with open(image, "rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest() if hasattr(hashlib, "file_digest") else hashlib.sha256(f.read()).hexdigest()
    if f"sha256={digest}" not in line.split():
        sys.exit("The image is damaged: it doesn't match its .txt file")
    return line


def main():
    ap = argparse.ArgumentParser(description="Send a Disco image to the Disc over Wi-Fi.")
    ap.add_argument("image", help="discfw-....squashfs, with its .txt file beside it")
    ap.add_argument("disc", help="the Disc's address, as Debug Mode shows it")
    ap.add_argument("--ssh", default="ssh", help=argparse.SUPPRESS)
    a = ap.parse_args()
    image, disc = os.path.abspath(a.image), a.disc.split("@")[-1]
    if not re.fullmatch(r"[0-9A-Za-z.:-]+", disc) or disc.startswith("-"):
        sys.exit("That isn't an address")
    if not shutil.which(a.ssh):
        sys.exit("ssh isn't installed on this computer")
    line = release_line(image) + "\n"
    name = os.path.basename(image)
    if f"name={name}" not in line.split():
        sys.exit(f"The image was renamed; its name must be the one in {name}.txt")

    class Release(Handler):
        def translate_path(self, path):
            return image if path == f"/download/discfw-dev/{name}" else os.devnull + "-none"

        def do_GET(self):
            if self.path != "/download/discfw-dev/ota.txt":
                return super().do_GET()
            self.send_response(200)
            self.send_header("Content-Length", str(len(line)))
            self.end_headers()
            self.wfile.write(line.encode())

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Release)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]
    return subprocess.run([a.ssh, "-R", f"18080:127.0.0.1:{port}", "-o", "ExitOnForwardFailure=yes",
                           "-o", "StrictHostKeyChecking=accept-new", f"root@{disc}", REMOTE]).returncode


if __name__ == "__main__":
    sys.exit(main())
