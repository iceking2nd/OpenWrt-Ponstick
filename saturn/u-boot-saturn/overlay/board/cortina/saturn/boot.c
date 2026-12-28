// SPDX-License-Identifier: GPL-2.0+
/* XS-010S-Q fixed partitions. Never interpret stored environment as code. */
#include <config.h>
#include <command.h>
#include <env.h>
#include <hang.h>
#include <net.h>
#include <stdio.h>
#include <time.h>
#include <vsprintf.h>
#include <asm/unaligned.h>
#include <linux/kernel.h>
#include <linux/libfdt.h>
#include <linux/string.h>
#include <lzma/LzmaTools.h>
#include <u-boot/crc.h>
#include "boot.h"

#define IMAGE ((u8 *)CONFIG_SYS_LOAD_ADDR)
#ifdef CONFIG_SATURN_BL33
#define KERNEL ((u8 *)0x80010000)
#else
#define KERNEL ((u8 *)0xa0010000)
#endif
#define FDT ((void *)0xa2c00000)
#define FDT_CAP 0x20000U
#define MAX_KERNEL 0x600000U
#define MAX_ROOT 0x1000000U
#define LOAD 0x80010000U
#define ENVA ((u8 *)0xa2900000)
#define ENVB (ENVA + ERASE_SIZE)
#define ROOT (ENVB + ERASE_SIZE)

static const u32 offsets[] = {
	0, 4, 5, 6, 12, 52, 53, 59, 99, 119, 120, 121, 122, 124
};
static const char *const labels[] = {
	"ssb", "uboot-env", "DtbA", "KernelA", "RootfsA", "DtbB",
	"KernelB", "RootfsB", "Userdata", "mfginfo1", "mfginfo2", "uboot-env2",
	"uboot2"
};

static bool prop(int node, const char *name, const char *expect)
{
	int n;
	const char *p = fdt_getprop(FDT, node, name, &n);

	return p && n == strlen(expect) + 1 && !memcmp(p, expect, n);
}

static bool board_dtb(void)
{
	int ctrl, chip, parts, part, i = 0;

	if (fdt_check_full(FDT, FDT_CAP) ||
	    !prop(0, "model", "Cortina Access Saturn SFP+") ||
	    fdt_node_check_compatible(FDT, 0, "rtk,sheipa"))
		return false;
	ctrl = fdt_node_offset_by_compatible(FDT, -1, "cortina,ca-qspi");
	if (ctrl < 0)
		return false;
	chip = fdt_subnode_offset(FDT, ctrl, "spi-nand@0");
	if (chip < 0)
		return false;
	parts = fdt_subnode_offset(FDT, chip, "partitions");
	if (parts < 0 || !prop(parts, "compatible", "fixed-partitions"))
		return false;
	fdt_for_each_subnode(part, FDT, parts) {
		int n;
		const fdt32_t *reg = fdt_getprop(FDT, part, "reg", &n);

		if (i >= ARRAY_SIZE(labels) || !prop(part, "label", labels[i]) ||
		    !reg || n != 8 || fdt32_to_cpu(reg[0]) != offsets[i] << 20 ||
		    fdt32_to_cpu(reg[1]) != (offsets[i + 1] - offsets[i]) << 20)
			return false;
		i++;
	}
	return i == 12 || i == ARRAY_SIZE(labels);
}

static const char *variable(const char *key)
{
	const char *p = (char *)ENVA + 5, *limit = (char *)ENVA + ERASE_SIZE;
	const char *found = NULL;
	size_t n = strlen(key);

	while (p < limit && *p) {
		const char *end = memchr(p, 0, limit - p);

		if (!end)
			return NULL;
		if (end - p > n && p[n] == '=' && !memcmp(p, key, n)) {
			if (found)
				return NULL;
			found = p + n + 1;
		}
		p = end + 1;
	}
	return p < limit ? found : NULL;
}

