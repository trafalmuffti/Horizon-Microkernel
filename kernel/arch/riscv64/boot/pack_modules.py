#!/usr/bin/env python3
"""Pack Horizon boot modules into a HZMD archive for the RISC-V port.

Usage:
    pack_modules.py OUT.hzmod FILE CMDLINE [FILE CMDLINE ...]

Each module image is stored page-aligned; its cmdline is what the
process directory will pass to it (conventionally starting with the
program name, e.g. "ping 10.0.2.2"). See hzmod.h for the format.
"""

import struct
import sys

MAGIC = 0x444D5A48  # "HZMD"
ENTRY = struct.Struct("<II128s")


def main(argv):
    if len(argv) < 4 or len(argv) % 2 != 0:
        sys.exit(__doc__)
    out_path = argv[1]
    pairs = [(argv[i], argv[i + 1]) for i in range(2, len(argv), 2)]

    header_size = 8 + ENTRY.size * len(pairs)
    offset = (header_size + 0xFFF) & ~0xFFF

    entries = []
    blobs = []
    for path, cmdline in pairs:
        with open(path, "rb") as f:
            data = f.read()
        entries.append(ENTRY.pack(offset, len(data),
                                  cmdline.encode()[:127]))
        blobs.append(data)
        offset += (len(data) + 0xFFF) & ~0xFFF

    with open(out_path, "wb") as out:
        out.write(struct.pack("<II", MAGIC, len(pairs)))
        for e in entries:
            out.write(e)
        for e, data in zip(entries, blobs):
            off, _, _ = ENTRY.unpack(e)
            out.seek(off)
            out.write(data)
    print(f"packed {len(pairs)} module(s) into {out_path}")


if __name__ == "__main__":
    main(sys.argv)
