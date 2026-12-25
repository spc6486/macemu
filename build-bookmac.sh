#!/usr/bin/env bash
# Build from a clean tree to avoid reusing objects with different CXX flags.
set -euo pipefail
cd "$(dirname "$0")"
[[ $(uname -sm) == "Linux aarch64" ]] || { echo "Requires Linux ARM64" >&2; exit 1; }
for emu in SheepShaver BasiliskII; do
    (
        cd "$emu/src/Unix"
        if [[ -e Makefile || -e obj/main_unix.o ]]; then
            echo "Use a clean source checkout for $emu" >&2
            exit 1
        fi
        flags="g++ -DBOOKMAC_COMBINED"
        if [[ $emu == BasiliskII ]]; then flags+=" -DBOOKMAC_COLD_RESET"; fi
        CPPFLAGS=-DMEM_BULK ./autogen.sh --enable-sdl-video=yes --enable-sdl-audio=yes --with-bincue
        grep -q '^#define ENABLE_GTK 1' config.h || { echo "Missing GTK editor" >&2; exit 1; }
        make -j1 CXX="$flags" "$emu"
        grep -aq 'BookMac 1.0.0' "$emu"
        grep -aq 'Enable ARM64 JIT' "$emu"
        sha256sum "$emu"
    )
    bash "$emu/tests/bookmac/run.sh"
done
