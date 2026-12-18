#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 John Crispin <john@phrozen.org>
#
# Turn the devmem words that ucss_test.sh reads (0x800 bytes of the log ring
# at 0x08200000, then 0x60 bytes of the crash block at 0x08204000) into a
# binary with the AHB RAM layout that ucss_dump.py reads.

import struct
import sys

LOG_WORDS = 0x800 // 4
CRASH_OFFSET = 0x4000


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: ucss_hex2bin.py <in.hex> <out.bin>")

    words = [int(line, 16) for line in open(sys.argv[1]) if line.strip()]
    log, crash = words[:LOG_WORDS], words[LOG_WORDS:]

    buf = bytearray(CRASH_OFFSET + 0x100)
    buf[0:len(log) * 4] = struct.pack("<%dI" % len(log), *log)
    buf[CRASH_OFFSET:CRASH_OFFSET + len(crash) * 4] = \
        struct.pack("<%dI" % len(crash), *crash)

    open(sys.argv[2], "wb").write(buf)


if __name__ == "__main__":
    main()
