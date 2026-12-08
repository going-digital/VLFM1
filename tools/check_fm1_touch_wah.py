#!/usr/bin/env python3
"""Check SynHarmo's insert and FunkyGtr's Touch Wah system return."""

import argparse
import ctypes
import math
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from check_fm1_delay import phrase, sample_span, stereo_difference
from check_fm1_drive import compare_bank
from check_fm1_reverb import record
from check_reverb_layout import patch_settings
from fm1_touch_wah_assets import load_touch_wah


class Config(ctypes.Structure):
    _fields_ = [("distortion", ctypes.c_uint)]


class State(ctypes.Union):
    _fields_ = [("plain", ctypes.c_float * 9), ("driven", ctypes.c_float * 21)]


def check_kernel(directory, configuration, *, distortion=True):
    source = Path(__file__).resolve().parents[1] / "firmware/touch_wah.c"
    library = directory / "touch_wah.so"
    subprocess.run(["cc", "-std=c11", "-O2", "-shared", "-fPIC", str(source),
                    "-Wall", "-Wextra", "-Werror", "-o", str(library)], check=True)
    process = ctypes.CDLL(str(library)).fmpm_touch_wah_process
    process.restype = None
    config = Config(configuration)
    assert bool(config.distortion) == distortion

    def render(values, block, state):
        mono = (ctypes.c_float * len(values))(*values)
        output = (ctypes.c_float * (2 * len(values)))()
        for start in range(0, len(values), block):
            process(ctypes.byref(state), ctypes.byref(config), min(block, len(values) - start),
                    ctypes.byref(mono, 4 * start), ctypes.byref(output, 8 * start))
        return output

    signal = [scale * math.sin(2 * math.pi * 1200 * i / 44100)
              for scale in (0, .015, .7, .015, 0) for i in range(4410)]
    output = render(signal, 61, State())
    if (bytes(output) != bytes(render(signal, 256, State())) or output[0::2] != output[1::2] or
            not all(map(math.isfinite, output)) or any(output[:8820])):
        raise ValueError("Wah kernel did not preserve block independence, mono or silence")

    def fundamental(hz, envelope, harmonic=1):
        sine = [math.sin(2 * math.pi * hz * i / 44100) for i in range(882)]
        values = render([envelope * value for value in sine] * 10, 61, State())[0::2][-882:]
        return abs(sum(value * complex(math.cos(phase), math.sin(phase))
                       for i, value in enumerate(values)
                       for phase in [2 * math.pi * hz * harmonic * i / 44100])) / (441 * envelope)

    if distortion:
        probes = ((700, .015625, .4, .6, 0, .015),
                  (1400, .025, .40, .45, 0, .0008),
                  (700, .0625, .16, .23, .5, .8),
                  (1400, .9, .016, .022, .36, .45))
    else:
        # Quiet, resonant and fully-open probes from the isolated MU2000 sweep.
        probes = ((700, .015625, .24, .26, 0, .01),
                  (1400, .025, .27, .30, 0, .01),
                  (700, .0625, .25, .29, 0, .01),
                  (1400, .9, .20, .21, 0, .01))

    for hz, peak, low, high, min_harmonic, max_harmonic in probes:
        gain = fundamental(hz, peak)
        harmonic = fundamental(hz, peak, 3) / gain
        if not (low < gain < high and min_harmonic <= harmonic < max_harmonic):
            raise ValueError(f"Unexpected Wah response at {hz} Hz, peak {peak}: {gain=}, {harmonic=}")
    print(f"Verified {'the distorted response' if distortion else 'the plain Wah sweep'}, "
          "silence and block independence.")