static int selected(void)
{
	const char *cmd, *args;
	int slot;

	if (flash_read(0x400000, ENVA, ERASE_SIZE) ||
	    flash_read(0x7900000, ENVB, ERASE_SIZE) ||
	    memcmp(ENVA, ENVB, 4) || memcmp(ENVA + 5, ENVB + 5, ERASE_SIZE - 5) ||
	    crc32(0, ENVA + 5, ERASE_SIZE - 5) != get_unaligned_le32(ENVA))
		return -1;
	cmd = variable("bootcmd");
	args = variable("more_args");
	if (!cmd)
		return -1;
	if (!strncmp(cmd, "run uboot2 || ", 14))
		cmd += 14;
	for (slot = 0; slot < 2; slot++) {
		char line[128], prefix[80];
		int digit = slot ? 7 : 4;

		snprintf(line, sizeof(line), "run setparts process%d setbootargs setdtbargs b", slot);
		snprintf(prefix, sizeof(prefix), "root=/dev/mtdblock%d rootfstype=", digit);
		if (!strcmp(cmd, line) && args && !strncmp(args, prefix, strlen(prefix)))
			return slot;
		/* The external Nokia installer commits an explicit bootargs line. */
		snprintf(line, sizeof(line), "run setparts && setenv bootargs console=ttyS0,115200 %s", prefix);
		if (!strncmp(cmd, line, strlen(line)))
			return slot;
	}
	return -1;
}

static const char *root_type(int slot)
{
	u32 blocks;
	u64 bytes;

	if (flash_read(offsets[4 + 3 * slot] << 20, ROOT, NAND_PAGE))
		return NULL;
	blocks = get_unaligned_le32(ROOT + 1060);
	bytes = get_unaligned_le64(ROOT + 40);
	if (get_unaligned_le32(ROOT + 1024) == 0xe0f5e1e2 &&
	    ROOT[1036] == 12 && blocks && blocks <= MAX_ROOT / 4096)
		return "erofs";
	if (!memcmp(ROOT, "hsqs", 4) && bytes >= 96 && bytes <= MAX_ROOT &&
	    get_unaligned_le16(ROOT + 28) == 4)
		return "squashfs";
	return NULL;
}

/* Validate the 64-byte header before using its length for NAND reads. */
static u32 image_size(void)
{
	u8 header[64];
	u32 size = get_unaligned_be32(IMAGE + 12);

	memcpy(header, IMAGE, 64);
	memset(header + 4, 0, 4);
	if (get_unaligned_be32(header) != 0x27051956 ||
	    crc32(0, header, 64) != get_unaligned_be32(IMAGE + 4) ||
	    get_unaligned_be32(header + 28) != 0x05050203 ||
	    get_unaligned_be32(header + 16) != LOAD ||
	    size <= 13 || size > MAX_KERNEL - 64)
		return 0;
	return size + 64;
}

static int read_slot(int slot, bool network, const char **fs)
{
	u32 dt = offsets[2 + 3 * slot] << 20, n;

	*fs = root_type(slot);
	if (!*fs || flash_read(dt, FDT, NAND_PAGE))
		return -1;
	n = fdt_totalsize(FDT);
	if (n < sizeof(struct fdt_header) || n > FDT_CAP ||
	    (n > NAND_PAGE && flash_read(dt + NAND_PAGE, FDT + NAND_PAGE,
					 ALIGN(n, NAND_PAGE) - NAND_PAGE)))
		return -1;
	if (network)
		return 0;
	if (flash_read(dt + 0x100000, IMAGE, NAND_PAGE))
		return -1;
	n = image_size();
	if (!n || (n > NAND_PAGE && flash_read(dt + 0x100000 + NAND_PAGE,
			IMAGE + NAND_PAGE, ALIGN(n, NAND_PAGE) - NAND_PAGE)))
		return -1;
	return 0;
}

