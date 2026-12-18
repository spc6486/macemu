#!/usr/bin/env bash
# Run from a graphical Linux session. Pass a dedicated benchmark binary
# and a matching ROM. Never pass a normal emulator or attach a guest disk.
set -euo pipefail
if [[ $# != 2 || ! -x "$1" || ! -f "$2" ]]; then
    echo "Usage: $0 fixed-work-binary ROM" >&2
    exit 2
fi
bin=$(realpath "$1")
rom=$(realpath "$2")
if [[ $rom == *$'\n'* || $rom == *$'\r'* ]] ||
   ! grep -aFq MACEMU_BENCH_EMPTY "$bin"; then
    echo "Expected a dedicated MACEMU_FIXED_WORK build and a ROM path" >&2
    exit 2
fi
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export XAUTHORITY="${XAUTHORITY:-$HOME/.Xauthority}"
export HOME=$tmp XDG_CONFIG_HOME=$tmp/.config MACEMU_BENCH_EMPTY=1 SDL_AUDIODRIVER=dummy
mkdir -p "$XDG_CONFIG_HOME"
printf 'rom %s\nramsize 67108864\nnocdrom true\nfloppy /dev/null\n' "$rom" >"$tmp/prefs"
test_mode=${MACEMU_BENCH_MODE:-1}
case "$test_mode" in
    1|adaptive) ;;
    *) echo "Select 1 or adaptive" >&2; exit 2 ;;
esac
for mode in verify 0 "$test_mode" "$test_mode" 0 0 "$test_mode" "$test_mode" 0 0 "$test_mode"; do
    echo "$bin $mode"
    selected=$mode
    if [[ ${MACEMU_BENCH_CASE:-} == *raster && $mode == 1 ]]; then selected=transfers; fi
    MACEMU_ARM64_LEAF="$selected" timeout -k 2 18 "$bin" --nogui true --screen win/640/480 --config "$tmp/prefs" >"$tmp/run" 2>&1 ||
        { cat "$tmp/run" >&2; exit 1; }
    grep '^FIXED .* errors=0$' "$tmp/run"
    if [[ $mode != 0 ]]; then
        grep -q '^FIXED .* native=[1-9]' "$tmp/run"
    fi
done