def check_routes(reference, candidate, directory, *, system_return=False):
    def play(host, program, *, reverb=0, chorus=0, send=0, pan=64, panic=False):
        send_controls = f"midi TRS B0 5B {reverb:02X}\nmidi TRS B0 5D {chorus:02X}\n"
        end = "wait 480"
        script = phrase(program, send, end).replace("wav wind.wav",
            send_controls + f"midi TRS B0 0A {pan:02X}\nwait 20\nwav wind.wav")
        if panic:
            script = script.replace("midi TRS 80 3C 00", "midi TRS B0 78 00")
        return record(host, directory, "touch-wah", script)

    direct = play(candidate, 93)
    active = sample_span(direct, 75, 215)
    if max(abs(left) for left, _ in active) <= 5 or stereo_difference(active):
        raise ValueError("SynHarmo's centered insert did not produce audio")
    for pan, muted in ((1, 1), (127, 0)):
        panned = sample_span(play(candidate, 93, pan=pan), 75, 215)
        if any(frame[muted] for frame in panned) or not any(frame[1 - muted] for frame in panned):
            raise ValueError("SynHarmo's mixed insert failed to follow hard part pan")
    for wet in ({"reverb": 127}, {"chorus": 127}):
        capture = play(candidate, 93, **wet)
        if capture == direct or not stereo_difference(sample_span(capture, 75, 320)):
            raise ValueError(f"SynHarmo's post-insert send did not produce a stereo return: {wet}")
    if play(candidate, 93, send=127) != direct:
        raise ValueError("CC94 changed SynHarmo's part insert")
    panic = play(candidate, 93, chorus=127, reverb=127, panic=True)
    if any(left or right for left, right in sample_span(panic, 250, 650)):
        raise ValueError("SynHarmo produced audio after All Sound Off")
    print("Verified SynHarmo's pan, CC91/CC93, CC94 independence and All Sound Off.")

    if not system_return:
        for send in (0, 1, 64, 125, 127):
            if play(candidate, 78, send=send) != play(reference, 78, send=send):
                raise ValueError("FunkyGtr replay changed during the CC94 sweep")
        return

    def funky(host=candidate, **controls):
        return play(host, 78, **controls)

    dry = funky()
    if dry != funky(reference):
        raise ValueError("FunkyGtr's post-Overdrive dry audio changed with CC94 zero")
    captures = {value: funky(send=value) for value in (1, 64, 125, 127)}
    if captures[125] != captures[127]:
        raise ValueError("FunkyGtr's last two equal H8 send codes rendered differently")

    def return_peak(capture):
        return max(abs(wet - clean) for wet_frame, clean_frame in zip(capture[1], dry[1])
                   for wet, clean in zip(wet_frame, clean_frame))

    if not 0 < return_peak(captures[1]) < return_peak(captures[64]) < return_peak(captures[125]):
        raise ValueError("FunkyGtr's return did not increase with CC94")
    left = funky(send=127, pan=1)
    right = funky(send=127, pan=127)
    for pan, muted in ((1, 1), (127, 0)):
        without_send = funky(pan=pan)
        if any(frame[muted] for frame in without_send[1]):
            raise ValueError("FunkyGtr's dry bus did not follow part pan")
    if [frame[1] for frame in left[1]] != [frame[0] for frame in right[1]]:
        raise ValueError("FunkyGtr's isolated return followed part pan")
    if max(abs(frame[1]) for frame in left[1]) <= 5:
        raise ValueError("FunkyGtr's return was silent on the side with muted dry")
    for settings in ({"reverb": 127}, {"chorus": 127}):
        with_send, without_send = funky(send=127, **settings), funky(**settings)
        # Each wet-minus-dry pair can contribute a PCM unit of rounding error.
        for wet, dry_bus, wet_control, dry_control in zip(captures[127][1], dry[1], with_send[1], without_send[1]):
            if any(abs((d - c) - (b - a)) > 2 for a, b, c, d in zip(dry_bus, wet, dry_control, wet_control)):
                raise ValueError(f"FunkyGtr's Wah fed another effect bus: {settings}")
    panic = funky(send=127, panic=True)
    if any(left or right for left, right in sample_span(panic, 250, 650)):
        raise ValueError("FunkyGtr produced audio after All Sound Off")
    print("Verified FunkyGtr's CC94 sweep, centered return, independent sends and All Sound Off.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("research", type=Path)
    parser.add_argument("--system-return", action="store_true",
                        help="Verify FunkyGtr's system return as well as SynHarmo's insert")
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    records, profiles = load_touch_wah(list(patch_settings(rom)), rom, args.research, system=args.system_return)
    with TemporaryDirectory(prefix="fmpm-touch-wah-") as name:
        directory = Path(name)
        check_kernel(directory, profiles[0])
        if args.system_return:
            check_kernel(directory, profiles[1], distortion=False)
        reference, candidate = args.reference.resolve(), args.candidate.resolve()
        check_routes(reference, candidate, directory, system_return=args.system_return)
        compare_bank(reference, candidate, directory, {divmod(index, 128) for index in records})


if __name__ == "__main__":
    main()
