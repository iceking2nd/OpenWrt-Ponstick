// SPDX-License-Identifier: GPL-2.0+
/* Stock redundant SPI-NAND environment (mtd1 @ 0x400000 & mtd11 @ 0x7900000).
 * Reads either valid copy; saveenv mirrors identically to both copies. */
#include <config.h>
#include <env.h>
#include <env_internal.h>
#include <errno.h>
#include <stdio.h>
#include <asm/global_data.h>
#include <linux/string.h>
#include "boot.h"

DECLARE_GLOBAL_DATA_PTR;

#define ENV_A_OFF 0x400000U
#define ENV_B_OFF 0x7900000U
#define ENV_BUF_A ((u8 *)0xa2900000)
#define ENV_BUF_B ((u8 *)0xa2920000)

enum env_location env_get_location(enum env_operation op, int prio)
{
	return prio == 0 ? ENVL_NAND : ENVL_UNKNOWN;
}

static int saturn_env_init(void)
{
	gd->env_addr = (ulong)&default_environment[0];
	gd->env_valid = ENV_VALID;
	return 0;
}

static int saturn_env_load(void)
{
	int ret1, ret2;

	if (flash_open_quiet()) {
		env_set_default("SPI-NAND unavailable", 0);
		return -EIO;
	}
	ret1 = flash_read(ENV_A_OFF, ENV_BUF_A, ERASE_SIZE);
	ret2 = flash_read(ENV_B_OFF, ENV_BUF_B, ERASE_SIZE);
	flash_close_quiet();

	return env_import_redund((const char *)ENV_BUF_A, ret1,
				 (const char *)ENV_BUF_B, ret2, H_EXTERNAL);
}

static int saturn_env_save(void)
{
	int ret;

	BUILD_BUG_ON(sizeof(env_t) != ERASE_SIZE);
	memset(ENV_BUF_A, 0, ERASE_SIZE);
	if (env_export((env_t *)ENV_BUF_A))
		return -EIO;

	if (flash_open_quiet())
		return -EIO;
	/* Write backup (mtd11) first, then primary (mtd1), verifying each. */
	ret = flash_write_env_block(ENV_B_OFF, ENV_BUF_A, ENV_BUF_B);
	if (!ret)
		ret = flash_write_env_block(ENV_A_OFF, ENV_BUF_A, ENV_BUF_B);
	if (flash_close_quiet() && !ret)
		ret = -EIO;
	return ret;
}

U_BOOT_ENV_LOCATION(saturn_nand) = {
	.location	= ENVL_NAND,
	.init		= saturn_env_init,
	.load		= saturn_env_load,
	.save		= saturn_env_save,
	ENV_NAME("SPI-NAND")
};
