#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Builds diskos-sonic for the Disc: sonic/diskos-sonic, for discfw/build-image.sh.
#
#     sonic/build-disc.sh /opt/mipsel-n2008-musl-cross/bin/mipsel-linux-musl-
#
# The argument is the cross compiler's prefix, the same as CROSS= for ui/Makefile. Needs rustup; it fetches the Rust below. Rust has
# no ready-made standard library for the Disc's processor (MIPS32r2 with 64-bit floating point registers and IEEE 754-2008 NaNs), so
# it is built along, which only works with a nightly Rust: one fixed day, so that every build is made with the same compiler.
set -eu
RUST=nightly-2026-12-26
cross=${1:?"usage: build-disc.sh CROSS_PREFIX"}
cd "$(dirname "$0")"
gcc=$(command -v "${cross}gcc") || { echo "build-disc: no ${cross}gcc" >&2; exit 1; }
rustup toolchain list | grep -q "^$RUST" || rustup toolchain install "$RUST" --profile minimal
rustup component add rust-src --toolchain "$RUST" 2> /dev/null
# Rust's musl build asks for libunwind; GCC's own unwinder does the same job
mkdir -p target/shim
cp "$("$gcc" -print-file-name=libgcc_eh.a)" target/shim/libunwind.a
export CARGO_TARGET_DISC_TARGET_LINKER="$gcc"
export RUSTFLAGS="-Lnative=$PWD/target/shim -Clink-arg=-lgcc --remap-path-prefix=$PWD=sonic --remap-path-prefix=${CARGO_HOME:-$HOME/.cargo}=cargo"
cargo "+$RUST" build --release --locked -Zbuild-std=std,panic_abort -Zjson-target-spec --target disc-target.json
cp target/disc-target/release/diskos-sonic diskos-sonic
readelf -h diskos-sonic | grep -q 'Flags:.*nan2008.*o32.*mips32r2' || { echo "build-disc: not for the Disc's processor" >&2; exit 1; }
sha256sum diskos-sonic
