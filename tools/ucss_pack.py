#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 John Crispin <john@phrozen.org>

import struct
import sys

CSS_MAGIC = 0xDADADADA
IMG_VERSION = 0x0100
ABI_VERSION = 0x0206
ITCM_DEST = 0x08000000
ITCM_SIZE = 0x44000
AHBRAM_DEST = 0x08200000
DRAM_RSIZE = 0x1000


def part(size, rsize, dest, body):
    return struct.pack("<III16s", size, rsize, dest, b"\0" * 16) + body


def main():
    if len(sys.argv) != 4:
        sys.exit("usage: ucss_pack.py <itcm.bin> <boot_config offset> <out>")

    itcm = open(sys.argv[1], "rb").read()
    boot_config = int(sys.argv[2], 0)

    if len(itcm) > ITCM_SIZE:
        sys.exit("ITCM image is %d bytes, limit %d" % (len(itcm), ITCM_SIZE))

    hdr = struct.pack("<IIIIIHH52s",
                      CSS_MAGIC, 3, 0, boot_config, 0,
                      ABI_VERSION, IMG_VERSION, b"ucss")

    img = hdr
    img += part(len(itcm), 0, ITCM_DEST, itcm)
    img += part(0, 0, AHBRAM_DEST, b"")
    img += part(0, DRAM_RSIZE, 0, b"")

    open(sys.argv[3], "wb").write(img)
    print("wrote %s: %d bytes, ITCM part %d bytes" %
          (sys.argv[3], len(img), len(itcm)))


if __name__ == "__main__":
    main()
