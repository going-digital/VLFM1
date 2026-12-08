#!/bin/sh
# Build the full effects configuration with onboard demo playback.
set -eu

if [ "$#" -lt 4 ]; then
    echo "Usage: $0 FM1_BASE VL70M_RESEARCH MEG_ORACLE SDK [--host]" >&2
    exit 2
fi
base=$1
research=$2
oracle=$3
sdk=$4
shift 4

cd "$(dirname "$0")/.."
exec python3 tools/build_fm1.py "$base" "$research" \
    --sdk "$sdk" \
    --experimental-compensated --demo-playback \
    --reverb-bank build/reverb/factory_reverb.bin --packed-reverb --compact-reverb-records \
    --eq-bank build/effects/factory_inserts.json \
    --delay-bank build/effects/factory_delay_lr.json \
    --experimental-delay-lcr-bank build/effects/factory_delay_lcr.json \
    --experimental-cross-delay-bank build/effects/factory_echo_cross.json \
    --experimental-echo-bank build/effects/factory_echo_cross.json \
    --experimental-software-drive --experimental-software-amp \
    --experimental-modulation-engine "$oracle" --experimental-custom-effects \
    --experimental-symphonic --experimental-variation-symphonic \
    --experimental-early-ref1 --experimental-early-ref2 --experimental-gate-reverb \
    --experimental-reverse-gate --experimental-room3 \
    --experimental-pitch-change --experimental-aural-exciter --experimental-compressor \
    --experimental-compressor-system --experimental-rotary-speaker \
    --experimental-touch-wah --experimental-touch-wah-system --experimental-tremolo "$@"
