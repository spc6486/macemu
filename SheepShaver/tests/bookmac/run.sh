#!/usr/bin/env bash
# Run after building SheepShaver on Linux with SDL2.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
cd "$here/../../src/Unix"
if [[ ! -f config.h || ! -f obj/sshpty.o ]]; then
    echo "Build SheepShaver first (see BOOKMAC.md)." >&2
    exit 1
fi
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
"${CXX:-g++}" -std=c++11 -O2 "$here/../../../BasiliskII/tests/bookmac/framebuffer.cpp" -o "$tmp/framebuffer"
"$tmp/framebuffer"
"${CXX:-g++}" -std=c++11 -O2 "$here/packed_display.cpp" -o "$tmp/packed-display"
"$tmp/packed-display"
"${CXX:-g++}" -std=c++11 -O2 "$here/../../../BasiliskII/tests/bookmac/tick_wait.cpp" -o "$tmp/tick-wait"
"$tmp/tick-wait"
if [[ $(uname -m) == aarch64 ]]; then
    "${CXX:-g++}" -std=c++11 -O2 "$here/../../../BasiliskII/tests/bookmac/arm64_leaf.cpp" -o "$tmp/leaf"
    timeout 20s "$tmp/leaf"
    "${CXX:-g++}" -std=c++11 -O2 "$here/../../../BasiliskII/tests/bookmac/blocks.cpp" -o "$tmp/blocks"
    timeout 20s "$tmp/blocks"
fi
"${CXX:-g++}" -std=c++11 -O2 -I../kpx_cpu/include -I../kpx_cpu/src "$here/cache_range.cpp" -o "$tmp/cache"
"$tmp/cache"
"${CXX:-g++}" -std=c++11 -O2 "$here/native_return.cpp" -o "$tmp/native-return"
"$tmp/native-return"
read -ra sdl_flags <<< "$(sdl2-config --cflags)"
flags=(-DHAVE_CONFIG_H -DMEM_BULK -I../kpx_cpu/include -I../kpx_cpu/src
       -I../include -I. -I../CrossPlatform -I../slirp -I../SDL -I..
       "${sdl_flags[@]}" -O2 -ffunction-sections -fdata-sections -Wl,--gc-sections -pthread)
presentation="$here/../../../BasiliskII/tests/bookmac/presentation.cpp"
"${CXX:-g++}" "${flags[@]}" "$presentation" -o "$tmp/presentation" -lSDL2
timeout -k 2s 20s "$tmp/presentation"
"${CXX:-g++}" "${flags[@]}" -DBOOKMAC_VBL_SCAN "$presentation" -o "$tmp/presentation-bookmac" -lSDL2
timeout -k 2s 20s "$tmp/presentation-bookmac"
if [[ $(uname -m) == aarch64 ]]; then
    "${CXX:-g++}" "${flags[@]}" "$here/irq_flags.cpp" -o "$tmp/irq"
    timeout -k 2s 20s "$tmp/irq"
fi
"${CXX:-g++}" "${flags[@]}" "$here/timer_regression.cpp" -o "$tmp/timer"
timeout -k 2s 20s "$tmp/timer"
"${CXX:-g++}" "${flags[@]}" "$here/audio_regression.cpp" -o "$tmp/audio" -lSDL2
"${CXX:-g++}" "${flags[@]}" "$here/serial_regression.cpp" obj/sshpty.o \
    -Wl,--wrap=read,--wrap=write -o "$tmp/serial" -lutil
SDL_AUDIODRIVER=dummy timeout -k 2s 20s "$tmp/audio"
timeout -k 2s 20s "$tmp/serial"

"${CXX:-g++}" -std=c++11 -O2 "$here/twi.cpp" -o "$tmp/twi"
"$tmp/twi"
