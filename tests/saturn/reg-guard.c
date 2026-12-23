// SPDX-License-Identifier: GPL-2.0+
/* Run the real sysfs store handler with mock MMIO. Never contact the ONU. */
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

typedef uint32_t u32;
struct device { int unused; };
struct device_attribute { int unused; };
struct saturn_pon { int lock; };
static struct saturn_pon pon;
static unsigned int accesses;
#define dev_get_drvdata(dev) (&pon)
#define guard(type) (void)
#define dev_info(...) ((void)0)
#define __iomem
#define readl(addr) (accesses++, 0U)
#define writel(value, addr) ((void)accesses++)

#include "reg-store.inc"

int main(void)
{
	char cmd[48];

	for (u32 a = 0xb400a000; a < 0xb400b000; a += 4) {
		for (const char *op = "rRwW"; *op; op++) {
			int n = snprintf(cmd, sizeof(cmd), "%c %08x 1234", *op, a);

			assert(reg_rw_store(NULL, NULL, cmd, n) == -EACCES);
		}
	}
	assert(reg_rw_store(NULL, NULL, "r b4031438", 10) == -EACCES);
	assert(reg_rw_store(NULL, NULL, "w b4031578 00000003", 19) == -EACCES);
	assert(!accesses);
	assert(reg_rw_store(NULL, NULL, "r b40041c8", 10) == 10);
	assert(accesses == 1);
	assert(reg_rw_store(NULL, NULL, "r b40041c9", 10) == -EINVAL);
	assert(accesses == 1);
	puts("Saturn DMA register guard checks passed");
}
