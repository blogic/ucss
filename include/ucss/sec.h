/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_SEC_H
#define UCSS_SEC_H

#include <ucss/types.h>

#define SEC_MSG_NUM		64

#define SEC_MSG_VQ		1
#define SEC_MSG_PANIC		40

typedef void (*sec_handler_t)(unsigned int msg, u32 val, void *arg);

void sec_init(void);
int sec_rx_register(unsigned int msg, sec_handler_t handler, void *arg);
void sec_send(unsigned int msg, u32 val);

#endif