static int prepare_fdt(int slot, const char *fs, u32 initrd, u32 end)
{
	int chosen;
	char line[96];

	if (!board_dtb() || fdt_open_into(FDT, FDT, FDT_CAP))
		return -1;
	chosen = fdt_path_offset(FDT, "/chosen");
	if (chosen < 0)
		return -1;
	if (initrd) {
		strcpy(line, "console=ttyS0,115200 rdinit=/init board=saturn");
		if (fdt_setprop_u32(FDT, chosen, "linux,initrd-start", initrd) ||
		    fdt_setprop_u32(FDT, chosen, "linux,initrd-end", end))
			return -1;
	} else {
		fdt_delprop(FDT, chosen, "linux,initrd-start");
		fdt_delprop(FDT, chosen, "linux,initrd-end");
		snprintf(line, sizeof(line),
			 "console=ttyS0,115200 root=/dev/mtdblock%d rootfstype=%s ro board=saturn",
			 slot ? 7 : 4, fs);
	}
	if (fdt_setprop_string(FDT, chosen, "bootargs", line) || fdt_pack(FDT))
		return -1;
	puts(line);
	puts("\n");
	return 0;
}

#ifdef CONFIG_SATURN_BL33
/* Both selectors may be unaligned and must occur exactly once each. */
static bool selectors(u32 size, char slot, char fs)
{
	static const char root[] = "SATURN_MTDROOT=";
	static const char type[] = "SATURN_ROOTFS=";
	const u8 *p = KERNEL, *end = KERNEL + size;
	bool have_root = false, have_type = false;

	while (end - p >= sizeof(type)) {
		p = memchr(p, 'S', end - p - sizeof(type) + 1);
		if (!p)
			break;
		if (end - p >= sizeof(root) && !memcmp(p, root, sizeof(root) - 1)) {
			if (have_root || p[sizeof(root) - 1] != slot)
				return false;
			have_root = true;
		} else if (!memcmp(p, type, sizeof(type) - 1)) {
			if (have_type || p[sizeof(type) - 1] != fs)
				return false;
			have_type = true;
		}
		p++;
	}
	return have_root && have_type;
}
#else
static bool marker(const char *prefix, u32 size, char value)
{
	u32 i, n = strlen(prefix);
	bool found = false;

	for (i = 0; i + n < size; i++) {
		if (KERNEL[i] != *prefix || memcmp(KERNEL + i, prefix, n))
			continue;
		if (found || KERNEL[i + n] != value)
			return false;
		found = true;
	}
	return found;
}

#endif

