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
if [[ ${MACEMU_BENCH_CASE:-} == multi || ${MACEMU_BENCH_CASE:-} == trace ]]; then
    expected=2000000
    if [[ $MACEMU_BENCH_CASE == trace ]]; then expected=4000000; fi
    # One forward edge into the second block, one backedge per round.
    # Interleave controls to reduce bias from changing Pi temperature.
    for mode in verify off single linked linked single off single off linked off linked single linked off single; do
        native=1
        link=0
        case "$mode" in
            verify) link=1; native=verify ;;
            linked) link=1 ;;
            single) link=single ;;
            off) native=0 ;;
        esac
        echo "$bin $mode"
        MACEMU_MULTI_BLOCK=$link MACEMU_ARM64_LEAF=$native timeout -k 2 25 "$bin" \
            --nogui true --screen win/640/480 --config "$tmp/prefs" >"$tmp/run" 2>&1 ||
            { cat "$tmp/run" >&2; exit 1; }
        grep '^FIXED .* errors=0$' "$tmp/run"
        grep '^LINKS ' "$tmp/run"
        if [[ $link == 1 ]]; then
            # A host notification may force a normal dispatch at any edge.
            awk -v n="$expected" '/^LINKS / {ok=($2>=n*0.99 && $2<=n)} END {exit !ok}' "$tmp/run"
        else
            grep -qx 'LINKS 0' "$tmp/run"
        fi
        if [[ $mode == off ]]; then
            grep -q '^FIXED .* native=0 ' "$tmp/run"
        else
            grep -q '^FIXED .* native=[1-9]' "$tmp/run"
        fi
    done
    exit 0
fi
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
