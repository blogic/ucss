# ucss

Bare-metal firmware for the CSS, the second ARM926EJ-S core of the DSPG DVF99
(Snom D735, D717). Licence: GPL-2.0-only.

## Build

    make                    # build/ucss-loader
    make UART=1             # also copy the log to UART1, the Linux console
    make CRASH_TEST=1 BUILD=build-crash

The default compiler is the OpenWrt GCC in `../openwrt/staging_dir`. Set
`CROSS=arm-none-eabi-` to use a different one.

## Test on a phone

    tools/ucss_test.sh <phone ip> build/ucss-loader

The script kills `uvoiced` and runs the image from `/tmp`. Then it reads the
log and the crash block with `devmem` and starts the stock `css-loader` again.
It writes nothing to flash.

## Memory layout

| CSS address | Size | Use |
|---|---|---|
| 0x00000000 | 0x44000 | ITCM: vectors, code, load image of `.data` |
| 0x00000380 | 20 | `boot_config`, written by the Linux driver |
| 0x00100000 | 0x20000 | DTCM: `.data`, `.bss`, stacks; enabled at reset |
| 0x08200000 | 0x4000 | log ring: magic `ULOG`, size, head, text |
| 0x08204000 | 0x60 | crash block: magic `CRSH`, kind, r0..r15, cpsr, fsr, far |
| 0x08208000 | 0x4000 | MMU section table |

AHB RAM (0x08200000) has the same address from Linux and from the CSS. The
firmware uses its first 0x10000 bytes only. All of AHB RAM, DDR and the
peripherals are mapped not cached and not buffered.

The hardware reference is the clean-room spec in `../dvf99-specs`.
