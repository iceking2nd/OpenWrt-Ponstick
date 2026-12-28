// SPDX-License-Identifier: GPL-2.0+
/* PRX126 4Kec secboot + A/B bootcount/rollback + Zero-TTL Web Failsafe integration.
 * Backwards-compatible with stock commit_bank / active_bank / img_activate env vars. */
#include <config.h>
#include <command.h>
#include <cpu_func.h>
#include <env.h>
#include <errno.h>
#include <stdio.h>
#include <vsprintf.h>
#include <asm/unaligned.h>
#include <linux/delay.h>
#include <linux/string.h>
#include <u-boot/crc.h>
#include "regs.h"
#include "boot.h"

int prx_secboot_load(u32 high_addr, ulong ddr_addr, u32 size)
{
	flush_dcache_range(ddr_addr, ddr_addr + size);
	__asm__ volatile ("sync" ::: "memory");

	prx_w32(PRX_4KEC_HIGH_REG, high_addr);
	prx_w32(PRX_4KEC_ADDR_REG, (u32)ddr_addr);
	prx_w32(PRX_4KEC_SIZE_REG, size);
	prx_w32(PRX_4KEC_MAGIC_REG, PRX_4KEC_MAGIC);
	__asm__ volatile ("sync" ::: "memory");
	return 0;
}

int prx_secboot_wait(u32 timeout_ms)
{
	u32 i;

	for (i = 0; i < timeout_ms; i++) {
		if (prx_r32(PRX_4KEC_STATUS_REG) == PRX_4KEC_READY)
			return 0;
		udelay(1000);
	}
	return -ETIMEDOUT;
}

static int do_secboot(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	if (argc >= 2 && !strcmp(argv[1], "load_os") && argc == 5) {
		u32 high = (u32)hextoul(argv[2], NULL);
		ulong ddr = hextoul(argv[3], NULL);
		u32 sz = (u32)hextoul(argv[4], NULL);

		return prx_secboot_load(high, ddr, sz) ? CMD_RET_FAILURE : CMD_RET_SUCCESS;
	}
	if (argc == 2 && !strcmp(argv[1], "wait_os"))
		return prx_secboot_wait(3000) ? CMD_RET_FAILURE : CMD_RET_SUCCESS;
	return CMD_RET_USAGE;
}

U_BOOT_CMD(
	secboot, 5, 0, do_secboot,
	"Load and wake PRX300 MIPS 4Kec bootcore",
	"load_os <4kec_high_addr> <ddr_addr> <size>\n"
	"secboot wait_os"
);

char prx_get_commit_bank(void)
{
	const char *v = env_get("commit_bank");

	if (v && (v[0] == 'A' || v[0] == 'B'))
		return v[0];
	v = env_get("active_bank");
	if (v && (v[0] == 'A' || v[0] == 'B'))
		return v[0];
	return 'A';
}

char prx_get_active_bank(void)
{
	const char *v = env_get("active_bank");

	if (v && (v[0] == 'A' || v[0] == 'B'))
		return v[0];
	return prx_get_commit_bank();
}

int prx_set_active_bank(char bank)
{
	char bstr[2] = { bank, '\0' };
	char kvol[16], rvol[16], bcvol[16];

	if (bank != 'A' && bank != 'B')
		return -EINVAL;
	snprintf(kvol, sizeof(kvol), "kernel%c", bank);
	snprintf(rvol, sizeof(rvol), "rootfs%c", bank);
	snprintf(bcvol, sizeof(bcvol), "bootcore%c", bank);

	env_set("active_bank", bstr);
	env_set("commit_bank", bstr);
	env_set("img_activate", NULL);
	env_set("upgrade_available", "0");
	env_set("bootcount", "0");
	env_set("kernel_vol", kvol);
	env_set("rootfs_vol", rvol);
	env_set("rootfsname", rvol);
	env_set("bootcore_vol", bcvol);
	return env_save();
}

