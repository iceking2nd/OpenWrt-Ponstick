// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access Saturn (CA8271S) Interrupt Controllers:
 *  - cortina,per-ictl: 32-input peripheral interrupt controller (status +0x00, enable +0x04)
 *  - cortina,vec-interrupt-controller: Taroko/RLX LXCP0 8-input vectored controller
 */

#include <linux/bitops.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqchip.h>
#include <linux/irqchip/chained_irq.h>
#include <linux/irqdomain.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_irq.h>

#define PER_ICTL_STATUS		0x00
#define PER_ICTL_ENABLE		0x04
#define PER_ICTL_NUM_IRQS	32

static void __iomem *saturn_of_iomap(struct device_node *np)
{
	struct resource res;

	if (of_address_to_resource(np, 0, &res))
		return NULL;

	/* Stock Saturn DTB encodes KSEG1 virtual addresses (0xa0000000..0xbfffffff) */
	if ((res.start & 0xe0000000U) == 0xa0000000U)
		return (void __iomem *)(uintptr_t)res.start;

	return ioremap(res.start, resource_size(&res));
}

static void cortina_per_ictl_handler(struct irq_desc *desc)
{
	struct irq_domain *domain = irq_desc_get_handler_data(desc);
	struct irq_chip *chip = irq_desc_get_chip(desc);
	struct irq_chip_generic *gc = irq_get_domain_generic_chip(domain, 0);
	unsigned long pending;
	int hwirq;

	chained_irq_enter(chip, desc);

	pending = readl(gc->reg_base + PER_ICTL_STATUS) &
		  readl(gc->reg_base + PER_ICTL_ENABLE);

	for_each_set_bit(hwirq, &pending, PER_ICTL_NUM_IRQS)
		generic_handle_domain_irq(domain, hwirq);

	chained_irq_exit(chip, desc);
}

static int __init cortina_per_ictl_init(struct device_node *np,
					struct device_node *parent)
{
	struct irq_domain *domain;
	struct irq_chip_generic *gc;
	void __iomem *base;
	int irq, ret;

	irq = irq_of_parse_and_map(np, 0);
	if (!irq) {
		pr_err("%pOF: failed to map parent IRQ\n", np);
		return -EINVAL;
	}

	base = saturn_of_iomap(np);
	if (!base) {
		pr_err("%pOF: failed to map registers\n", np);
		return -ENOMEM;
	}

	/* Mask all interrupts initially */
	writel(0, base + PER_ICTL_ENABLE);

	domain = irq_domain_add_linear(np, PER_ICTL_NUM_IRQS,
				       &irq_generic_chip_ops, NULL);
	if (!domain) {
		pr_err("%pOF: failed to add irq domain\n", np);
		return -ENOMEM;
	}

	ret = irq_alloc_domain_generic_chips(domain, PER_ICTL_NUM_IRQS, 1,
					     np->name, handle_level_irq,
					     0, 0, IRQ_GC_INIT_MASK_CACHE);
	if (ret) {
		pr_err("%pOF: failed to alloc generic chip: %d\n", np, ret);
		irq_domain_remove(domain);
		return ret;
	}

	gc = irq_get_domain_generic_chip(domain, 0);
	gc->reg_base = base;
	gc->chip_types[0].regs.ack = PER_ICTL_STATUS;
	gc->chip_types[0].regs.mask = PER_ICTL_ENABLE;
	gc->chip_types[0].chip.irq_mask = irq_gc_mask_clr_bit;
	gc->chip_types[0].chip.irq_unmask = irq_gc_mask_set_bit;
	gc->chip_types[0].chip.irq_ack = irq_gc_ack_set_bit;

	irq_set_chained_handler_and_data(irq, cortina_per_ictl_handler, domain);

	return 0;
}
IRQCHIP_DECLARE(cortina_per_ictl, "cortina,per-ictl", cortina_per_ictl_init);

/*
 * Taroko / RLX LXCP0 vectored interrupt controller (8 lines in ESTATUS/ECAUSE bits 16..23).
 * INTVEC (LXCP0 $2) points to taroko_vec_table (arch/mips/cortina/vec_irq.S).
 */
