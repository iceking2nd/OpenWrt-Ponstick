/* SPDX-License-Identifier: GPL-2.0+
 * Little-endian Taroko, entered by the platform loader at 0x84000000.
 * DDR and UART must be ready. No stack, GP or return address required.
 */
#include <asm/regdef.h>
	.set noreorder
	.set noat
	.section .bl33,"ax",@progbits
	.globl _start
_start:
	mtc0	zero, $13
	mfc0	t0, $12
	lui	t1, 0x1000
	ori	t1, t1, 0x1f
	or	t0, t0, t1
	xori	t0, t0, 0x1f
	mtc0	t0, $12
	.word	0x000000c0	/* ehb */
	mtc0	zero, $9
	mtc0	zero, $11

	/* Drain the parent's dirty KSEG0 aliases before the KSEG1 copy. */
	mtc0	zero, $20
	li	t0, 0x200
	mtc0	t0, $20
	nop
	nop
	lui	t0, 0x8400
	addiu	t0, t0, payload-_start
	lui	t1, 0xa310
	move	t9, t1
	li	t2, IMAGE_SIZE
	addu	t2, t0, t2
1:
	lw	t3, 0(t0)
	addiu	t0, t0, 4
	sw	t3, 0(t1)
	bne	t0, t2, 1b
	 addiu	t1, t1, 4
	sync
	move	ra, zero
	move	sp, zero
	jr	t9
	 nop

	.org 128
payload:
	.incbin "u-boot.bin"
	.balign 4
payload_end:
