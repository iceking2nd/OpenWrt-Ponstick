// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access CA77xx / Saturn (CA8271S) BIW I2C Master Driver
 */

#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#define DRV_NAME		"ca77xx-i2c"

#define BIW_CFG			0x00
#define BIW_CTRL		0x04
#define BIW_TXR			0x08
#define BIW_RXR			0x0c
#define BIW_ACK			0x10
#define BIW_IE0			0x14
#define BIW_INT0		0x18
#define BIW_IE1			0x1c
#define BIW_INT1		0x20
#define BIW_STAT		0x24

/* BIW_CFG bits */
#define BIW_CFG_CORE_EN		BIT(0)
#define BIW_CFG_SOFT_RESET	BIT(1)
#define BIW_CFG_PRER_SHIFT	16

/* BIW_CTRL bits */
#define BIW_CTRL_DONE		BIT(0)
#define BIW_CTRL_ACK_IN_NACK	BIT(3)
#define BIW_CTRL_WRITE		BIT(4)
#define BIW_CTRL_READ		BIT(5)
#define BIW_CTRL_STOP		BIT(6)
#define BIW_CTRL_START		BIT(7)

/* BIW_ACK bits */
#define BIW_ACK_OUT_NACK	BIT(0)
#define BIW_ACK_AL		BIT(2)

#define BIW_DEFAULT_CLK_HZ	125000000U
#define BIW_DEFAULT_FREQ_HZ	100000U
#define BIW_TIMEOUT_MS		250

struct ca77xx_i2c {
	void __iomem *base;
	struct device *dev;
	struct i2c_adapter adap;
	struct clk *clk;
	struct completion done;
	int irq;
	u32 clk_rate;
	u32 bus_freq;
	u32 ack_status;
};

static void ca77xx_i2c_hw_init(struct ca77xx_i2c *priv)
{
	u32 cfg, prer;

	/* Mask interrupts first */
	writel(0, priv->base + BIW_IE0);
	writel(1, priv->base + BIW_INT0);

	cfg = readl(priv->base + BIW_CFG);
	if (cfg & BIW_CFG_CORE_EN) {
		writel(cfg | BIW_CFG_SOFT_RESET, priv->base + BIW_CFG);
		udelay(50);
		writel(cfg & ~BIW_CFG_SOFT_RESET, priv->base + BIW_CFG);
	}

	prer = priv->clk_rate / (5 * priv->bus_freq);
	if (prer > 0)
		prer -= 1;
	prer &= 0xffffU;

	cfg = (prer << BIW_CFG_PRER_SHIFT) | BIW_CFG_CORE_EN;
	writel(cfg, priv->base + BIW_CFG);
	udelay(50);

	/* Clear any stale done/interrupt flags */
	writel(1, priv->base + BIW_INT0);
	writel(BIW_CTRL_DONE, priv->base + BIW_CTRL);
}

static irqreturn_t ca77xx_i2c_isr(int irq, void *dev_id)
{
	struct ca77xx_i2c *priv = dev_id;
	u32 int0, ctrl;

	writel(0, priv->base + BIW_IE0);
	int0 = readl(priv->base + BIW_INT0);
	writel(int0 | 1, priv->base + BIW_INT0);

	ctrl = readl(priv->base + BIW_CTRL);
	writel(ctrl | BIW_CTRL_DONE, priv->base + BIW_CTRL);

	priv->ack_status = readl(priv->base + BIW_ACK);
	complete(&priv->done);

	return IRQ_HANDLED;
}

