// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/types.h>

/**
 * __aeabi_idiv0() - libgcc hook for a 32-bit division by zero
 * @ret: value the division would return
 *
 * Raises an undefined instruction, so the crash handler records the fault.
 *
 * Return: never returns.
 */
int __aeabi_idiv0(int ret)
{
	asm volatile(".word 0xe7f000f0");

	return ret;
}

/**
 * __aeabi_ldiv0() - libgcc hook for a 64-bit division by zero
 * @ret: value the division would return
 *
 * Raises an undefined instruction, so the crash handler records the fault.
 *
 * Return: never returns.
 */
long long __aeabi_ldiv0(long long ret)
{
	asm volatile(".word 0xe7f000f0");

	return ret;
}
