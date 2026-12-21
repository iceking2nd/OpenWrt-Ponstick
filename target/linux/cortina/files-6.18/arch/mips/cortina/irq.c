// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access Saturn (CA8271S) top-level MIPS IRQ dispatch.
 */

#include <linux/init.h>
#include <linux/irqchip.h>

#include <asm/irq.h>
#include <asm/irq_cpu.h>
#include <asm/mipsregs.h>

void __init arch_init_irq(void)
{
	irqchip_init();
}

asmlinkage void plat_irq_dispatch(void)
{
	unsigned long pending = read_c0_status() & read_c0_cause() & ST0_IM;

	if (!pending) {
		spurious_interrupt();
		return;
	}

	if (pending & CAUSEF_IP7)
		do_IRQ(MIPS_CPU_IRQ_BASE + 7);
	else if (pending & CAUSEF_IP2)
		do_IRQ(MIPS_CPU_IRQ_BASE + 2);
	else if (pending & CAUSEF_IP3)
		do_IRQ(MIPS_CPU_IRQ_BASE + 3);
	else if (pending & CAUSEF_IP4)
		do_IRQ(MIPS_CPU_IRQ_BASE + 4);
	else if (pending & CAUSEF_IP5)
		do_IRQ(MIPS_CPU_IRQ_BASE + 5);
	else if (pending & CAUSEF_IP6)
		do_IRQ(MIPS_CPU_IRQ_BASE + 6);
	else if (pending & CAUSEF_IP0)
		do_IRQ(MIPS_CPU_IRQ_BASE + 0);
	else if (pending & CAUSEF_IP1)
		do_IRQ(MIPS_CPU_IRQ_BASE + 1);
	else
		spurious_interrupt();
}
