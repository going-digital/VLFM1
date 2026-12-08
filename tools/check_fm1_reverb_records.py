#!/usr/bin/env python3
"""Compare every reverb record in the original and compact FM-1 assets."""

import argparse
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

PROJECT = Path(__file__).resolve().parent.parent
SOURCE = r'''
#include <stdio.h>
#include "reverb_record.h"
#include "reverb_assets.inc"

int main(void)
{
    if (fwrite(factory_reverb_index, 1, sizeof(factory_reverb_index), stdout) != sizeof(factory_reverb_index))
        return 1;
#ifdef CHECK_COMPACT
    for (unsigned row = 0; row < sizeof(factory_reverb_codes) / sizeof(factory_reverb_codes[0]); ++row) {
        uint8_t record[FMPM_REVERB_RECORD_BYTES];
        fmpm_reverb_expand_record(record, factory_reverb_codes[row], factory_reverb_groups,
                                  sizeof(factory_reverb_groups) / sizeof(factory_reverb_groups[0]),
                                  factory_reverb_fields, factory_reverb_dictionary);
        if (fwrite(record, 1, sizeof(record), stdout) != sizeof(record))
            return 1;
    }
    return 0;
#else
    return fwrite(factory_reverb_records, 1, sizeof(factory_reverb_records), stdout) != sizeof(factory_reverb_records);
#endif
}
'''


def capture(source, executable, staged, compact):
    firmware = PROJECT / "firmware"
    flags = ["-DCHECK_COMPACT"] if compact else []
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-DFMPM_REVERB_PACKED",
                    *flags, "-I", firmware, "-I", staged, source, firmware / "reverb_record.c", "-o", executable],
                   check=True)
    return subprocess.check_output([executable])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="Staged work directory with original reverb captures")
    parser.add_argument("compact", type=Path, help="Staged work directory built with --compact-reverb-records")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="fmpm-verify-reverb-records-") as folder:
        directory = Path(folder)
        source = directory / "check.c"
        source.write_text(SOURCE)
        reference = capture(source, directory / "reference", args.reference, False)
        actual = capture(source, directory / "compact", args.compact, True)
    if reference != actual:
        raise ValueError("The C decoder changed reverb captures or factory indices")
    count, trailing = divmod(len(actual) - 256, 296)
    if count <= 0 or trailing:
        raise ValueError("Unrecognised reverb capture length")
    print(f"C decoder reproduced all {count} reverb captures and all 256 factory indices byte for byte.")


if __name__ == "__main__":
    main()
