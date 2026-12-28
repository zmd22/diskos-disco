#!/bin/bash
# Prepares a machine for work on diskOS Disco!: build tools, simulator packages, the Disc's compiler, a warm compiler cache.
# Does nothing without the repository. No step can stop a session from starting. Log: /var/log/disco-setup.log
[ -f diskos-disco/ui/Makefile ] || exit 0
exec > /var/log/disco-setup.log 2>&1
top=$PWD/diskos-disco

packages() {
	export DEBIAN_FRONTEND=noninteractive
	timeout 60 apt-get update -q
	timeout 90 apt-get install -y -q ccache squashfs-tools patch qemu-user-static mpd mpc alsa-utils socat sqlite3 \
		libmpdclient2t64 libasan8 libubsan1 libglib2.0-0t64 libfmt9 python3-pil
}

compiler() {     # the Disc's compiler, from this project's own release, checked before it is unpacked
	[ -x /opt/mipsel-n2008-musl-cross/bin/mipsel-linux-musl-gcc ] && return
	t=$(mktemp -d)
	curl -fsSL --max-time 60 -o "$t/tc.tar.xz" https://github.com/zmd22/diskos-disco/releases/download/\
toolchain-gcc11.2/mipsel-n2008-musl-cross-gcc11.2.0-musl1.2.6-linux-x86_64.tar.xz &&
	echo "20a212c029f6da26c7545c5c96547cfa92a68d0df408a4943abbcc35a3ac49c6  $t/tc.tar.xz" | sha256sum -c - &&
	tar -xJf "$t/tc.tar.xz" -C "$t" && mv "$t/mipsel-n2008-musl-cross" /opt/
	rm -rf "$t"
}

packages & compiler & wait

# gcc and mipsel-linux-musl-gcc go through the cache: an unchanged file is not compiled twice
bin=/opt/mipsel-n2008-musl-cross/bin
if [ -x $bin/mipsel-linux-musl-gcc ]; then
	ln -sf $bin/mipsel-linux-musl-* /usr/local/bin/
fi
if command -v ccache; then
	echo "cache_dir = /var/cache/ccache" > /etc/ccache.conf
	ln -sf /usr/bin/ccache /usr/local/bin/gcc
	if [ -x $bin/mipsel-linux-musl-gcc ]; then
		rm -f /usr/local/bin/mipsel-linux-musl-gcc
		printf '#!/bin/sh\nexec ccache %s/mipsel-linux-musl-gcc "$@"\n' $bin > /usr/local/bin/mipsel-linux-musl-gcc
		chmod +x /usr/local/bin/mipsel-linux-musl-gcc
	fi
	# fill the cache with one build for this computer and one for the Disc, then leave the checkout as it was
	for cross in "" mipsel-linux-musl-; do
		timeout 80 make -s -C "$top/ui" CROSS=$cross DISCFW=1 -j"$(nproc)" mq_ui > /dev/null
		echo "build with '$cross': $?"
		make -s -C "$top/ui" CROSS=$cross DISCFW=1 clean > /dev/null
		rm -rf "$top/ui/vendor/smb-build"
	done
fi
exit 0
