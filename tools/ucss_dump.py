#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 John Crispin <john@phrozen.org>
#
# Decode a dump of the start of CSS AHB RAM (host 0x08200000), taken on the
# device with:
#   dd if=/dev/mem of=/tmp/ahbram.bin bs=4096 skip=$((0x08200000 / 4096)) count=5

import struct
import sys

LOG_MAGIC = 0x474F4C55
LOG_RING_SIZE = 0x4000
CRASH_MAGIC = 0x48535243
CRASH_KINDS = {1: "undefined instruction", 2: "software interrupt",
               3: "prefetch abort", 4: "data abort"}


def log_print(buf):
    magic, size, head, _ = struct.unpack_from("<IIII", buf, 0)
    if magic != LOG_MAGIC:
        print("log: no ring (magic %08x)" % magic)
        return

    data = buf[16:16 + size]
    if head <= size:
        text = data[:head]
    else:
        pos = head % size
        text = data[pos:] + data[:pos]

    print("log: %u bytes written, ring %u bytes" % (head, size))
    sys.stdout.write(text.decode("ascii", "replace"))


def crash_print(buf):
    fields = struct.unpack_from("<II16IIII", buf, LOG_RING_SIZE)
    if fields[0] != CRASH_MAGIC:
        print("crash: none")
        return

    kind = fields[1]
    regs = fields[2:18]
    cpsr, fsr, far = fields[18:21]
    print("crash: %s pc %08x cpsr %08x fsr %08x far %08x" %
          (CRASH_KINDS.get(kind, "kind %u" % kind), regs[15], cpsr, fsr, far))
    for i in range(0, 16, 4):
        print("  r%-2u %08x %08x %08x %08x" % ((i,) + regs[i:i + 4]))


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: ucss_dump.py <ahbram.bin>")

    buf = open(sys.argv[1], "rb").read()
    if len(buf) < LOG_RING_SIZE + 0x100:
        sys.exit("dump too short: %d bytes" % len(buf))

    log_print(buf)
    crash_print(buf)


if __name__ == "__main__":
    main()
