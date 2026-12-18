# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2026 John Crispin <john@phrozen.org>

TOOLCHAIN	?= $(lastword $(wildcard ../openwrt/staging_dir/toolchain-arm_arm926ej-s_gcc-*_musl_eabi))
STAGING_DIR	?= $(abspath $(TOOLCHAIN)/..)
CROSS		?= $(TOOLCHAIN)/bin/arm-openwrt-linux-
export STAGING_DIR

CC		:= $(CROSS)gcc
OBJCOPY		:= $(CROSS)objcopy
OBJDUMP		:= $(CROSS)objdump
SIZE		:= $(CROSS)size

UART		?= 0
CRASH_TEST	?= 0
AEC_TAP		?= 0
VERSION		:= $(shell git describe --always --dirty 2>/dev/null || echo unknown)

BUILD		:= build
BOOT_CONFIG	:= 0x380

SRCS		:= src/start.S src/main.c src/board.c src/log.c src/fmt.c \
		   src/string.c src/crash.c src/irq.c src/event.c src/mmu.c \
		   src/divzero.c src/sec.c src/time.c src/rsc.c src/rpmsg.c \
		   src/ctrl.c src/pcm.c src/rate.c src/dclass.c src/aec.c \
		   src/aec_post.c src/drc.c src/dtmf.c src/eq.c src/tone.c src/g711.c src/g722.c src/jbuf.c src/plc.c src/rtcp.c src/tdm.c src/tsm.c src/voice.c \
		   src/version.c
OBJS		:= $(patsubst src/%,$(BUILD)/%.o,$(SRCS))

ARCHFLAGS	:= -marm -march=armv5te -mtune=arm926ej-s -mfloat-abi=soft
CFLAGS		:= $(ARCHFLAGS) -std=gnu11 -Os -g -Wall -Wextra \
		   -ffreestanding -fno-common -fno-pie -fno-stack-protector \
		   -fno-asynchronous-unwind-tables -ffunction-sections \
		   -fdata-sections -Iinclude \
		   -DUCSS_UART=$(UART) \
		   -DUCSS_CRASH_TEST=$(CRASH_TEST) \
		   -DUCSS_AEC_TAP=$(AEC_TAP)
ASFLAGS		:= $(ARCHFLAGS) -g -Iinclude -D__ASSEMBLY__
LDFLAGS		:= $(ARCHFLAGS) -nostdlib -static -no-pie -T link.ld \
		   -Wl,--gc-sections -Wl,--build-id=none \
		   -Wl,--no-warn-rwx-segments \
		   -Wl,-Map,$(BUILD)/ucss.map

all: $(BUILD)/ucss-loader

$(BUILD)/%.S.o: src/%.S | $(BUILD)
	$(CC) $(ASFLAGS) -c -o $@ $<

$(BUILD)/%.c.o: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -MMD -c -o $@ $<

$(BUILD)/aec.c.o $(BUILD)/aec_post.c.o $(BUILD)/drc.c.o $(BUILD)/dtmf.c.o $(BUILD)/eq.c.o \
$(BUILD)/g711.c.o $(BUILD)/g722.c.o $(BUILD)/plc.c.o $(BUILD)/rate.c.o $(BUILD)/tsm.c.o: CFLAGS += -O2

$(BUILD)/string.c.o: CFLAGS += -fno-tree-loop-distribute-patterns \
			       -fno-strict-aliasing

$(BUILD)/version.c.o: CFLAGS += -DUCSS_VERSION='"$(VERSION)"'
$(BUILD)/version.c.o: FORCE

$(BUILD)/ucss.elf: $(OBJS) link.ld
	$(CC) $(LDFLAGS) -o $@ $(OBJS) -lgcc
	$(SIZE) $@

$(BUILD)/ucss-itcm.bin: $(BUILD)/ucss.elf
	$(OBJCOPY) -O binary -j .text -j .data $< $@

$(BUILD)/ucss-loader: $(BUILD)/ucss-itcm.bin tools/ucss_pack.py
	python3 -I tools/ucss_pack.py $< $(BOOT_CONFIG) $@

$(BUILD):
	mkdir -p $@

disasm: $(BUILD)/ucss.elf
	$(OBJDUMP) -d $<

clean:
	rm -rf $(BUILD)

-include $(OBJS:.o=.d)

FORCE:

.PHONY: all disasm clean FORCE
