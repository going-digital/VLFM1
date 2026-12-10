#!/bin/sh
set -eu

if [ "${1:-}" = "--check-c-dsp" ] && [ "$#" -eq 2 ]; then
    mode=dsp
    research_path=$2
elif [ "${1:-}" = "--check-c-presets" ] && [ "$#" -eq 4 ]; then
    mode=presets
    research_path=$2
    bank_path=$3
    tables_path=$4
elif [ "$#" -eq 2 ]; then
    mode=render
    research_path=$1
    output_path=$2
else
    echo "Usage: $0 /path/to/VL70m-reverse output.wav" >&2
    echo "       $0 --check-c-presets /path/to/VL70m-reverse factory.bin preset_tables.bin" >&2
    echo "       $0 --check-c-dsp /path/to/VL70m-reverse" >&2
    exit 2
fi

project=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
research=$(CDPATH='' cd -- "$research_path" && pwd)
engine="$research/analysis/standalone/vl_zig"
rom="$research/vl70m_swapped.bin"
zig_bin=${ZIG:-zig}

# Stage source-relative imports without copying the upstream research tree.
stage=$(mktemp -d)
trap 'rm -rf -- "$stage"' EXIT
trap 'exit 1' HUP INT TERM
for source in "$engine"/*.zig; do
    if [ "${source##*/}" = pitch_envelope.zig ]; then
        # The H8 takes the polarity from the peak curve, even when the initial
        # level has the opposite sign. Correct older research snapshots in staging.
        sed 's/const inverted = values\[1\] < 0;/const inverted = values[3] < 0;/' "$source" > "$stage/pitch_envelope.zig"
        continue
    fi
    if [ "${source##*/}" != preset.zig ] || [ "$mode" != render ] || [ -z "${PACKED_BANK:-}" ]; then
        ln -s "$source" "$stage/"
    fi
done
ln -s "$engine"/synthesis_data.bin "$engine"/post_data.bin "$engine/effects" "$stage/"
cp "$project"/src/*.zig "$stage/"

set -- -OReleaseSafe --cache-dir "$stage/cache" --global-cache-dir "$stage/global-cache"
if [ "$mode" = render ] && [ -n "${PACKED_BANK:-}" ]; then
    cp "$PACKED_BANK" "$stage/factory.bin"
    python3 "$project/tools/stage_packed_preset.py" "$engine/preset.zig" "$stage/preset.zig"
    set -- "$@" "$project/firmware/patch_bank.c"
fi
# Zig 0.15.2 needs explicit SDK discovery on recent macOS.
if [ "$(uname -s)" = Darwin ]; then
    target=aarch64
    if [ "$(uname -m)" = x86_64 ]; then target=x86_64; fi
    set -- "$@" -target "$target-macos.15.0" -lc -L"$(xcrun --show-sdk-path)/usr/lib"
fi
if [ "$mode" = presets ]; then
    cp "$tables_path" "$stage/preset_tables.bin"
    "$zig_bin" build-exe "$stage/preset_check.zig" "$@" -lc -I"$project/firmware" \
        "$project/firmware/preset.c" "$project/firmware/patch_bank.c" \
        "$project/firmware/performance.c" "$project/firmware/internal_voice.c" "$project/firmware/envelope.c" \
        "$project/firmware/control_math.c" "$project/firmware/pitch.c" \
        "$project/firmware/modulation.c" "$project/firmware/voice_control.c" \
        "$project/firmware/voice_motion.c" -femit-bin="$stage/fmpm-presets"
    "$stage/fmpm-presets" "$rom" "$bank_path"
    exit
fi
if [ "$mode" = dsp ]; then
    "$zig_bin" build-exe "$stage/dsp_check.zig" "$@" -lc -I"$project/firmware" \
        "$project/firmware/dsp.c" "$project/firmware/coefficients.c" \
        "$project/firmware/envelope.c" "$project/firmware/preset.c" -lm -femit-bin="$stage/fmpm-dsp"
    "$stage/fmpm-dsp" "$rom"
    exit
fi
"$zig_bin" build-exe "$stage/smoke.zig" "$@" -femit-bin="$stage/fmpm-smoke"
"$stage/fmpm-smoke" "$rom" "$output_path"
