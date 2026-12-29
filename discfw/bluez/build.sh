#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds discfw/bluez/bluetoothd.xz: the Bluetooth service of discfw 1.0.2 with the two patches in this folder, which discfw's
# author gave in https://github.com/olegantonyan/discfw/pull/22 (0004 is BlueZ's own 43de1ef). It needs discfw's toolchain, so
# this runs discfw's own build up to BlueZ, as the job "Bluetooth service" on GitHub does.
#
#     discfw/bluez/build.sh WORKDIR          needs git, xz and Docker, about 10 GB and half an hour
#
# It builds it without the patches too, as "stock", to compare with discfw's own: code and data are the same there, byte for byte. The
# files aren't, because the length of WORKDIR's name stays in them.
set -eu
COMMIT=389da7ba238a89613dab1bfbb9609aa24d1aceba            # discfw 1.0.2
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"
cd "$1"
[ -d discfw ] || git clone -q https://github.com/olegantonyan/discfw
cd discfw
git checkout -q -f $COMMIT
rm -f patches/packages/bluez5_utils/000[34]-*
export DISC_ENGINE=docker

# stripped, and without the build machine's folder in it, as Buildroot does it for the image
take() {
	scripts/docker-build sh -ec "t=\$PWD/output/$1.tree; rm -rf \$t; mkdir -p \$t
		output/host/bin/mipsel-linux-strip --remove-section=.comment --remove-section=.note -o \$t/bluetoothd output/target/usr/libexec/bluetooth/bluetoothd
		HOST_DIR=\$PWD/output/host TARGET_DIR=\$t PER_PACKAGE_DIR=\$PWD/output/per-package buildroot/support/scripts/fix-rpath target"
	cp "output/$1.tree/bluetoothd" "../$1"
	sha256sum "../$1"
}
scripts/docker-build make br-host-patchelf br-bluez5_utils
take stock

cp "$here"/000[34]-*.patch patches/packages/bluez5_utils/
scripts/docker-build make br-bluez5_utils-dirclean
scripts/docker-build make br-bluez5_utils
take bluetoothd
xz -9e -k -f ../bluetoothd
