#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (C) 2026 Kerem Kilic (Ellic Studio)
# The SDK's tests through sample-preview: the examples' screens as CLAP and VST2, and a companion screen on Plain Test in
# each of the fixture's ways (tests/companion_fixture.cpp). Prints "run ok". Usage: sh tests/run.sh BUILD_DIR
set -u
B=${1:-build}
failed=0
out=$B/test-out
rm -rf "$out"
mkdir -p "$out"

check() { # NAME EXPECTED_EXIT TEXT_THAT_MUST_APPEAR... -- COMMAND...
    name=$1; want=$2; shift 2
    needles=""
    while [ "$1" != "--" ]; do needles="$needles
$1"; shift; done
    shift
    "$@" > "$out/$name.txt" 2>&1
    got=$?
    if [ "$got" != "$want" ]; then echo "FAILED $name: exit $got, not $want"; cat "$out/$name.txt"; failed=1; return; fi
    printf '%s\n' "$needles" | while IFS= read -r n; do
        [ -z "$n" ] && continue
        grep -qF -- "$n" "$out/$name.txt" || { echo "FAILED $name: no \"$n\""; cat "$out/$name.txt"; exit 1; }
    done || failed=1
}

# Screen Example draws its page and strip, in both formats, and names Drive, Tone, Mix for K1-K3.
check clap 0 "screen=own" "controls=0,1,2" "written=6" -- "$B/sample-preview" "$B/screen-example.clap" "$out/clap" wheel:10 plus push k1:64 strip
check vst2 0 "screen=own" "controls=0,1,2" "written=3" -- "$B/sample-preview" "$B/screen-example.so" "$out/vst2" wheel:5 k2:100
for f in 0 4; do [ -s "$out/clap/$f.png" ] || { echo "FAILED clap: no $f.png"; failed=1; }; done

# The host's size: Screen Example lays out at each size within sample_screen.h's limits; sizes outside them are refused.
dims() { od -An -tu1 -j16 -N8 "$1" | awk 'NF {print $3*256+$4 "x" $7*256+$8}'; }
size_check() { # NAME FILE EXPECTED_WxH
    got=$(dims "$2")
    [ "$got" = "$3" ] || { echo "FAILED $1: $2 is $got, not $3"; failed=1; }
}
check size240 0 "written=2" -- "$B/sample-preview" "$B/screen-example.clap" "$out/s240" size:320x240
size_check size240 "$out/s240/1.png" 320x240
check size160 0 "written=2" -- "$B/sample-preview" "$B/screen-example.clap" "$out/s160" size:320x160
size_check size160 "$out/s160/1.png" 320x160
check narrow 0 "written=2" -- "$B/sample-preview" "$B/screen-example.so" "$out/narrow" size:240x200
size_check narrow "$out/narrow/1.png" 240x200
check strip96 0 "written=3" -- "$B/sample-preview" "$B/screen-example.clap" "$out/strip96" strip size:320x96
size_check strip96 "$out/strip96/2.png" 320x96
size_check page218 "$out/clap/0.png" 320x218
size_check strip144 "$out/clap/5.png" 320x144
check toonarrow 1 "error=size 200x160" -- "$B/sample-preview" "$B/screen-example.clap" "$out/x1" size:200x160
check tooshort 1 "error=size 320x80" -- "$B/sample-preview" "$B/screen-example.clap" "$out/x2" strip size:320x80

# The MIDI FX examples draw theirs the same way, in both formats. Octaver and Pulse: two values on K1 and K2, nothing on K3.
for fx in octaver pulse; do
    check "$fx" 0 "screen=own" "controls=0,1,-1" "written=6" -- "$B/sample-preview" "$B/$fx.clap" "$out/$fx" plus wheel:5 push k1:64 strip
    check "$fx-vst2" 0 "screen=own" "controls=0,1,-1" "written=4" -- "$B/sample-preview" "$B/$fx.so" "$out/$fx-vst2" size:240x160 strip size:240x96
    size_check "$fx" "$out/$fx/5.png" 320x144
    size_check "$fx-vst2" "$out/$fx-vst2/3.png" 240x96
