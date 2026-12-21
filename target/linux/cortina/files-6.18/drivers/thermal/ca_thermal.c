// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access Saturn (CA8271S) On-Chip Thermal Sensor Driver
 */

#include <linux/delay.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/thermal.h>

#define DRV_NAME		"cortina-thermal"

#define TMS_REG_A		0x00
#define TMS_REG_B		0x04
#define TMS_CTRL		0x08
#define TMS_DATA		0x0c

#define TMS_DEFAULT_REG_A	0x07f80000U
#define TMS_DEFAULT_REG_B	0x00374000U
#define TMS_CTRL_INIT_1		0x0101010cU
#define TMS_CTRL_INIT_2		0x0101011dU

struct ca_thermal_priv {
	void __iomem *base;
	struct thermal_zone_device *tz;
};

static int ca_thermal_get_temp(struct thermal_zone_device *tz, int *temp)
{
	struct ca_thermal_priv *priv = thermal_zone_device_priv(tz);
	u32 raw;
	int val;

	raw = readl(priv->base + TMS_DATA);
	val = (int)(((raw >> 10) & 0xffU) * 1000U + (raw & 0x3ffU));
	if (raw & BIT(18))
		val += (s32)0xfffc0001;

	*temp = val;
	return 0;
}

static const struct thermal_zone_device_ops ca_thermal_ops = {
	.get_temp = ca_thermal_get_temp,
};

static int ca_thermal_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct ca_thermal_priv *priv;
	struct resource *res;
	u32 reg_a = TMS_DEFAULT_REG_A;
	u32 reg_b = TMS_DEFAULT_REG_B;
	int temp = 0;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -ENODEV;

	if ((res->start & 0xe0000000U) == 0xa0000000U)
		priv->base = (void __iomem *)(uintptr_t)res->start;
	else
		priv->base = devm_ioremap_resource(dev, res);
	if (IS_ERR(priv->base))
		return PTR_ERR(priv->base);

	of_property_read_u32(np, "tms-reg-a", &reg_a);
	of_property_read_u32(np, "tms-reg-b", &reg_b);

	writel(reg_a, priv->base + TMS_REG_A);
	writel(reg_b, priv->base + TMS_REG_B);
	writel(TMS_CTRL_INIT_1, priv->base + TMS_CTRL);
	writel(TMS_CTRL_INIT_2, priv->base + TMS_CTRL);
	msleep(300);

	/* Flush initial reading */
	(void)readl(priv->base + TMS_CTRL);
	(void)readl(priv->base + TMS_DATA);

	priv->tz = thermal_tripless_zone_device_register("saturn-soc", priv,
							 &ca_thermal_ops, NULL);
	if (IS_ERR(priv->tz)) {
		dev_err(dev, "failed to register thermal zone: %ld\n",
			PTR_ERR(priv->tz));
		return PTR_ERR(priv->tz);
	}

	thermal_zone_device_enable(priv->tz);
	platform_set_drvdata(pdev, priv);

	ca_thermal_get_temp(priv->tz, &temp);
	dev_info(dev, "Cortina Saturn thermal sensor ready (%d.%03d C)\n",
		 temp / 1000, abs(temp % 1000));
	return 0;
}

static void ca_thermal_remove(struct platform_device *pdev)
{
	struct ca_thermal_priv *priv = platform_get_drvdata(pdev);

	if (priv->tz)
		thermal_zone_device_unregister(priv->tz);
}

static const struct of_device_id ca_thermal_of_match[] = {
	{ .compatible = "cortina,thermal-sensor" },
	{ }
};
MODULE_DEVICE_TABLE(of, ca_thermal_of_match);

static struct platform_driver ca_thermal_driver = {
	.driver = {
		.name = DRV_NAME,
		.of_match_table = ca_thermal_of_match,
	},
	.probe = ca_thermal_probe,
	.remove = ca_thermal_remove,
};
module_platform_driver(ca_thermal_driver);

MODULE_DESCRIPTION("Cortina Access Saturn Thermal Sensor Driver");
MODULE_LICENSE("GPL");
