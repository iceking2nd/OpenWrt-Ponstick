// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access CA77xx / Saturn (CA8271S) GPIO Controller Driver
 *
 * 4 banks x 32 GPIOs at 0xb2224280 (stride 0x24 per bank).
 */

#include <linux/bitops.h>
#include <linux/gpio/driver.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqchip/chained_irq.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/platform_device.h>
#include <linux/spinlock.h>

#define DRV_NAME		"ca77xx-gpio"
#define CA77XX_BANK_STRIDE	0x24
#define CA77XX_MAX_BANKS	5

/* Per-bank register offsets */
#define GPIO_CFG		0x00	/* 1 = input, 0 = output */
#define GPIO_OUT		0x04
#define GPIO_IN			0x08
#define GPIO_LVL		0x0c
#define GPIO_EDGE		0x10
#define GPIO_BOTHEDGE		0x14
#define GPIO_IE			0x18
#define GPIO_INT		0x1c	/* W1C status */

struct ca77xx_gpio_bank {
	struct gpio_chip gc;
	void __iomem *regs;
	spinlock_t lock;
	int irq;
	u32 bank_id;
	char label[24];
};

static int ca77xx_gpio_get_direction(struct gpio_chip *gc, unsigned int offset)
{
	struct ca77xx_gpio_bank *bank = gpiochip_get_data(gc);
	u32 cfg = readl(bank->regs + GPIO_CFG);

	return (cfg & BIT(offset)) ? GPIO_LINE_DIRECTION_IN :
				     GPIO_LINE_DIRECTION_OUT;
}

static int ca77xx_gpio_direction_input(struct gpio_chip *gc, unsigned int offset)
{
	struct ca77xx_gpio_bank *bank = gpiochip_get_data(gc);
	unsigned long flags;
	u32 val;

	spin_lock_irqsave(&bank->lock, flags);
	val = readl(bank->regs + GPIO_CFG);
	val |= BIT(offset);
	writel(val, bank->regs + GPIO_CFG);
	spin_unlock_irqrestore(&bank->lock, flags);

	return 0;
}

static int ca77xx_gpio_direction_output(struct gpio_chip *gc,
					unsigned int offset, int value)
{
	struct ca77xx_gpio_bank *bank = gpiochip_get_data(gc);
	unsigned long flags;
	u32 val;

	spin_lock_irqsave(&bank->lock, flags);
	val = readl(bank->regs + GPIO_OUT);
	if (value)
		val |= BIT(offset);
	else
		val &= ~BIT(offset);
	writel(val, bank->regs + GPIO_OUT);

	val = readl(bank->regs + GPIO_CFG);
	val &= ~BIT(offset);
	writel(val, bank->regs + GPIO_CFG);
	spin_unlock_irqrestore(&bank->lock, flags);

	return 0;
}

static int ca77xx_gpio_get(struct gpio_chip *gc, unsigned int offset)
{
	struct ca77xx_gpio_bank *bank = gpiochip_get_data(gc);
	u32 cfg = readl(bank->regs + GPIO_CFG);
	u32 reg = (cfg & BIT(offset)) ? GPIO_IN : GPIO_OUT;

	return !!(readl(bank->regs + reg) & BIT(offset));
}

static int ca77xx_gpio_set(struct gpio_chip *gc, unsigned int offset, int value)
{
	struct ca77xx_gpio_bank *bank = gpiochip_get_data(gc);
	unsigned long flags;
	u32 val;

	spin_lock_irqsave(&bank->lock, flags);
	val = readl(bank->regs + GPIO_OUT);
	if (value)
		val |= BIT(offset);
	else
		val &= ~BIT(offset);
	writel(val, bank->regs + GPIO_OUT);
	spin_unlock_irqrestore(&bank->lock, flags);

	return 0;
}

static void ca77xx_gpio_irq_ack(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct ca77xx_gpio_bank *bank = gpiochip_get_data(gc);

	writel(BIT(irqd_to_hwirq(d)), bank->regs + GPIO_INT);
}

