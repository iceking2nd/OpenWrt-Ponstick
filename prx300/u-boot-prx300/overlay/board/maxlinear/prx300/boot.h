/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef PRX300_BOOT_H
#define PRX300_BOOT_H

#include <linux/types.h>
#include <stdbool.h>

#define PRX_SPL_SIZE		0xf800U		/* 62 KiB vendor SPL in mtd0 */
#define PRX_MTD0_SIZE		0x100000U	/* 1 MiB mtd0 (uboot) */
#define PRX_MAX_UBOOT_UIMG	(PRX_MTD0_SIZE - PRX_SPL_SIZE)
#define PRX_MIN_KERNEL_VOL	(6U * 1024U * 1024U)
#define PRX_MIN_ROOTFS_VOL	(10U * 1024U * 1024U)
#define PRX_UPLOAD_BUF		((u8 *)0x84000000UL)	/* 64 MiB+ safe RAM window */
#define PRX_MAX_UPLOAD		(48U * 1024U * 1024U)
#define PRX_BOOTCORE_LOAD	0xa0400000UL
#define PRX_BOOTCORE_HIGH	0x88000000UL
#define PRX_BOOTCORE_MAX	0x00800000UL

/* Watchdog & net helpers */
void prx300_wdt_stop(void);
void prx300_wdt_start(u32 seconds);
void prx300_eth_reinit_xpcs(void);

/* 4Kec bootcore launch */
int prx_secboot_load(u32 high_addr, ulong ddr_addr, u32 size);
int prx_secboot_wait(u32 timeout_ms);

/* UBI & flash helpers */
struct prx_ubi_vol_stat {
	bool present;
	u32 reserved_bytes;
	u32 data_bytes;
};

int prx_ubi_attach(void);
void prx_ubi_get_vol_stat(const char *name, struct prx_ubi_vol_stat *st);
int prx_ubi_read_vol(const char *name, void *buf, size_t max_len, size_t *out_len);
int prx_flash_sysupgrade(const u8 *buf, u32 len, char target_bank,
			 char *log, size_t log_sz);
int prx_flash_fullimage(const u8 *buf, u32 len, char target_bank,
			char *log, size_t log_sz);
int prx_flash_uboot(const u8 *buf, u32 len, char *log, size_t log_sz);
int prx_reset_rootfs_data(char *log, size_t log_sz);

/* Boot & Web Failsafe */
char prx_get_active_bank(void);
char prx_get_commit_bank(void);
int prx_set_active_bank(char bank);
int prx_httpd_serve(u32 window_ms);

#endif /* PRX300_BOOT_H */
