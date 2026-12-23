// SPDX-License-Identifier: GPL-2.0+
/* v8 only. Independent L3QM deep queue pools for the two NI destinations.
 * Do not unload: DMA storage must survive until reset. No CPU EQ reload.
 */
#include <linux/module.h>
#include <linux/delay.h>
#include <linux/sizes.h>
#include <linux/dma-mapping.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include "ca_saturn_pon.h"

#define NE_BASE ((void __iomem *)0xb4000000UL)
#define DQ_NR 128U
#define DQ_SIZE (DQ_NR * 2048U)
#define DQ_REG(i) (NE_BASE + 0x71a4 + (4 + (i)) * 20)
static bool enable;
module_param(enable, bool, 0400);
static bool ready;
module_param(ready, bool, 0400);
static void *pool[2];
static dma_addr_t dma[2];

static int prepare(struct device *parent)
{
	unsigned int i;
	int ret = -EBUSY;
	u32 saved[2][4];
	unsigned int j;

	if (!enable || readl(NE_BASE + 0x712c) ||
	    readl(NE_BASE + 0x717c) != 2 || readl(NE_BASE + 0x7180) != 2 ||
	    readl(NE_BASE + 0x7364) || readl(NE_BASE + 0x7648) ||
	    readl(NE_BASE + 0x71a8) != ((128U << 16) | 256U) ||
	    readl(NE_BASE + 0x3e88))
		return -EBUSY;
	/* Only CPU EQ0 may already own BIDs. */
	for (i = 1; i < 16; i++)
		if (readl(NE_BASE + 0x71a4 + i * 20) & 1)
			return -EBUSY;
	for (i = 0; i < 2; i++) {
		pool[i] = dma_alloc_coherent(parent, DQ_SIZE, &dma[i], GFP_KERNEL);
		if (!pool[i]) {
			ret = -ENOMEM;
			goto free;
		}
		if (!dma[i] || !IS_ALIGNED(dma[i], 128) || dma[i] > SZ_128M - DQ_SIZE)
			goto free;
	}
	for (i = 0; i < 2; i++)
		for (j = 0; j < 4; j++)
			saved[i][j] = readl(DQ_REG(i) + 4 + j * 4);
	/* SDK aal_l3qm_configure_dq_eq_pool: 2 KiB, non-CPU, non-FBM.
	 * Keep the SDK BID starts, using just 128 buffers per pool.
	 */
	for (i = 0; i < 2; i++) {
		void __iomem *r = DQ_REG(i);
		u32 cfg1 = (DQ_NR << 16) | (i ? 8144U : 2000U);
		u32 cfg2 = (readl(r + 8) & 0xffffff70U) | 5;

		writel(cfg1, r + 4);
		writel(cfg2, r + 8);
		writel(0x20000020, r + 12);
		writel(0, r + 16);
		if (readl(r + 4) != cfg1 || readl(r + 8) != cfg2 ||
		    readl(r + 12) != 0x20000020 || readl(r + 16))
			goto restore;
	}
	/* From here on the device may own the buffers even on a readback error. */
	for (i = 0; i < 2; i++) {
		writel((u32)dma[i] | 1, DQ_REG(i));
		if (readl(DQ_REG(i)) != ((u32)dma[i] | 1))
			goto pinned;
	}
	writel(0x05102013, NE_BASE + 0x7648);
	writel(BIT(4) | BIT(5), NE_BASE + 0x7364);
	readl(NE_BASE + 0x7364);
	writel(0, NE_BASE + 0x7364);
	writel(0, NE_BASE + 0x7648);
	udelay(100);
	writel(0x54, NE_BASE + 0x712c);
	ready = readl(NE_BASE + 0x712c) == 0x54;
pinned:
	pr_info("saturn_dq: EQ4/5 retained until reset, ready=%u\n", ready);
	return 0;
restore:
	for (i = 0; i < 2; i++)
		for (j = 0; j < 4; j++)
			writel(saved[i][j], DQ_REG(i) + 4 + j * 4);
	ret = -EIO;
free:
	for (i = 0; i < 2; i++)
		if (pool[i])
			dma_free_coherent(parent, DQ_SIZE, pool[i], dma[i]);
	return ret;
}

static int __init dq_init(void)
{
	struct net_device *lan = dev_get_by_name(&init_net, "eth0");
	struct device *parent, *child;
	struct saturn_pon *p;
	int ret = -ENODEV;

	if (!lan)
		return ret;
	parent = lan->dev.parent;
	if (!parent || !device_trylock(parent))
		goto put;
	if (!parent->driver || strcmp(parent->driver->name, "ca-saturn-eth") ||
	    dev_get_drvdata(parent) != lan)
		goto unlock;
	child = device_find_child_by_name(parent, "pon0");
	if (!child)
		goto unlock;
	p = dev_get_drvdata(child);
	if (p && p->sysfs_dev == child && p->ndev == lan && p->parent_dev == parent) {
		mutex_lock(&p->lock);
		if (p->wan_vid == 111 && p->wan_gem_id == 1792 && p->wan_slot)
			ret = prepare(parent);
		mutex_unlock(&p->lock);
	}
	put_device(child);
unlock:
	device_unlock(parent);
put:
	dev_put(lan);
	return ret;
}
module_init(dq_init);
MODULE_LICENSE("GPL");
MODULE_INFO(description, "Saturn v8 NI deep queue buffer provisioning");