static void ca77xx_gpio_irq_mask(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct ca77xx_gpio_bank *bank = gpiochip_get_data(gc);
	irq_hw_number_t hwirq = irqd_to_hwirq(d);
	unsigned long flags;
	u32 val;

	spin_lock_irqsave(&bank->lock, flags);
	val = readl(bank->regs + GPIO_IE);
	val &= ~BIT(hwirq);
	writel(val, bank->regs + GPIO_IE);
	spin_unlock_irqrestore(&bank->lock, flags);
	gpiochip_disable_irq(gc, hwirq);
}

static void ca77xx_gpio_irq_unmask(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct ca77xx_gpio_bank *bank = gpiochip_get_data(gc);
	irq_hw_number_t hwirq = irqd_to_hwirq(d);
	unsigned long flags;
	u32 val;

	gpiochip_enable_irq(gc, hwirq);
	spin_lock_irqsave(&bank->lock, flags);
	val = readl(bank->regs + GPIO_IE);
	val |= BIT(hwirq);
	writel(val, bank->regs + GPIO_IE);
	spin_unlock_irqrestore(&bank->lock, flags);
}

static int ca77xx_gpio_irq_set_type(struct irq_data *d, unsigned int type)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct ca77xx_gpio_bank *bank = gpiochip_get_data(gc);
	irq_hw_number_t hwirq = irqd_to_hwirq(d);
	u32 mask = BIT(hwirq);
	unsigned long flags;
	bool lvl, edge, bothedge;
	u32 val;

	switch (type & IRQ_TYPE_SENSE_MASK) {
	case IRQ_TYPE_EDGE_RISING:
		lvl = true; edge = true; bothedge = false;
		break;
	case IRQ_TYPE_EDGE_FALLING:
		lvl = false; edge = true; bothedge = false;
		break;
	case IRQ_TYPE_EDGE_BOTH:
		lvl = false; edge = true; bothedge = true;
		break;
	case IRQ_TYPE_LEVEL_HIGH:
		lvl = true; edge = false; bothedge = false;
		break;
	case IRQ_TYPE_LEVEL_LOW:
		lvl = false; edge = false; bothedge = false;
		break;
	default:
		return -EINVAL;
	}

	spin_lock_irqsave(&bank->lock, flags);

	val = readl(bank->regs + GPIO_LVL);
	val = lvl ? (val | mask) : (val & ~mask);
	writel(val, bank->regs + GPIO_LVL);

	val = readl(bank->regs + GPIO_EDGE);
	val = edge ? (val | mask) : (val & ~mask);
	writel(val, bank->regs + GPIO_EDGE);

	val = readl(bank->regs + GPIO_BOTHEDGE);
	val = bothedge ? (val | mask) : (val & ~mask);
	writel(val, bank->regs + GPIO_BOTHEDGE);

	spin_unlock_irqrestore(&bank->lock, flags);

	if (edge)
		irq_set_handler_locked(d, handle_edge_irq);
	else
		irq_set_handler_locked(d, handle_level_irq);

	return 0;
}

static const struct irq_chip ca77xx_gpio_irqchip = {
	.name		= DRV_NAME,
	.irq_ack	= ca77xx_gpio_irq_ack,
	.irq_mask	= ca77xx_gpio_irq_mask,
	.irq_unmask	= ca77xx_gpio_irq_unmask,
	.irq_set_type	= ca77xx_gpio_irq_set_type,
	.flags		= IRQCHIP_IMMUTABLE,
	GPIOCHIP_IRQ_RESOURCE_HELPERS,
};

static void ca77xx_gpio_irq_handler(struct irq_desc *desc)
{
	struct gpio_chip *gc = irq_desc_get_handler_data(desc);
	struct ca77xx_gpio_bank *bank = gpiochip_get_data(gc);
	struct irq_chip *chip = irq_desc_get_chip(desc);
	unsigned long pending;
	int bit;

	chained_irq_enter(chip, desc);

	pending = readl(bank->regs + GPIO_INT) & readl(bank->regs + GPIO_IE);
	writel(pending, bank->regs + GPIO_INT);

	for_each_set_bit(bit, &pending, gc->ngpio)
		generic_handle_domain_irq(gc->irq.domain, bit);

	chained_irq_exit(chip, desc);
}