static int launch(int slot, const char *fs, u32 received)
{
	u32 len = image_size(), entry = get_unaligned_be32(IMAGE + 20);
	u32 size = get_unaligned_le32(IMAGE + 69), initrd = 0;
	bool ram = slot < 0;
	SizeT out = size;
	char name[32] = {0};
#ifdef CONFIG_SATURN_BL33
	ulong start = get_timer(0), crc_ms, unpack_ms;
#endif

	if (!len || (received && (received < len || (!ram && received != len))) ||
	    !size || size > 0xf00000 || get_unaligned_le32(IMAGE + 73) ||
	    entry < LOAD || entry - LOAD >= size || (entry & 3) ||
	    crc32(0, IMAGE + 64, len - 64) != get_unaligned_be32(IMAGE + 24)) {
		puts("Invalid kernel header, length or CRC\n");
		return -1;
	}
#ifdef CONFIG_SATURN_BL33
	crc_ms = get_timer(start);
#endif
	if (!received) {
		snprintf(name, sizeof(name), "Saturn-%c mtdblock%d%s",
			 'A' + slot, slot ? 7 : 4, *fs == 'e' ? " erofs" : "");
		if (memcmp(IMAGE + 32, name, sizeof(name))) {
			puts("Slot or rootfs mismatch\n");
			return -1;
		}
	}
	if (ram) {
		u32 start = ALIGN(len, 8), dtlen;

		if (received < start + sizeof(struct fdt_header))
			return -1;
		dtlen = fdt_totalsize(IMAGE + start);
		if (dtlen < sizeof(struct fdt_header) || dtlen > FDT_CAP ||
		    dtlen > received - start)
			return -1;
		memcpy(FDT, IMAGE + start, dtlen);
		initrd = ALIGN(start + dtlen, 4096);
		if (received < initrd + 110 || memcmp(IMAGE + initrd, "070701", 6))
			return -1;
		initrd += CONFIG_SYS_LOAD_ADDR & 0x1fffffff;
	}
	if (prepare_fdt(slot, fs, initrd, (CONFIG_SYS_LOAD_ADDR & 0x1fffffff) + received)) {
		puts("Invalid Saturn DTB or partition map\n");
		return -1;
	}
	puts("Checking Linux image...\n");
#ifdef CONFIG_SATURN_BL33
	start = get_timer(0);
	if (lzmaBuffToBuffDecompress(KERNEL, &out, IMAGE + 64, len - 64) || out != size) {
		puts("LZMA or kernel selector mismatch\n");
		return -1;
	}
	unpack_ms = get_timer(start);
	start = get_timer(0);
	if (!selectors(size, received ? '?' : slot ? '7' : '4',
		       received ? '?' : *fs == 'e' ? 'E' : 'S')) {
#else
	if (lzmaBuffToBuffDecompress(KERNEL, &out, IMAGE + 64, len - 64) ||
	    out != size ||
	    !marker("SATURN_MTDROOT=", size, received ? '?' : slot ? '7' : '4') ||
	    !marker("SATURN_ROOTFS=", size, received ? '?' : *fs == 'e' ? 'E' : 'S')) {
#endif
		puts("LZMA or kernel selector mismatch\n");
		return -1;
	}
#ifdef CONFIG_SATURN_BL33
	printf("BL33 CRC %lu ms, LZMA %lu ms, selectors %lu ms\n",
	       crc_ms, unpack_ms, get_timer(start));
#endif
	saturn_quiesce();
	printf("Linux UHI entry=%08x fdt=82c00000\n", entry);
#ifdef CONFIG_SATURN_BL33
	saturn_cctl(0x200);
#endif
	saturn_cctl(2);
	((void (*)(int, u32, u32, u32))entry)(-2, 0x82c00000, 0, 0);
	hang();
}

#ifdef CONFIG_SATURN_BL33
int saturn_selected_slot(void)
{
	return selected();
}

const char *saturn_root_type(int slot)
{
	return root_type(slot);
}

int saturn_commit_slot(int slot, const char *fs, bool upgrade_flag)
{
	const char *cur = env_get("bootcmd");
	const char *u2 = env_get("uboot2");
	bool chain = (cur && !strncmp(cur, "run uboot2 || ", 14)) ||
		     (u2 && *u2);
	char cmd[128], args[64];

	if (slot != 0 && slot != 1)
		return -EINVAL;
	if (!fs || (strcmp(fs, "erofs") && strcmp(fs, "squashfs")))
		return -EINVAL;
	snprintf(cmd, sizeof(cmd), "%srun setparts process%d setbootargs setdtbargs b",
		 chain ? "run uboot2 || " : "", slot);
	snprintf(args, sizeof(args), "root=/dev/mtdblock%d rootfstype=%s",
		 slot ? 7 : 4, fs);
	env_set("bootcmd", cmd);
	env_set("more_args", args);
	env_set("upgrade_available", upgrade_flag ? "1" : "0");
	env_set("bootcount", "0");
	return env_save();
}
#endif

static int slotboot(struct cmd_tbl *cmd, int flag, int argc, char *const argv[])
{
	bool network = !strcmp(cmd->name, "netboot");
	bool automatic;
	int slot, ret, tries;
#ifdef CONFIG_SATURN_BL33
	bool checked_bc = false;
#endif

	if (argc != (network ? 4 : 2))
		return CMD_RET_USAGE;
	automatic = !network && !strcmp(argv[1], "auto");
	if (!strcmp(argv[1], "A"))
		slot = 0;
	else if (!strcmp(argv[1], "B"))
		slot = 1;
	else if (automatic || (network && !strcmp(argv[1], "ram")))
		slot = -1;
	else
		return CMD_RET_USAGE;
	saturn_cctl(0x200);
#ifdef CONFIG_SATURN_BL33
	if (automatic) {
		if (env_get_ulong("web_rescue", 10, 0)) {
			env_set("web_rescue", NULL);
			env_save();
			saturn_httpd(0);
		} else {
			ulong wait_s = env_get_ulong("web_wait", 10, 3);

			if (wait_s > 30)
				wait_s = 30;
			if (wait_s > 0)
				saturn_httpd((int)wait_s * 1000);
		}
	}
#endif
	if (network) {
		if (saturn_fetch(3, argv + 1))
			return CMD_RET_FAILURE;
		if (slot < 0)
			return launch(slot, NULL, net_boot_file_size) ? CMD_RET_FAILURE : 0;
	}
	for (tries = automatic ? 2 : 1; tries; tries--, slot ^= 1) {
		const char *fs = NULL;

		if (flash_open())
			return CMD_RET_FAILURE;
		if (slot < 0)
			slot = selected();
		if (slot < 0) {
			flash_close();
			puts("No mirrored explicit slot; choose A or B manually\n");
			return CMD_RET_FAILURE;
		}
#ifdef CONFIG_SATURN_BL33
		if (automatic && !checked_bc) {
			checked_bc = true;
			if (env_get_ulong("upgrade_available", 10, 0) == 1) {
				ulong count = env_get_ulong("bootcount", 10, 0);
				ulong limit = env_get_ulong("bootlimit", 10, 3);

				if (!limit)
					limit = 3;
				if (count >= limit) {
					int other = slot ^ 1;
					const char *ofs = root_type(other);

					flash_close();
					if (ofs) {
						printf("Bootcount %lu >= %lu: rolling back slot %c -> %c\n",
						       count, limit, 'A' + slot, 'A' + other);
						if (!saturn_commit_slot(other, ofs, false))
							slot = other;
					} else {
						printf("Bootcount %lu >= %lu, but slot %c has no valid rootfs\n",
						       count, limit, 'A' + other);
					}
					if (flash_open())
						return CMD_RET_FAILURE;
				} else {
					flash_close();
					count++;
					env_set_ulong("bootcount", count);
					if (env_save())
						puts("Warning: failed to persist bootcount\n");
					printf("Boot attempt %lu/%lu on slot %c\n",
					       count, limit, 'A' + slot);
					if (flash_open())
						return CMD_RET_FAILURE;
				}
			}
		}
#endif
		printf("Checking slot %c\n", 'A' + slot);
		ret = read_slot(slot, network, &fs);
		if (flash_close())
			return CMD_RET_FAILURE;
		if (!ret)
			launch(slot, fs, network ? net_boot_file_size : 0);
		printf("Rejected slot %c\n", 'A' + slot);
	}
#ifdef CONFIG_SATURN_BL33
	if (automatic && env_get_ulong("web_failsafe", 10, 1)) {
		puts("Both slots failed; entering Web Failsafe\n");
		saturn_httpd(0);
	}
#endif
	return CMD_RET_FAILURE;
}

static int nandinfo(struct cmd_tbl *cmd, int flag, int argc, char *const argv[])
{
	int slot;

	if (flash_open())
		return CMD_RET_FAILURE;
	slot = selected();
	if (slot >= 0)
		printf("Mirrored next slot %c\n", 'A' + slot);
	else
		puts("Unknown or inconsistent boot selection\n");
	return flash_close() || slot < 0 ? CMD_RET_FAILURE : 0;
}

U_BOOT_CMD(nandinfo, 1, 0, nandinfo, "identify flash and read mirrored boot selection", "");
U_BOOT_CMD(slotboot, 2, 0, slotboot, "boot an OpenWrt slot", "A|B|auto");
U_BOOT_CMD(netboot, 4, 0, slotboot, "boot a verified TFTP image", "A|B|ram filename crc32");
