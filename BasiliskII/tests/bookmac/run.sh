#!/usr/bin/env bash
# Run after building Basilisk II on Linux with SDL2 and direct addressing.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
cd "$here/../../src/Unix"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
"${CXX:-g++}" -std=c++11 -O2 "$here/../../../BasiliskII/tests/bookmac/framebuffer.cpp" -o "$tmp/framebuffer"
"$tmp/framebuffer"
"${CXX:-g++}" -std=c++11 -O2 "$here/../../../BasiliskII/tests/bookmac/tick_wait.cpp" -o "$tmp/tick-wait"
"$tmp/tick-wait"
if [[ $(uname -m) == aarch64 ]]; then
    for variant in -DSHEEPSHAVER -USHEEPSHAVER; do
        "${CXX:-g++}" -std=c++11 -O2 "$variant" -DHAVE_PTHREAD_COND_INIT "$here/options.cpp" -o "$tmp/options"
        for choice in default off custom general override; do
            env -i "$tmp/options" "$choice"
        done
    done
    "${CXX:-g++}" -std=c++11 -O2 "$here/../../../BasiliskII/tests/bookmac/arm64_leaf.cpp" -o "$tmp/leaf"
    timeout 20s "$tmp/leaf"
    "${CXX:-g++}" -std=c++11 -O2 "$here/../../../BasiliskII/tests/bookmac/blocks.cpp" -o "$tmp/blocks"
    timeout 20s "$tmp/blocks"
fi
read -ra sdl_flags <<< "$(sdl2-config --cflags)"
flags=(-DHAVE_CONFIG_H -DMEM_BULK -DDIRECT_ADDRESSING -DUPDATE_UAE -DFPU_MPFR
       -I../uae_cpu_2021 -I../include -I. -I../CrossPlatform -I../slirp -I../SDL -I..
       "${sdl_flags[@]}" -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections -pthread)
tests="$here/../../../SheepShaver/tests/bookmac"
"${CXX:-g++}" "${flags[@]}" "$here/presentation.cpp" -o "$tmp/presentation" -lSDL2
timeout -k 2s 20s "$tmp/presentation"
"${CXX:-g++}" "${flags[@]}" -DBOOKMAC_VBL_SCAN "$here/presentation.cpp" -o "$tmp/presentation-bookmac" -lSDL2
timeout -k 2s 20s "$tmp/presentation-bookmac"
"${CXX:-g++}" "${flags[@]}" "$tests/timer_regression.cpp" -o "$tmp/timer"
timeout -k 2s 20s "$tmp/timer"
"${CXX:-g++}" "${flags[@]}" "$tests/audio_regression.cpp" -o "$tmp/audio" -lSDL2
"${CXX:-g++}" "${flags[@]}" "$tests/serial_regression.cpp" obj/sshpty.o obj/strlcpy.o \
    -Wl,--wrap=read,--wrap=write -o "$tmp/serial" -lutil
SDL_AUDIODRIVER=dummy timeout -k 2s 20s "$tmp/audio"
timeout -k 2s 20s "$tmp/serial"