static int ca77xx_gpio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct device_node *child;
	struct resource *res;
	void __iomem *base;
	int banks_added = 0;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -ENODEV;

	if ((res->start & 0xe0000000U) == 0xa0000000U)
		base = (void __iomem *)(uintptr_t)res->start;
	else
		base = devm_ioremap_resource(dev, res);
	if (IS_ERR(base))
		return PTR_ERR(base);

	for_each_available_child_of_node(np, child) {
		struct ca77xx_gpio_bank *bank;
		struct gpio_irq_chip *girq;
		u32 bank_id, ngpios = 32;
		int irq, ret;

		if (of_property_read_u32(child, "reg", &bank_id) ||
		    bank_id >= CA77XX_MAX_BANKS)
			continue;

		of_property_read_u32(child, "ngpios", &ngpios);
		if (ngpios == 0 || ngpios > 32)
			ngpios = 32;

		bank = devm_kzalloc(dev, sizeof(*bank), GFP_KERNEL);
		if (!bank) {
			of_node_put(child);
			return -ENOMEM;
		}

		bank->bank_id = bank_id;
		bank->regs = base + bank_id * CA77XX_BANK_STRIDE;
		spin_lock_init(&bank->lock);
		snprintf(bank->label, sizeof(bank->label), "ca77xx-gpio%u", bank_id);

		/* Mask all interrupts in this bank before registering */
		writel(0, bank->regs + GPIO_IE);
		writel(0xffffffffU, bank->regs + GPIO_INT);

		bank->gc.label = bank->label;
		bank->gc.parent = dev;
		bank->gc.fwnode = of_fwnode_handle(child);
		bank->gc.owner = THIS_MODULE;
		bank->gc.base = -1;
		bank->gc.ngpio = ngpios;
		bank->gc.get_direction = ca77xx_gpio_get_direction;
		bank->gc.direction_input = ca77xx_gpio_direction_input;
		bank->gc.direction_output = ca77xx_gpio_direction_output;
		bank->gc.get = ca77xx_gpio_get;
		bank->gc.set = ca77xx_gpio_set;

		irq = irq_of_parse_and_map(child, 0);
		if (irq > 0) {
			bank->irq = irq;
			girq = &bank->gc.irq;
			gpio_irq_chip_set_chip(girq, &ca77xx_gpio_irqchip);
			girq->parent_handler = ca77xx_gpio_irq_handler;
			girq->num_parents = 1;
			girq->parents = devm_kcalloc(dev, 1, sizeof(*girq->parents),
						     GFP_KERNEL);
			if (!girq->parents) {
				of_node_put(child);
				return -ENOMEM;
			}
			girq->parents[0] = irq;
			girq->default_type = IRQ_TYPE_NONE;
			girq->handler = handle_bad_irq;
		}

		ret = devm_gpiochip_add_data(dev, &bank->gc, bank);
		if (ret) {
			dev_err(dev, "failed to register GPIO bank %u: %d\n",
				bank_id, ret);
			continue;
		}
		banks_added++;
	}

	dev_info(dev, "Cortina CA77xx GPIO ready (%d banks at %pR)\n",
		 banks_added, res);
	return 0;
}

static const struct of_device_id ca77xx_gpio_of_match[] = {
	{ .compatible = "cortina,ca77xx-gpio" },
	{ }
};
MODULE_DEVICE_TABLE(of, ca77xx_gpio_of_match);

static struct platform_driver ca77xx_gpio_driver = {
	.driver = {
		.name = DRV_NAME,
		.of_match_table = ca77xx_gpio_of_match,
	},
	.probe = ca77xx_gpio_probe,
};
module_platform_driver(ca77xx_gpio_driver);

MODULE_DESCRIPTION("Cortina Access CA77xx / Saturn GPIO Controller Driver");
MODULE_LICENSE("GPL");
