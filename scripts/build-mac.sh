#!/bin/sh
# Build Classic Mac targets inside the Retro68 container. Usage: build-mac.sh [target]
# Retro68's add_application(Foo ...) makes target Foo (the 68k code) plus Foo_APPL
# (the MacBinary Foo.bin); for an application target we build both.
# Build order: the installer (target MoofInstaller -> build-mac/installer/MoofTCP Installer.bin) embeds
# build-mac/moof/MoofTCP.bin (CMake builds it first) AND the Lite file build-mac-lite/moof/MoofTCP.bin,
# which this script builds first (MT_LITE=1 ... MoofTCP, same MT_EXTRA_CFLAGS) for any installer target
# or a whole-tree build, so `build-mac.sh MoofInstaller` alone is enough.
# MT_LITE=1 builds MoofTCP Lite (CMake MT_NO_DHCP=ON: no DHCP client) into build-mac-lite/ instead
# (scripts/variant.sh); the two trees never mix. The Lite tree has no installer target.
# MT_VERSION=<version> (scripts/release.sh sets it) is the version of every 'vers' resource and version string;
# unset, the build is a development version named after the last release tag (scripts/mkvers.py, run here on
# the host because the container cannot see git; it writes <tree>/version/, rewriting it only on a change).
set -e
cd "$(dirname "$0")/.."
. scripts/variant.sh
R68_TOOLCHAIN=/Retro68-build/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake

# the one installer embeds both MoofTCP files: build them first (the Lite one from its own tree; on a fresh
# tree the embed rule does not build this tree's MoofTCP by itself either)
if [ "$BM" = build-mac ]; then
  case "${1:-}" in
    ""|MoofInstaller|MoofInstallerDbg|MoofInstallerApp|MoofInstallerDbgApp) MT_LITE=1 scripts/build-mac.sh MoofTCP; scripts/build-mac.sh MoofTCP;;
  esac
fi

python3 -I scripts/mkvers.py "$BM/version" "${MT_VERSION:-}"

# Configure on every call (cheap): flag changes here and new mac/ subdirectories apply
# without deleting build-mac/. MT_EXTRA_CFLAGS adds C flags (e.g. -DMT_STACK_PAINT=4096, mt_stackmark.h). -m68000 (C and asm): the target is a 68000 Mac Classic.
scripts/r68 cmake -S mac -B "$BM" \
  -DCMAKE_TOOLCHAIN_FILE="$R68_TOOLCHAIN" -DMT_NO_DHCP="$MT_NO_DHCP_OPT" \
  "-DCMAKE_C_FLAGS=-m68000 $MT_EXTRA_CFLAGS" -DCMAKE_ASM_FLAGS=-m68000 >/dev/null
if [ -n "$1" ]; then
  if scripts/r68 cmake --build "$BM" --target help | grep -q "\.\.\. $1_APPL\$"; then
    scripts/r68 cmake --build "$BM" --target "$1_APPL"
  else
    scripts/r68 cmake --build "$BM" --target "$1"
  fi
else
  scripts/r68 cmake --build "$BM"
fi
