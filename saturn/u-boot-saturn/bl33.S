/* SPDX-License-Identifier: GPL-2.0+
 * Little-endian Taroko, entered via KSEG1 uncached (0xa4800000) from stock
 * U-Boot bootm (or KSEG0 0x84000000 from a future BL2).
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

	/* Stock U-Boot 2015.04's flush_cache() is broken on Taroko (uses MIPS32
	 * cache opcodes on 8(sp) instead of CP0 $20 CCTL). Running uncached at
	 * 0xa4800000 (outside stock U-Boot's 0x84000000 range) bypasses stale
	 * I-cache/D-cache completely; now flush D-cache (0x200) and invalidate
	 * I-cache (0x002) via Taroko CCTL before copying U-Boot to 0xa3100000. */
	mtc0	zero, $20
	li	t0, 0x200
	mtc0	t0, $20
	nop
	nop
	mtc0	zero, $20
	li	t0, 0x002
	mtc0	t0, $20
	nop
	nop

	/* Position-independent KSEG1 payload source. */
	bal	1f
	 lui	t4, 0x2000
1:
	addiu	t0, ra, payload-1b
	or	t0, t0, t4
	lui	t1, 0xa310
	move	t9, t1
	li	t2, IMAGE_SIZE
	addu	t2, t0, t2
2:
	lw	t3, 0(t0)
	addiu	t0, t0, 4
	sw	t3, 0(t1)
	bne	t0, t2, 2b
	 addiu	t1, t1, 4
	sync
	move	ra, zero
	move	sp, zero
	jr	t9
	 nop

	.org 256
payload:
	.incbin "u-boot.bin"
	.balign 4
payload_end:
