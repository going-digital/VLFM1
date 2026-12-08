#!/usr/bin/env python3
"""Compare the C String Resonator settings with Yamaha's H8 coefficient writers."""

import argparse
import ctypes
import os
from pathlib import Path
from random import Random
import subprocess
from tempfile import TemporaryDirectory

from capture_factory_reverb import capture_class
from check_nrpn import execute
from pack_factory import factory_records


def run(research, directory):
    root = Path(__file__).resolve().parents[1]
    rom = (research / "vl70m_swapped.bin").read_bytes()
    probe = capture_class(research / "analysis")(rom, b"", b"")
    wrapper = directory / "wrapper.c"
    wrapper.write_text(
        '#include "voice_control.h"\n'
        'void configure(struct fmpm_string_resonator *result, const uint8_t *element,\n'
        '               const struct fmpm_envelope_tables *exp, const struct fmpm_modulation_tables *gain,\n'
        '               const struct fmpm_resonator_tables *log)\n'
        '{\n'
        '    const struct fmpm_voice_sources source = {.envelopes = exp, .modulation = gain};\n'
        '    fmpm_string_resonator_config(result, element, &source, log);\n'
        '}\n'
    )
    library = directory / "resonator.so"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-shared", "-fPIC",
                    "-I", root / "firmware", wrapper, *sorted((root / "firmware").glob("*.c")),
                    "-lm", "-o", library], check=True)
    configure = ctypes.CDLL(str(library)).configure
    configure.argtypes = [ctypes.POINTER(ctypes.c_uint16), *([ctypes.c_char_p] * 4)]
    configure.restype = None

    elements = [record[-0x56b:] for record in factory_records(rom) if record[-0x56b + 0x2a0] & 1]
    rng = Random(425)
    varied = []
    for _ in range(400):
        element = bytearray(elements[0])
        element[0x315:0x324] = rng.randbytes(15)
        element[0x315:0x324] = bytes(value & 127 for value in element[0x315:0x324])
        element[0x321] = rng.randint(-16, 16) & 127
        varied.append(bytes(element))
    for count, element in enumerate(elements + varied, 1):
        for index, value in enumerate(element[0x315:0x324], 0x315):
            probe.write(0x204dac + index, value, 1)
        execute(probe, 0x27290, limit=20_000)
        execute(probe, 0x278d4, limit=20_000)
        words = [probe.read(0x20d714 + 2 * i, 2) for i in range(28)]
        expected = words[:4] + words[8:24] + words[26:]
        for offset in (0x322, 0x323):
            address = 0xce98c + element[offset] * 2
            expected.append(int.from_bytes(rom[address:address + 2], "big"))
        actual = (ctypes.c_uint16 * len(expected))()
        configure(actual, element, rom[0xce08c:0xce98c], rom[0xce98c:0xcea8c], rom[0xd0e9e:0xd10a0])
        if list(actual) != expected:
            raise ValueError(f"String Resonator coefficients differ in case {count}: {list(actual)} != {expected}")
    print(f"Yamaha H8 coefficients matched for {len(elements)} factory String voices and {len(varied)} edited settings.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    with TemporaryDirectory(prefix="fmpm-string-") as work:
        run(parser.parse_args().research, Path(work))