done
# Drum Euclid: three values of the lane in hand, three more with SHIFT; Plus and the wheel pick the lane.
check drum_euclid 0 "controls=0,1,2" "controls=3,4,5" "controls=6,7,8" "controls=12,13,14" "written=7" -- "$B/sample-preview" "$B/drum_euclid.clap" "$out/drum_euclid" shift shift plus wheel:1 strip size:320x96
check drum_euclid-vst2 0 "screen=own" "controls=0,1,2" "controls=9,10,11" "written=6" -- "$B/sample-preview" "$B/drum_euclid.so" "$out/drum_euclid-vst2" plus shift size:240x160 strip size:240x96
size_check drum_euclid "$out/drum_euclid/0.png" 320x218
size_check drum_euclid "$out/drum_euclid/5.png" 320x144
size_check drum_euclid "$out/drum_euclid/6.png" 320x96
size_check drum_euclid-vst2 "$out/drum_euclid-vst2/5.png" 240x96

# A plug-in that answers every vendor call, without saying it has a screen, has none.
PLAIN_ANSWERS_ALL=1 check junk 1 "screen=none" -- "$B/sample-preview" "$B/plain-vst2.so" "$out/junk"

# A companion screen on Plain Test: its parameters by index and name.
pkg=$out/package
mkdir -p "$pkg"
cp "$B/companion-fixture.so" "$pkg/screen.so"
{
    printf '{"name": "Test Panel", "sdk": 1, "library": "screen.so", "plugin": {"vst2": "SPpt"}, "params": ['
    i=0
    while [ $i -lt 16 ]; do
        [ $i -gt 0 ] && printf ', '
        printf '{"index": %d, "name": "Param %d"}' $i $((i + 1))
        i=$((i + 1))
    done
    printf ']}\n'
} > "$pkg/screen.json"

SAMPLE_FIXTURE=ok check companion 0 "screen=companion" "controls=13,14,-1" "written=4" -- "$B/sample-preview" "$B/plain-vst2.so" "$out/ok" --companion "$pkg" wheel:1 push plus
SAMPLE_FIXTURE=ok check companionsize 0 "screen=companion" "written=2" -- "$B/sample-preview" "$B/plain-vst2.so" "$out/csize" --companion "$pkg" size:320x240
size_check companionsize "$out/csize/1.png" 320x240
SAMPLE_FIXTURE=edit check edit 0 "edit=1:0.2500" "param=1:0.2500" -- "$B/sample-preview" "$B/plain-vst2.so" "$out/edit" --companion "$pkg" wheel:1 push
for mode in crash exit hang flood garbage badedit; do
    SAMPLE_FIXTURE=$mode check "$mode" 2 "stopped=" -- "$B/sample-preview" "$B/plain-vst2.so" "$out/$mode" --companion "$pkg" wheel:1 push plus
done
SAMPLE_FIXTURE=abi check abi 2 "stopped=it does not run on this host" -- "$B/sample-preview" "$B/plain-vst2.so" "$out/abi" --companion "$pkg"

# A package for another plug-in, or one whose parameter moved, is not used.
sed 's/"Param 3"/"Param X"/' "$pkg/screen.json" > "$out/moved.json"
mkdir -p "$out/moved" && cp "$out/moved.json" "$out/moved/screen.json" && cp "$pkg/screen.so" "$out/moved/"
check moved 1 'error=parameter 2 is "Param 3", not "Param X"' -- "$B/sample-preview" "$B/plain-vst2.so" "$out/moved-out" --companion "$out/moved"

# The helper on its own binary, as a host that does not start itself again uses it.
[ -x "$B/sample-companion-helper" ] || { echo "FAILED: no sample-companion-helper"; failed=1; }

if [ $failed -ne 0 ]; then echo "run failed"; exit 1; fi
echo "run ok"
