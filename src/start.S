/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#include <ucss/arm.h>
#include <ucss/board.h>

#define STACK_SVC_SIZE		0x2000
#define STACK_IRQ_SIZE		0x800
#define STACK_FIQ_SIZE		0x400
#define STACK_ABT_SIZE		0x400
#define STACK_UND_SIZE		0x400

	.arm
	.syntax	unified

	.section .vectors, "ax"
	.global	_start
_start:
	ldr	pc, vector_reset
	ldr	pc, vector_undef
	ldr	pc, vector_swi
	ldr	pc, vector_pabt
	ldr	pc, vector_dabt
	b	.
	ldr	pc, vector_irq
	ldr	pc, vector_fiq

vector_reset:	.word	reset_entry
vector_undef:	.word	undef_entry
vector_swi:	.word	swi_entry
vector_pabt:	.word	pabt_entry
vector_dabt:	.word	dabt_entry
vector_irq:	.word	irq_entry
vector_fiq:	.word	fiq_entry

	.macro	stack_set mode, top
	msr	cpsr_c, #(\mode | ARM_PSR_I | ARM_PSR_F)
	ldr	sp, =\top
	.endm

	.macro	crash_entry name, kind
	.type	\name, %function
\name:
	stmfd	sp!, {r0-r12, lr}
	mov	r0, #\kind
	mov	r1, sp
	mrs	r2, spsr
	b	crash_enter
	.endm

	.text
	.type	reset_entry, %function
reset_entry:
	ldr	r0, =CP15_CTRL_RESET
	mcr	p15, 0, r0, c1, c0, 0
	mov	r0, #0
	mcr	p15, 0, r0, c7, c7, 0
	mcr	p15, 0, r0, c8, c7, 0
	ldr	r0, =BOARD_DTCM_REGION
	mcr	p15, 0, r0, c9, c1, 0

	stack_set ARM_MODE_FIQ, stack_fiq_top
	stack_set ARM_MODE_IRQ, stack_irq_top
	stack_set ARM_MODE_ABT, stack_abt_top
	stack_set ARM_MODE_UND, stack_und_top
	stack_set ARM_MODE_SVC, stack_svc_top

	ldr	r0, =__data_start
	ldr	r1, =__data_end
	ldr	r2, =__data_load
1:	cmp	r0, r1
	ldrlo	r3, [r2], #4
	strlo	r3, [r0], #4
	blo	1b

	ldr	r0, =__bss_start
	ldr	r1, =__bss_end
	mov	r2, #0
2:	cmp	r0, r1
	strlo	r2, [r0], #4
	blo	2b

	bl	main
	b	.

	.type	irq_entry, %function
irq_entry:
	sub	lr, lr, #4
	stmfd	sp!, {r0-r3, r12, lr}
	bl	irq_handle
	ldmfd	sp!, {r0-r3, r12, pc}^

	.type	fiq_entry, %function
fiq_entry:
	sub	lr, lr, #4
	stmfd	sp!, {r0-r3, r12, lr}
	bl	fiq_handle
	ldmfd	sp!, {r0-r3, r12, pc}^

	crash_entry undef_entry, CRASH_UNDEF
	crash_entry swi_entry, CRASH_SWI
	crash_entry pabt_entry, CRASH_PABT
	crash_entry dabt_entry, CRASH_DABT

crash_enter:
	bl	crash_handle
	b	.

	.global	cpu_banked_get
	.type	cpu_banked_get, %function
cpu_banked_get:
	cmp	r0, #ARM_MODE_USR
	moveq	r0, #ARM_MODE_SYS
	mrs	r2, cpsr
	bic	r3, r2, #ARM_MODE_MASK
	orr	r3, r3, r0
	orr	r3, r3, #(ARM_PSR_I | ARM_PSR_F)
	msr	cpsr_c, r3
	str	sp, [r1]
	str	lr, [r1, #4]
	msr	cpsr_c, r2
	bx	lr

	.ltorg

	.section .stack, "aw", %nobits
	.balign	8
	.space	STACK_SVC_SIZE
stack_svc_top:
	.space	STACK_IRQ_SIZE
stack_irq_top:
	.space	STACK_FIQ_SIZE
stack_fiq_top:
	.space	STACK_ABT_SIZE
stack_abt_top:
	.space	STACK_UND_SIZE
stack_und_top:

	.section .note.GNU-stack, "", %progbits