static int ca77xx_i2c_exec_cmd(struct ca77xx_i2c *priv, u32 cmd, bool check_ack)
{
	unsigned long timeout;
	u32 ack;

	if (priv->irq > 0) {
		reinit_completion(&priv->done);
		writel(1, priv->base + BIW_INT0);
		writel(1, priv->base + BIW_IE0);
		writel(cmd, priv->base + BIW_CTRL);

		timeout = wait_for_completion_timeout(&priv->done,
						      msecs_to_jiffies(BIW_TIMEOUT_MS));
		if (!timeout) {
			writel(0, priv->base + BIW_IE0);
			dev_dbg(priv->dev, "I2C timeout (cmd=0x%02x ctrl=0x%x stat=0x%x)\n",
				cmd, readl(priv->base + BIW_CTRL),
				readl(priv->base + BIW_STAT));
			ca77xx_i2c_hw_init(priv);
			return -ETIMEDOUT;
		}
		ack = priv->ack_status;
	} else {
		unsigned long deadline = jiffies + msecs_to_jiffies(BIW_TIMEOUT_MS);
		u32 ctrl;

		writel(cmd, priv->base + BIW_CTRL);
		do {
			ctrl = readl(priv->base + BIW_CTRL);
			if (ctrl & BIW_CTRL_DONE)
				break;
			udelay(5);
		} while (time_before(jiffies, deadline));

		if (!(ctrl & BIW_CTRL_DONE)) {
			ca77xx_i2c_hw_init(priv);
			return -ETIMEDOUT;
		}
		writel(ctrl, priv->base + BIW_CTRL);
		ack = readl(priv->base + BIW_ACK);
	}

	if (ack & BIW_ACK_AL) {
		ca77xx_i2c_hw_init(priv);
		return -EAGAIN;
	}

	if (check_ack && (ack & BIW_ACK_OUT_NACK)) {
		/* Generate STOP if we haven't already */
		if (!(cmd & BIW_CTRL_STOP)) {
			writel(BIW_CTRL_STOP, priv->base + BIW_CTRL);
			udelay(50);
			ca77xx_i2c_hw_init(priv);
		}
		return -ENXIO;
	}

	return 0;
}

static int ca77xx_i2c_xfer_msg(struct ca77xx_i2c *priv, struct i2c_msg *msg,
			       bool is_last)
{
	bool is_read = !!(msg->flags & I2C_M_RD);
	bool send_stop = is_last;
	u8 addr_byte;
	u32 cmd;
	int ret, i;

	if (!(msg->flags & I2C_M_NOSTART)) {
		if (msg->flags & I2C_M_TEN) {
			addr_byte = 0xf0 | (((msg->addr >> 7) & 0x06) |
					    (is_read ? 1 : 0));
			writel(addr_byte, priv->base + BIW_TXR);
			ret = ca77xx_i2c_exec_cmd(priv, BIW_CTRL_START | BIW_CTRL_WRITE, true);
			if (ret)
				return ret;

			writel(msg->addr & 0xff, priv->base + BIW_TXR);
			cmd = BIW_CTRL_WRITE;
			if (msg->len == 0 && send_stop)
				cmd |= BIW_CTRL_STOP;
			ret = ca77xx_i2c_exec_cmd(priv, cmd, true);
			if (ret)
				return ret;
		} else {
			addr_byte = (msg->addr << 1) | (is_read ? 1 : 0);
			writel(addr_byte, priv->base + BIW_TXR);
			cmd = BIW_CTRL_START | BIW_CTRL_WRITE;
			if (msg->len == 0 && send_stop)
				cmd |= BIW_CTRL_STOP;
			ret = ca77xx_i2c_exec_cmd(priv, cmd, true);
			if (ret)
				return ret;
		}
	}

	if (msg->len == 0)
		return 0;

	if (is_read) {
		for (i = 0; i < msg->len; i++) {
			bool last_byte = (i == msg->len - 1);

			cmd = BIW_CTRL_READ;
			if (last_byte) {
				cmd |= BIW_CTRL_ACK_IN_NACK;
				if (send_stop)
					cmd |= BIW_CTRL_STOP;
			}
			ret = ca77xx_i2c_exec_cmd(priv, cmd, false);
			if (ret)
				return ret;
			msg->buf[i] = readl(priv->base + BIW_RXR) & 0xff;
		}
	} else {
		for (i = 0; i < msg->len; i++) {
			bool last_byte = (i == msg->len - 1);

			writel(msg->buf[i], priv->base + BIW_TXR);
			cmd = BIW_CTRL_WRITE;
			if (last_byte && send_stop)
				cmd |= BIW_CTRL_STOP;
			ret = ca77xx_i2c_exec_cmd(priv, cmd, true);
			if (ret)
				return ret;
		}
	}

	return 0;
}

