/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Taroko / RLX LXCP0 8-line vectored interrupt entry table (INTVEC).
 *
 * When vectored interrupt N (0..7, gated by LXCP0 $0 ESTATUS[23:16]) fires,
 * the CPU branches to taroko_vec_table + N * 8. We stash N in LXCP0 scratch
 * register $24, run standard MIPS SAVE_ALL / IRQ-stack switch, and dispatch
 * to cortina_vec_irq_dispatch(N).
 */

#include <asm/asm.h>
#include <asm/asmmacro.h>
#include <asm/irqflags.h>
#include <asm/mipsregs.h>
#include <asm/regdef.h>
#include <asm/stackframe.h>
#include <asm/thread_info.h>

	.text
	.set	push
	.set	noreorder
	.set	noat

	.balign	256
EXPORT(taroko_vec_table)
	b	taroko_vec_common
	 li	k0, 0
	b	taroko_vec_common
	 li	k0, 1
	b	taroko_vec_common
	 li	k0, 2
	b	taroko_vec_common
	 li	k0, 3
	b	taroko_vec_common
	 li	k0, 4
	b	taroko_vec_common
	 li	k0, 5
	b	taroko_vec_common
	 li	k0, 6
	b	taroko_vec_common
	 li	k0, 7
	.set	pop

NESTED(taroko_vec_common, PT_SIZE, sp)
	.set	push
	.set	noreorder
	.word	0x40fac000		/* mtlxc0 k0, $24 (save hwirq) */
	.set	pop
	SAVE_ALL
	CLI
	TRACE_IRQS_OFF

	LONG_L	s0, TI_REGS($28)
	LONG_S	sp, TI_REGS($28)
	move	s1, sp

	/* Switch to IRQ stack if not already on it (UP Saturn) */
	lui	k1, %hi(irq_stack)
	LONG_L	t0, %lo(irq_stack)(k1)
	PTR_LI	t1, ~(_THREAD_SIZE - 1)
	and	t1, t1, sp
	beq	t0, t1, 1f

	li	t1, _IRQ_STACK_START
	PTR_ADD	sp, t0, t1
	LONG_S	s1, 0(sp)
1:
	.set	push
	.set	noreorder
	.word	0x4064c000		/* mflxc0 a0, $24 (restore hwirq) */
	.set	pop
	jal	cortina_vec_irq_dispatch

	move	sp, s1
	j	ret_from_irq
	END(taroko_vec_common)
