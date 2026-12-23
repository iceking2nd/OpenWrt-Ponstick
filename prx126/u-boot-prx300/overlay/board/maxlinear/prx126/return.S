/* SPDX-License-Identifier: GPL-2.0+ */
#include <asm/asm.h>
#include <asm/regdef.h>

	.set noreorder
LEAF(prx126_return)
	lui	t0, 0xa310
	lw	s0, -64(t0)
	lw	s1, -60(t0)
	lw	s2, -56(t0)
	lw	s3, -52(t0)
	lw	s4, -48(t0)
	lw	s5, -44(t0)
	lw	s6, -40(t0)
	lw	s7, -36(t0)
	lw	k0, -32(t0)
	lw	k1, -28(t0)
	lw	gp, -24(t0)
	lw	sp, -20(t0)
	lw	fp, -16(t0)
	lw	ra, -12(t0)
	move	v0, zero
	jr	ra
	 nop
END(prx126_return)
