// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/string.h>

#define WORD_MASK		(sizeof(u32) - 1)
#define WORD_REPEAT		0x01010101u

void *memset(void *dst, int c, size_t len)
{
	u32 word = (u8)c * WORD_REPEAT;
	u8 *d = dst;

	for (; len && ((uintptr_t)d & WORD_MASK); len--)
		*d++ = (u8)c;
	for (; len >= sizeof(u32); len -= sizeof(u32), d += sizeof(u32))
		*(u32 *)(void *)d = word;
	while (len--)
		*d++ = (u8)c;

	return dst;
}

void *memcpy(void *dst, const void *src, size_t len)
{
	const u8 *s = src;
	u8 *d = dst;

	if (!(((uintptr_t)d | (uintptr_t)s) & WORD_MASK))
		for (; len >= sizeof(u32); len -= sizeof(u32)) {
			*(u32 *)(void *)d = *(const u32 *)(const void *)s;
			d += sizeof(u32);
			s += sizeof(u32);
		}
	while (len--)
		*d++ = *s++;

	return dst;
}

void *memmove(void *dst, const void *src, size_t len)
{
	const u8 *s = src;
	u8 *d = dst;

	if (d <= s)
		return memcpy(dst, src, len);

	while (len--)
		d[len] = s[len];

	return dst;
}

int memcmp(const void *a, const void *b, size_t len)
{
	const u8 *pa = a, *pb = b;

	for (; len; len--, pa++, pb++)
		if (*pa != *pb)
			return *pa - *pb;

	return 0;
}

size_t strlen(const char *s)
{
	const char *p = s;

	while (*p)
		p++;

	return p - s;
}