static int ca77xx_i2c_xfer(struct i2c_adapter *adap, struct i2c_msg *msgs,
			   int num)
{
	struct ca77xx_i2c *priv = i2c_get_adapdata(adap);
	int i, ret;

	for (i = 0; i < num; i++) {
		ret = ca77xx_i2c_xfer_msg(priv, &msgs[i], i == num - 1);
		if (ret)
			return ret;
	}

	return num;
}

static u32 ca77xx_i2c_func(struct i2c_adapter *adap)
{
	return I2C_FUNC_I2C | I2C_FUNC_10BIT_ADDR | I2C_FUNC_SMBUS_EMUL;
}

static const struct i2c_algorithm ca77xx_i2c_algo = {
	.xfer		= ca77xx_i2c_xfer,
	.functionality	= ca77xx_i2c_func,
};

static int ca77xx_i2c_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct ca77xx_i2c *priv;
	struct resource *res;
	int ret;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->dev = dev;
	init_completion(&priv->done);

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -ENODEV;

	/* Stock Saturn DTB encodes KSEG1 virtual addresses (0xa0000000..0xbfffffff) */
	if ((res->start & 0xe0000000U) == 0xa0000000U)
		priv->base = (void __iomem *)(uintptr_t)res->start;
	else
		priv->base = devm_ioremap_resource(dev, res);
	if (IS_ERR(priv->base))
		return PTR_ERR(priv->base);

	priv->clk = devm_clk_get_optional_enabled(dev, NULL);
	if (IS_ERR(priv->clk))
		return PTR_ERR(priv->clk);

	priv->clk_rate = priv->clk ? clk_get_rate(priv->clk) : 0;
	if (!priv->clk_rate)
		priv->clk_rate = BIW_DEFAULT_CLK_HZ;

	if (of_property_read_u32(np, "clock-frequency", &priv->bus_freq) ||
	    !priv->bus_freq)
		priv->bus_freq = BIW_DEFAULT_FREQ_HZ;

	ca77xx_i2c_hw_init(priv);

	priv->irq = platform_get_irq_optional(pdev, 0);
	if (priv->irq > 0) {
		ret = devm_request_irq(dev, priv->irq, ca77xx_i2c_isr, 0,
				       DRV_NAME, priv);
		if (ret) {
			dev_warn(dev, "IRQ %d request failed (%d), using polling\n",
				 priv->irq, ret);
			priv->irq = 0;
		}
	}

	priv->adap.owner = THIS_MODULE;
	priv->adap.algo = &ca77xx_i2c_algo;
	priv->adap.dev.parent = dev;
	priv->adap.dev.of_node = np;
	priv->adap.retries = 3;
	priv->adap.timeout = msecs_to_jiffies(BIW_TIMEOUT_MS);
	strscpy(priv->adap.name, "Cortina CA77xx I2C", sizeof(priv->adap.name));
	i2c_set_adapdata(&priv->adap, priv);

	platform_set_drvdata(pdev, priv);

	ret = i2c_add_adapter(&priv->adap);
	if (ret)
		return ret;

	dev_info(dev, "Cortina BIW I2C ready at %pR (%u Hz, irq=%d)\n",
		 res, priv->bus_freq, priv->irq);
	return 0;
}

static void ca77xx_i2c_remove(struct platform_device *pdev)
{
	struct ca77xx_i2c *priv = platform_get_drvdata(pdev);

	writel(0, priv->base + BIW_IE0);
	writel(0, priv->base + BIW_CFG);
	i2c_del_adapter(&priv->adap);
}

static const struct of_device_id ca77xx_i2c_of_match[] = {
	{ .compatible = "cortina,ca77xx-i2c" },
	{ }
};
MODULE_DEVICE_TABLE(of, ca77xx_i2c_of_match);

static struct platform_driver ca77xx_i2c_driver = {
	.driver = {
		.name = DRV_NAME,
		.of_match_table = ca77xx_i2c_of_match,
	},
	.probe = ca77xx_i2c_probe,
	.remove = ca77xx_i2c_remove,
};
module_platform_driver(ca77xx_i2c_driver);

MODULE_DESCRIPTION("Cortina Access CA77xx / Saturn BIW I2C Controller Driver");
MODULE_LICENSE("GPL");
