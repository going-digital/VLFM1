#!/usr/bin/env python3
"""Exercise Custom stereo EQ and live effect buses through the FM-1 panel simulator."""

import argparse
import json
from pathlib import Path

from check_custom_voice import BLOCK_SIZES, bulk_frame
from check_fm1_reverb import record
from pack_factory import factory_records, preset_tables


def custom_frames(rom):
    records = list(factory_records(rom))
    offsets = preset_tables(rom)[202:300]
    names = {item[:8].decode().strip(): index for index, item in enumerate(records)}

    def voice(name, **edits):
        data = bytearray(records[names[name]])
        for offset, value in edits.items():
            data[65 + offsets.index(int(offset[1:]))] = value
        return data

    size = BLOCK_SIZES[0x30]
    voices = (voice("AtackSyn"), voice("AtackSyn", e68=0), voice("AtackSyn", e67=1, e68=0),
              voice("WackSax"), voice("Thin Gtr"), voice("FunkyGtr"))
    return [(bulk_frame(0x30, slot, data[:size]), bulk_frame(0x31, slot, data[size:]))
            for slot, data in enumerate(voices)]


def cc(number, value):
    return f"midi TRS B0 {number:02X} {value:02X}"


def edit(address, *values):
    return "sysex " + bytes((0xf0, 0x43, 0x10, 0x57, 2, 1, address, *values, 0xf7)).hex()


def verify(simulator, folder, frames):
    imports = [f"sysex {frame.hex()}" for pair in frames for frame in pair]
    init = ["wait 30", *imports, "wait 100", "expect custom_slots 63", "reboot", "wait 80",
            "expect custom_slots 63", cc(0, 33), cc(32, 2)]

    def play(name, slot, *, rev=0, chorus=0, variation=0, pan=64, initial=(), updates=()):
        lines = [*init, f"midi TRS C0 {slot:02X} 00", "wait 40", "expect bank 2",
                 f"expect program {slot}", cc(2, 110), cc(10, pan), cc(91, rev), cc(93, chorus),
                 cc(94, variation), *initial, "wait 40", "wav wind.wav",
                 "midi TRS 90 3C 60", "wait 400", *updates, "midi TRS 80 3C 00",
                 "wait 300", "wavstop", "expect engine_failed 0"]
        directory = folder / name
        directory.mkdir(exist_ok=True)
        return record(simulator, directory, name, "\n".join(lines) + "\n")

    disabled = play("disabled", 0)
    enabled = play("insert", 1)
    assert disabled != enabled and any(left for left, _ in enabled[1])
    assert enabled == play("insert-from-edit", 0, initial=(edit(0x5b, 0),))
    assert disabled == play("insert-unassigned", 1, initial=(edit(0x5b, 127),))
    assert enabled == play("insert-cc94-independent", 1, variation=127)
    assert enabled != play("insert-low-gain", 1, initial=(edit(0x44, 0, 52),))
    assert enabled != play("insert-mid-gain", 1, initial=(edit(0x71, 76),))
    assert enabled != play("insert-high-gain", 1, initial=(edit(0x48, 0, 52),))
    disabled_right = play("insert-right", 1, pan=127)
    assert not any(left for left, _ in disabled_right[1])
    assert any(left for left, _ in play("insert-right-chorus", 1, pan=127, chorus=127)[1])
    assert any(left for left, _ in play("insert-right-reverb", 1, pan=127, rev=127)[1])

    assert play("system-zero", 2) == disabled
    assert play("system-wet", 2, variation=127) != disabled
    route = play("system-chorus-only", 2, variation=127, pan=1,
                 initial=(edit(0x56, 0), edit(0x59, 127)))
    assert not any(right for _, right in play("system-chorus-off", 2, variation=127, pan=1,
                                            initial=(edit(0x56, 0), edit(0x59, 0)))[1])
    assert any(right for _, right in route[1])
    for name, slot, part_sends, mixer_edits, cross in (
            ("variation-to-reverb", 3, {"variation": 127}, (edit(0x56, 0), edit(0x59, 0)), 0x58),
            ("chorus-to-reverb", 1, {"chorus": 127}, (edit(0x2c, 0),), 0x2e)):
        inactive = play(name + "-off", slot, pan=1, initial=(*mixer_edits, edit(cross, 0)), **part_sends)
        active = play(name + "-on", slot, pan=1, initial=(*mixer_edits, edit(cross, 127)), **part_sends)
        if name == "chorus-to-reverb":
            # A hard-left insert can feed the left Chorus input as a stereo pair.
            muted = play(name + "-return-off", slot, pan=1, initial=(*mixer_edits, edit(cross, 127),
                                                                   edit(0x0c, 0)), **part_sends)
            assert muted == inactive
        assert not any(right for _, right in inactive[1])
        assert any(right for _, right in active[1])

    rate, live = play("room3-live", 3, pan=1, variation=127, initial=(edit(0x59, 0),),
                      updates=(edit(0x59, 127), "wait 420", cc(94, 0), "wait 145",
                               edit(0x59, 0), "wait 90", edit(0x59, 127), "wait 440"))
    def peak(lo, hi, channel):
        return max(abs(frame[channel]) for frame in live[lo * rate // 1000:hi * rate // 1000])

    # The restored send can expose Room 3's existing tail while CC94 stays closed.
    peaks = [peak(lo, hi, 1) for lo, hi in ((270, 390), (570, 780), (1220, 1330))]
    assert peaks[0] == 0 < peaks[1] and 0 < peaks[2] < peaks[1], peaks
    for slot, name in ((4, "compressor"), (5, "touch-wah")):
        assert play(name + "-off", slot) != play(name + "-wet", slot, variation=127)

    return dict(custom_stereo_eq_insert=True, custom_stereo_eq_system=True, stereo_eq_live_bands=3,
                cc91_and_cc93_after_stereo_insert=True, stereo_insert_independent_of_cc94=True,
                room3_live_send_tail_pcm_peaks=peaks, chorus_and_variation_to_reverb=True,
                post_mono_compressor_and_touch_wah=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    parser.add_argument("simulator", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    args.output.mkdir(parents=True, exist_ok=True)
    frames = custom_frames(rom)
    # fm1-live sends these USB MIDI messages with --shot --usb and FM1_USB_SEND=@FILE.
    event_time = 1100
    usb = []
    for pair in frames:
        for frame in pair:
            usb.append(f"{event_time}:{frame.hex()}")
            event_time += 650
    (args.output / "usb-import.txt").write_text(";\n".join(usb) + "\n")
    result = verify(args.simulator.resolve(), args.output.resolve(), frames)
    (args.output / "routes.json").write_text(json.dumps(result, indent=2) + "\n")
    print(result)


if __name__ == "__main__":
    main()