static void launch_bootcore_for_bank(char bank)
{
	static bool bootcore_started;
	char vol[16];
	size_t got = 0;

	if (bootcore_started)
		return;

	snprintf(vol, sizeof(vol), "bootcore%c", bank);
	if (prx_ubi_read_vol(vol, (void *)PRX_BOOTCORE_LOAD, PRX_BOOTCORE_MAX, &got) || !got) {
		char alt = bank == 'A' ? 'B' : 'A';

		snprintf(vol, sizeof(vol), "bootcore%c", alt);
		if (prx_ubi_read_vol(vol, (void *)PRX_BOOTCORE_LOAD, PRX_BOOTCORE_MAX, &got) || !got) {
			printf("PRX300: warning - no bootcore volume found\n");
			return;
		}
	}
	printf("PRX300: starting 4Kec bootcore (%s, %zu bytes)\n", vol, got);
	prx_secboot_load(PRX_BOOTCORE_HIGH, PRX_BOOTCORE_LOAD, PRX_BOOTCORE_MAX);
	bootcore_started = true;
	if (prx_secboot_wait(1500))
		printf("PRX300: 4Kec bootcore status=0x%08x (continuing)\n",
		       prx_r32(PRX_4KEC_STATUS_REG));
	else
		printf("PRX300: 4Kec bootcore ready\n");
}

static int boot_bank(char bank)
{
	char kvol[16], rvol[16], cmd[64], bootargs[512];
	const char *ethaddr, *machtype, *mtdparts, *mem;
	size_t klen = 0;
	u8 hdr[64];
	u32 hcrc, dsize, dcrc;
	u8 *kbuf = (u8 *)CONFIG_SYS_LOAD_ADDR;

	if (prx_ubi_attach())
		return -EIO;

	snprintf(kvol, sizeof(kvol), "kernel%c", bank);
	snprintf(rvol, sizeof(rvol), "rootfs%c", bank);

	printf("PRX300: reading %s from UBI system_sw...\n", kvol);
	if (prx_ubi_read_vol(kvol, kbuf, 16 * 1024 * 1024, &klen) || klen < 64) {
		printf("PRX300: failed to read %s\n", kvol);
		return -ENOENT;
	}

	/* Verify kernel uImage header & payload CRC before starting bootcore/Linux */
	if (get_unaligned_be32(kbuf) != 0x27051956U) {
		printf("PRX300: %s bad uImage magic\n", kvol);
		return -EINVAL;
	}
	memcpy(hdr, kbuf, 64);
	hcrc = get_unaligned_be32(hdr + 4);
	memset(hdr + 4, 0, 4);
	dsize = get_unaligned_be32(kbuf + 12);
	dcrc = get_unaligned_be32(kbuf + 24);
	if (crc32(0, hdr, 64) != hcrc || dsize > klen - 64 ||
	    crc32(0, kbuf + 64, dsize) != dcrc) {
		printf("PRX300: %s CRC verification failed\n", kvol);
		return -EINVAL;
	}

	launch_bootcore_for_bank(bank);

	ethaddr = env_get("ethaddr") ?: "00:E0:92:00:01:40";
	machtype = env_get("machtype") ?: "PRX126_SFP_PON";
	mtdparts = env_get("mtdparts") ?:
		"mtdparts=nand.0:1m(uboot),256k(ubootconfigA),256k(ubootconfigB),"
		"256k(gphyfirmware),1m(calibration),16m(bootcore),108m(system_sw),-(res)";
	mem = env_get("mem") ?: "1024M";

	snprintf(bootargs, sizeof(bootargs),
		 "ubi.mtd=system_sw,2048 rootfsname=%s earlycon=lantiq,0x16380000 "
		 "console=ttyLTQ0,115200 ethaddr=%s machtype=%s %s mem=%s@512M",
		 rvol, ethaddr, machtype, mtdparts, mem);
	env_set("bootargs", bootargs);

	printf("PRX300: booting Bank %c (%s / %s, %u bytes)\n",
	       bank, kvol, rvol, dsize + 64);

	snprintf(cmd, sizeof(cmd), "bootm 0x%x", CONFIG_SYS_LOAD_ADDR);
	return run_command(cmd, 0);
}

