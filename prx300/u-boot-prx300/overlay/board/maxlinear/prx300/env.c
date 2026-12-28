// SPDX-License-Identifier: GPL-2.0+
/* Native PRX126 redundant SPI-NAND environment on mtd1 (ubootconfigA) &
 * mtd2 (ubootconfigB), 16 KiB each, 100% compatible with Linux fw_env.config. */
#include <config.h>
#include <env.h>
#include <env_internal.h>
#include <errno.h>
#include <malloc.h>
#include <mtd.h>
#include <stdio.h>
#include <asm/global_data.h>
#include <linux/mtd/mtd.h>
#include <linux/string.h>

DECLARE_GLOBAL_DATA_PTR;

static int read_env_part(const char *name, u8 *buf, size_t len)
{
	struct mtd_info *mtd;
	loff_t off = 0;
	size_t retlen = 0;
	int ret;

	mtd = get_mtd_device_nm(name);
	if (IS_ERR_OR_NULL(mtd))
		return -ENODEV;

	while (off < mtd->size && mtd_block_isbad(mtd, off))
		off += mtd->erasesize;
	if (off + len > mtd->size) {
		put_mtd_device(mtd);
		return -EIO;
	}

	ret = mtd_read(mtd, off, len, &retlen, buf);
	put_mtd_device(mtd);
	if (ret && ret != -EUCLEAN)
		return ret;
	return retlen == len ? 0 : -EIO;
}

static int write_env_part(const char *name, const u8 *buf, size_t len)
{
	struct mtd_info *mtd;
	struct erase_info ei;
	u8 *verify;
	loff_t off = 0;
	size_t retlen = 0;
	int ret;

	mtd = get_mtd_device_nm(name);
	if (IS_ERR_OR_NULL(mtd))
		return -ENODEV;

	while (off < mtd->size && mtd_block_isbad(mtd, off))
		off += mtd->erasesize;
	if (off + mtd->erasesize > mtd->size) {
		put_mtd_device(mtd);
		return -ENOSPC;
	}

	memset(&ei, 0, sizeof(ei));
	ei.mtd = mtd;
	ei.addr = off;
	ei.len = mtd->erasesize;
	ret = mtd_erase(mtd, &ei);
	if (ret) {
		put_mtd_device(mtd);
		return ret;
	}

	ret = mtd_write(mtd, off, len, &retlen, buf);
	if (ret || retlen != len) {
		put_mtd_device(mtd);
		return ret ? ret : -EIO;
	}

	verify = malloc(len);
	if (!verify) {
		put_mtd_device(mtd);
		return -ENOMEM;
	}
	ret = mtd_read(mtd, off, len, &retlen, verify);
	put_mtd_device(mtd);
	if ((ret && ret != -EUCLEAN) || retlen != len || memcmp(verify, buf, len)) {
		free(verify);
		return -EIO;
	}
	free(verify);
	return 0;
}

enum env_location env_get_location(enum env_operation op, int prio)
{
	return prio == 0 ? ENVL_MTD : ENVL_UNKNOWN;
}

static int prx300_env_init(void)
{
	gd->env_addr = (ulong)&default_environment[0];
	gd->env_valid = ENV_VALID;
	return 0;
}

static int prx300_env_load(void)
{
	u8 *buf_a, *buf_b;
	int ret_a, ret_b, ret;

	mtd_probe_devices();
	buf_a = malloc(CONFIG_ENV_SIZE);
	buf_b = malloc(CONFIG_ENV_SIZE);
	if (!buf_a || !buf_b) {
		free(buf_a);
		free(buf_b);
		env_set_default("env malloc failed", 0);
		return -ENOMEM;
	}

	ret_a = read_env_part("ubootconfigA", buf_a, CONFIG_ENV_SIZE);
	ret_b = read_env_part("ubootconfigB", buf_b, CONFIG_ENV_SIZE);
	ret = env_import_redund((const char *)buf_a, ret_a,
				(const char *)buf_b, ret_b, H_EXTERNAL);
	free(buf_a);
	free(buf_b);
	return ret;
}

static int prx300_env_save(void)
{
	env_t *env_new;
	int ret;

	mtd_probe_devices();
	env_new = calloc(1, CONFIG_ENV_SIZE);
	if (!env_new)
		return -ENOMEM;

	ret = env_export(env_new);
	if (ret) {
		free(env_new);
		return ret;
	}

	/* Mirror cleanly to backup (ubootconfigB) first, then primary (ubootconfigA). */
	ret = write_env_part("ubootconfigB", (const u8 *)env_new, CONFIG_ENV_SIZE);
	if (!ret)
		ret = write_env_part("ubootconfigA", (const u8 *)env_new, CONFIG_ENV_SIZE);
	free(env_new);
	return ret;
}

U_BOOT_ENV_LOCATION(prx300_mtd) = {
	.location	= ENVL_MTD,
	.init		= prx300_env_init,
	.load		= prx300_env_load,
	.save		= prx300_env_save,
	ENV_NAME("PRX300-MTD")
};
