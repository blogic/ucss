/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef UCSS_LOG_H
#define UCSS_LOG_H

#include <ucss/types.h>

int vsnprintf(char *buf, size_t len, const char *fmt, va_list ap);
int snprintf(char *buf, size_t len, const char *fmt, ...) __printf(3, 4);

void log_init(bool uart);
void log_write(const char *buf, size_t len);
int log_printf(const char *fmt, ...) __printf(1, 2);

void uart_putc(char c);

#endif
