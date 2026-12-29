#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Makes the Disco image: discfw's released root filesystem with Disco as its interface.
#
#     sudo discfw/build-image.sh discfw-1.0.2.squashfs OUTDIR            a test version, known by its commit
#     sudo discfw/build-image.sh discfw-1.0.2.squashfs OUTDIR release    a release, known by DISCO_VERSION (and DISCO_TEST_LABEL)
#
# Needs squashfs-tools with LZO, patch, python3, and the three programs built for the Disc from a committed tree:
#     make -C ui clean && make -C ui CROSS=... mq_ui && make -C ui CROSS=... diskos-artdec
#     sonic/build-disc.sh ...                               (the cross compiler's prefix, as in CROSS)
# Must run as root, so that the files in the image keep their owners. It contains none of FiiO's files: discfw takes those from the
# player's own recovery partition at startup.
set -eu
# the release this was made and tested with: https://github.com/olegantonyan/discfw/releases/tag/1.0.2
BASE_SHA256=e5235bae15ed52299705e5a828b3971912dbb3db91b92020ddccaba8d125664d
BASE_VERSION=1.0.2
BLUETOOTHD_SHA256=e195dc2ac724a87b5acf5e62ba3664147b59fee113f8b608e9c24a15619f88ca   # discfw 1.0.2's with bluez/*.patch
MAX=100663296                                              # the root filesystem partition
ROOM=30695424                                              # 5.2.0: a Disc needs this and 2 MB free on /usr/data to update over Wi-Fi

die() { echo "build-image: $*" >&2; exit 1; }
[ $# = 2 ] || { [ $# = 3 ] && [ "$3" = release ]; } || die "usage: build-image.sh DISCFW.squashfs OUTDIR [release]"
[ "$(id -u)" = 0 ] || die "run this as root"
here=$(cd "$(dirname "$0")" && pwd)
top=$(dirname "$here")
base=$1 out=$2
[ "$(sha256sum "$base" | cut -d' ' -f1)" = "$BASE_SHA256" ] || die "$base is not discfw $BASE_VERSION"
for f in mq_ui diskos-artdec; do
	readelf -h "$top/ui/$f" 2>/dev/null | grep -q 'Machine:.*MIPS' || die "ui/$f isn't built for the Disc"
done
tap=$here/soundtap/libdisco-soundtap.so                     # made together with mq_ui
readelf -h "$tap" 2>/dev/null | grep -q 'Machine:.*MIPS' || die "discfw/soundtap/libdisco-soundtap.so isn't built for the Disc"
readelf -h "$top/sonic/diskos-sonic" 2>/dev/null | grep -q 'Machine:.*MIPS' || die "sonic/diskos-sonic isn't built for the Disc"
grep -aq 'discsys: connection lost' "$top/ui/mq_ui" || die "ui/mq_ui isn't built from today's source: make -C ui clean, then build it again"

built=$(date -u +%Y-%m-%dT%H:%M:%SZ)
commit=$(git -C "$top" rev-parse --short=7 HEAD)
git -C "$top" diff --quiet HEAD -- || commit=$commit-dirty
version=$(sed -n 's/^#define DISCO_VERSION *"\(.*\)".*/\1/p' "$top"/ui/*.h | head -n 1)
name=discfw-disco-$(echo "$built" | tr -d ':-' | cut -c1-13)-$commit.squashfs
number=                                                    # only releases have one: the updater compares it on the release channel
if [ "${3:-}" = release ]; then
	echo "$version" | grep -qE '^[0-9]+\.[0-9]+\.[0-9]+$' || die "DISCO_VERSION is not a release number: $version"
	[ "$commit" = "${commit%-dirty}" ] || die "commit your changes before building a release"
	label=$(sed -n 's/^#define DISCO_TEST_LABEL *"\(.*\)".*/\1/p' "$top/ui/version.h")
	echo "$label" | grep -qE '^[a-z]*$' || die "DISCO_TEST_LABEL must be plain small letters: $label"
	grep -aqF "$version" "$top/ui/mq_ui" || die "ui/mq_ui isn't version $version; build it again"
	number=$version${label:+-$label}                       # 5.1.0-test: a test build after 5.1.0, not for everyone
	name=discfw-disco-$number.squashfs
fi

mkdir -p "$out"
tmp=$(mktemp -d "$out/image.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
r=$tmp/root
unsquashfs -no-progress -d "$r" "$base" > /dev/null
patch -s -p1 -d "$r" < "$here/rootfs.patch"
python3 "$here/fix-dac-filter.py" "$r/usr/sbin/discd"
xz -dc "$here/bluez/bluetoothd.xz" > "$r/usr/libexec/bluetooth/bluetoothd"   # made by bluez/build.sh
[ "$(sha256sum "$r/usr/libexec/bluetooth/bluetoothd" | cut -d' ' -f1)" = "$BLUETOOTHD_SHA256" ] || die "bluez/bluetoothd.xz isn't the tested one"
find "$r" -name '*.orig' -exec rm {} +
cp -R --no-preserve=ownership "$here/overlay/." "$r/"
python3 "$here/slim-image.py" "$r"                          # the updater needs room for the whole image on the Disc
install -D -m 0755 "$top/ui/mq_ui" "$r/usr/bin/discui"     # discfw starts, watches and updates its interface by this name
install -D -m 0755 "$top/ui/diskos-artdec" "$r/opt/diskos/bin/diskos-artdec"
install -D -m 0755 "$tap" "$r/usr/lib/libdisco-soundtap.so"
install -D -m 0755 "$top/sonic/diskos-sonic" "$r/opt/diskos/bin/diskos-sonic"
install -D -m 0644 "$top/licenses/GPL-3.0.txt" "$r/usr/share/disco/LICENSE"   # the interface; the MIT parts are in NOTICE.md
install -D -m 0644 "$top/LICENSE" "$r/usr/share/disco/LICENSE.MIT"
install -D -m 0644 "$top/NOTICE.md" "$r/usr/share/disco/NOTICE.md"
install -D -m 0644 "$top/licenses/RUST-diskos-sonic.txt" "$r/usr/share/disco/RUST-diskos-sonic.txt"

date +%s > "$r/etc/discfw-build"
{
	echo "discfw $built $commit${number:+ $number}"
	echo "disco ${version:-unknown}"
	echo "version $BASE_VERSION"
} > "$r/etc/discfw-release"
cat > "$r/usr/lib/os-release" <<END
NAME=Disco
ID=discfw
VERSION="$built ($commit)"
BUILD_ID=$commit
PRETTY_NAME="Disco on discfw $BASE_VERSION, $built ($commit)"
HOME_URL=https://github.com/zmd22/diskos-disco
END
for f in "$r/etc/mdns.d/discfw.service" "$r/etc/avahi/services/discfw.service"; do
	sed -i "s/version=$BASE_VERSION/version=$built/" "$f"
done

mksquashfs "$r" "$tmp/$name" -comp lzo -b 131072 -noappend -no-progress > /dev/null
size=$(stat -c %s "$tmp/$name")
[ "$size" -le $MAX ] || die "the image is $size bytes, more than fits ($MAX)"
[ "$size" -le $ROOM ] || die "the image is $size bytes, larger than 5.2.0 ($ROOM): Discs that could update so far may not have room for it"
echo "name=$name sha256=$(sha256sum "$tmp/$name" | cut -d' ' -f1) size=$size built=$built commit=$commit${number:+ version=$number}" > "$tmp/$name.txt"
mv "$tmp/$name" "$tmp/$name.txt" "$out/"
echo "$out/$name ($size bytes)"
