/* SPDX-License-Identifier: GPL-2.0+ */
/* Firmware entry, not a BootROM reset vector. No incoming sp/gp required. */
	.set noreorder
	.set noat
	.section .entry,"ax",@progbits
	.globl _start
_start:
	/* Preserve the incoming register values without using the caller's stack.
	 * s0..s4 are scratch here: the firmware entry never returns. */
	move	$16,$sp
	move	$17,$gp
	move	$18,$ra
	mfc0	$19,$12
	mfc0	$20,$13
	move	$8,$19
	li	$9,~0xff3f
	and	$8,$8,$9
	mtc0	$8,$12
	nop
	nop
	nop
	move	$8,$20
	li	$9,0xf7ffffff
	and	$8,$8,$9
	mtc0	$8,$13
	la	$sp,__stack_top
	addiu	$sp,$sp,-16
	move	$fp,$zero
	la	$8,__bss_start
	la	$9,__bss_end
1:
	beq	$8,$9,2f
	 nop
	sw	$zero,0($8)
	b	1b
	 addiu	$8,$8,4
2:
	la	$8,spl_incoming
	sw	$4,0($8)
	sw	$5,4($8)
	sw	$6,8($8)
	sw	$7,12($8)
	sw	$16,16($8)
	sw	$17,20($8)
	sw	$18,24($8)
	sw	$19,28($8)
	sw	$20,32($8)
	la	$8,__fault_guard
	li	$9,0x4641554c
	sw	$9,0($8)
	la	$8,__stack_guard
	li	$9,0x5354414b
	sw	$9,0($8)
	jal	spl_main
	 nop
	b	spl_halt
	 nop

/* Terminal diagnostic entry for a platform vector trampoline. The Linux
 * Taroko INTVEC is for IRQs only. Do not assume writable MIPS32r2 EBase. */
	.balign 16
	.globl spl_exception
spl_exception:
	la	$26,spl_fault
	lw	$27,0($26)
	nop
	bnez	$27,spl_halt
	 li	$27,1
	sw	$27,0($26)
	sw	$sp,4($26)
	sw	$ra,8($26)
	mfc0	$27,$12
	nop
	sw	$27,12($26)
	mfc0	$27,$13
	nop
	sw	$27,16($26)
	mfc0	$27,$14
	nop
	sw	$27,20($26)
	mfc0	$27,$8
	nop
	sw	$27,24($26)
	la	$26,spl_log
	li	$27,0x105
	sw	$27,8($26)	/* publish before touching the fault stack */
	sync
	la	$26,__fault_guard
	lw	$26,0($26)
	li	$27,0x4641554c
	bne	$26,$27,spl_halt
	 nop
	la	$sp,__fault_top
	addiu	$sp,$sp,-16
	jal	spl_dump
	 nop
	.globl spl_halt
spl_halt:
	sync
	b	spl_halt
	 nop
#ifdef STOCK_LOADER
	.globl sync_stock
sync_stock:
	/* Taroko CP0 CCTL: pulse D writeback/invalidate then I invalidate. */
	sync
	mfc0	$8,$20
	nop
	li	$9,~0x202
	and	$8,$8,$9
	mtc0	$8,$20
	ori	$9,$8,0x200
	mtc0	$9,$20
	nop
	nop
	mtc0	$8,$20
	ori	$9,$8,2
	mtc0	$9,$20
	nop
	nop
	sync
	jr	$ra
	 nop
	.globl enter_stock
enter_stock:
	lui	$25,0x8400
	jr	$25
	 nop
#endif