extern char taroko_vec_table[];
static struct irq_domain *cortina_vec_domain;

static inline u32 taroko_read_estatus(void)
{
	u32 val;

	__asm__ __volatile__(
		".set push\n\t"
		".set noreorder\n\t"
		".word 0x40620000\n\t" /* mflxc0 $v0, $0 (ESTATUS) */
		"move %0, $2\n\t"
		".set pop\n\t"
		: "=r"(val)
		:
		: "$2");
	return val;
}

static inline void taroko_write_estatus(u32 val)
{
	__asm__ __volatile__(
		".set push\n\t"
		".set noreorder\n\t"
		"move $2, %0\n\t"
		".word 0x40e20000\n\t" /* mtlxc0 $v0, $0 (ESTATUS) */
		".set pop\n\t"
		:
		: "r"(val)
		: "$2");
}

static inline u32 taroko_read_ecause(void)
{
	u32 val;

	__asm__ __volatile__(
		".set push\n\t"
		".set noreorder\n\t"
		".word 0x40620800\n\t" /* mflxc0 $v0, $1 (ECAUSE) */
		"move %0, $2\n\t"
		".set pop\n\t"
		: "=r"(val)
		:
		: "$2");
	return val;
}

static inline void taroko_write_ecause(u32 val)
{
	__asm__ __volatile__(
		".set push\n\t"
		".set noreorder\n\t"
		"move $2, %0\n\t"
		".word 0x40e20800\n\t" /* mtlxc0 $v0, $1 (ECAUSE) */
		".set pop\n\t"
		:
		: "r"(val)
		: "$2");
}

static inline void taroko_write_intvec(u32 val)
{
	__asm__ __volatile__(
		".set push\n\t"
		".set noreorder\n\t"
		"move $2, %0\n\t"
		".word 0x40e21000\n\t" /* mtlxc0 $v0, $2 (INTVEC) */
		".set pop\n\t"
		:
		: "r"(val)
		: "$2");
}

asmlinkage void cortina_vec_irq_dispatch(unsigned int hwirq);
asmlinkage void cortina_vec_irq_dispatch(unsigned int hwirq)
{
	if (likely(cortina_vec_domain && hwirq < 8))
		generic_handle_domain_irq(cortina_vec_domain, hwirq);
}

static void cortina_vec_mask(struct irq_data *d)
{
	u32 val = taroko_read_estatus();

	val &= ~(BIT(16 + d->hwirq));
	taroko_write_estatus(val);
}

static void cortina_vec_unmask(struct irq_data *d)
{
	u32 val = taroko_read_estatus();

	val |= BIT(16 + d->hwirq);
	taroko_write_estatus(val);
}

static struct irq_chip cortina_vec_irq_chip = {
	.name		= "cortina-vec",
	.irq_mask	= cortina_vec_mask,
	.irq_unmask	= cortina_vec_unmask,
};

static int cortina_vec_map(struct irq_domain *d, unsigned int irq,
			   irq_hw_number_t hw)
{
	irq_set_chip_and_handler(irq, &cortina_vec_irq_chip, handle_level_irq);
	return 0;
}

static const struct irq_domain_ops cortina_vec_domain_ops = {
	.map	= cortina_vec_map,
	.xlate	= irq_domain_xlate_onecell,
};

static int __init cortina_vec_ictl_init(struct device_node *np,
					struct device_node *parent)
{
	struct irq_domain *domain;

	/* Mask and clear all 8 vectored interrupts in ESTATUS/ECAUSE[23:16] */
	taroko_write_estatus(taroko_read_estatus() & 0xff00ffffU);
	taroko_write_ecause(taroko_read_ecause() & 0xff00ffffU);

	domain = irq_domain_add_linear(np, 8, &cortina_vec_domain_ops, NULL);
	if (!domain)
		return -ENOMEM;

	cortina_vec_domain = domain;
	taroko_write_intvec((u32)(uintptr_t)taroko_vec_table);
	pr_info("cortina-vec: LXCP0 INTVEC installed at %px\n", taroko_vec_table);

	return 0;
}
IRQCHIP_DECLARE(cortina_vec_ictl, "cortina,vec-interrupt-controller",
		cortina_vec_ictl_init);