static char select_bank_with_bootcount(void)
{
	const char *act_req = env_get("img_activate");
	char commit = prx_get_commit_bank();
	char active = prx_get_active_bank();
	ulong upg = env_get_ulong("upgrade_available", 10, 0);
	ulong bc = env_get_ulong("bootcount", 10, 0);
	ulong limit = env_get_ulong("bootlimit", 10, 3);
	char bstr[2] = { 0, 0 };

	if (limit == 0 || limit > 10)
		limit = 3;

	/* New trial-boot requested via img_activate=A|B (stock & sysupgrade compatible) */
	if (act_req && (act_req[0] == 'A' || act_req[0] == 'B')) {
		active = act_req[0];
		bstr[0] = active;
		printf("PRX300: trial-boot Bank %c (commit=%c, attempt 1/%lu)\n",
		       active, commit, limit);
		env_set("active_bank", bstr);
		env_set("img_activate", NULL);
		env_set("upgrade_available", "1");
		env_set_ulong("bootcount", 1);
		env_save();
		return active;
	}

	/* Ongoing unconfirmed trial-boot */
	if (upg) {
		bc++;
		if (bc <= limit) {
			printf("PRX300: unconfirmed Bank %c (attempt %lu/%lu)\n",
			       active, bc, limit);
			env_set_ulong("bootcount", bc);
			env_save();
			return active;
		}
		/* Exceeded bootlimit -> automatic rollback to commit_bank */
		printf("PRX300: Bank %c failed %lu times (> bootlimit %lu), rolling back to Bank %c!\n",
		       active, bc - 1, limit, commit);
		bstr[0] = commit;
		env_set("active_bank", bstr);
		env_set("upgrade_available", "0");
		env_set_ulong("bootcount", 0);
		env_save();
		return commit;
	}

	/* Normal committed boot: zero flash writes! */
	return commit;
}

static int do_prxboot(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	const char *mode = argc >= 2 ? argv[1] : "auto";
	char primary, secondary;

	if (!strcmp(mode, "info")) {
		struct prx_ubi_vol_stat st;
		static const char *const vols[] = {
			"kernelA", "rootfsA", "bootcoreA",
			"kernelB", "rootfsB", "bootcoreB", "rootfs_data"
		};
		int i;

		printf("PRX126 U-Boot 2026.10 Status:\n");
		printf("  commit_bank       : %c\n", prx_get_commit_bank());
		printf("  active_bank       : %c\n", prx_get_active_bank());
		printf("  img_activate      : %s\n", env_get("img_activate") ?: "(none)");
		printf("  upgrade_available : %lu\n", env_get_ulong("upgrade_available", 10, 0));
		printf("  bootcount / limit : %lu / %lu\n",
		       env_get_ulong("bootcount", 10, 0),
		       env_get_ulong("bootlimit", 10, 3));
		printf("  lan1-xpcs-mode    : %s\n", env_get("lan1-xpcs-mode") ?: "10G_KR_MODE");
		printf("  ipaddr / netmask  : %s / %s\n",
		       env_get("ipaddr") ?: "192.168.1.1",
		       env_get("netmask") ?: "255.255.255.0");
		if (prx_ubi_attach() == 0) {
			for (i = 0; i < ARRAY_SIZE(vols); i++) {
				prx_ubi_get_vol_stat(vols[i], &st);
				printf("  ubi:%-12s  : %s (res=%u B, data=%u B)\n",
				       vols[i], st.present ? "OK" : "MISSING",
				       st.reserved_bytes, st.data_bytes);
			}
		} else {
			printf("  ubi:system_sw     : ATTACH FAILED\n");
		}
		return CMD_RET_SUCCESS;
	}

	if (!strcmp(mode, "web")) {
		prx_httpd_serve(0);
		return CMD_RET_SUCCESS;
	}

	if (!strcmp(mode, "A") || !strcmp(mode, "B"))
		return boot_bank(mode[0]) ? CMD_RET_FAILURE : CMD_RET_SUCCESS;

	/* Auto mode: check one-shot web trigger first */
	if (env_get_ulong("prx_web_once", 10, 0)) {
		puts("PRX300: prx_web_once=1 detected -> entering Web Failsafe\n");
		env_set("prx_web_once", NULL);
		env_save();
		prx_httpd_serve(0);
		return CMD_RET_SUCCESS;
	}

	/* 3-second Zero-TTL Web Failsafe boot window (honors ipaddr/netmask/gatewayip) */
	if (prx_httpd_serve(3000) == 1)
		return CMD_RET_SUCCESS;

	primary = select_bank_with_bootcount();
	secondary = primary == 'A' ? 'B' : 'A';

	if (boot_bank(primary) == 0)
		return CMD_RET_SUCCESS;

	printf("PRX300: Bank %c failed, falling back to Bank %c...\n", primary, secondary);
	if (boot_bank(secondary) == 0)
		return CMD_RET_SUCCESS;

	puts("PRX300: BOTH Bank A and Bank B failed! Auto-entering HTTP Web Failsafe...\n");
	prx_httpd_serve(0);
	return CMD_RET_FAILURE;
}

U_BOOT_CMD(
	prxboot, 2, 0, do_prxboot,
	"PRX126 dual-bank A/B boot with bootcount, rollback, and Web Failsafe",
	"[auto | A | B | info | web]"
);
