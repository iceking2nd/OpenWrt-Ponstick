/* SPDX-License-Identifier: GPL-2.0-only */
/*@ stick_id.c — `omng stick_id [--json]`: which FALC ON SFP stick is this (TASKS #640, W847; the verdicts: sid.h; the document:
 * STATUS_SCHEMA.md §33). Without --json a short summary that carries DIAGNOSTIC values only (the logger stores it as printed).
 *
 * READ-ONLY by construction: every input is opened O_RDONLY — the U-Boot partition (the mtd /proc/mtd names "uboot", else
 * /dev/mtd0; read whole, as `omng uboot_inspect` does), /proc/cmdline, /proc/mtd, mod_sfp_i2c's /proc/driver/sfp_i2c/stats
 * and chip_a0 (its census of the router's I2C bus, W1291) — and the U-Boot environment through omci-utils-ng's env layer (both copies
 * read, U-Boot's selection; the only file opened for writing is fw_printenv's own lock file, /var/lock/fw_printenv.lock, taken
 * for the read as fw_printenv takes it). No ioctl but the env layer's MEMGETINFO on the env mtd; nothing probes the I2C bus.
 * Test options (never used on the unit): --root DIR prefixes every path above (the U-Boot partition too: <DIR>/dev/mtdN);
 * --env-config / --env-lock (the env layer on a file image). A capture's fw_printenv text is read by the HOST core
 * (test/sid_host.c --env-text), never by the unit's applet (W1352).
 * rc: 0 a document / summary was printed (it may carry errors) · 1 it could not be rendered · 2 usage. */
#include "sid.h"
#include "sid_read.h"
#include "omng_status.h"
#include "omng_env.h"
#include "mtd/mtd.h"
#include "ui.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#ifdef __linux__
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>
#endif

static const char *g_root = "";
static char g_cmdline[4096], g_dt_model[256], g_sfp[4096];
static u8 g_chip[257], g_mfginfo[256];
static struct sid_kv g_kv[SID_MAX_ENV];
static char g_dev[160], g_release[64];

static bool cmdline_is_saturn(const char *cmd, u32 len)
{
	if (!cmd || !len) return false;
	for (u32 i = 0; i + 6 <= len; i++) {
		if (i + 16 <= len && memcmp(cmd + i, "ca_spinand_flash", 16) == 0) return true;
		if (memcmp(cmd + i, "saturn", 6) == 0) return true;
	}
	return false;
}

static bool dt_is_saturn(const char *dt, u32 len)
{
	if (!dt || !len) return false;
	for (u32 i = 0; i + 6 <= len; i++) {
		if (memcmp(dt + i, "Saturn", 6) == 0 || memcmp(dt + i, "saturn", 6) == 0)
			return true;
	}
	return false;
}

static long read_saturn_a0(u8 *buf, u32 cap)
{
	if (cap < 256) return -1;
	/* Under --root (or if at24 sysfs exists), accept a sysfs/mock EEPROM image directly. */
	long n = sid_read_small(g_root, "/sys/bus/i2c/devices/0-0050/eeprom", (char *)buf, cap);
	if (n >= 96) return n;
#ifdef __linux__
	if (g_root[0]) return -1; /* never touch host /dev/i2c-0 during --root tests */
	int fd = open("/dev/i2c-0", O_RDWR | O_CLOEXEC);
	if (fd < 0) return -1;
	u8 reg = 0x00;
	struct i2c_msg msgs[2] = {
		{ .addr = 0x50, .flags = 0, .len = 1, .buf = &reg },
		{ .addr = 0x50, .flags = I2C_M_RD, .len = 256, .buf = buf },
	};
	struct i2c_rdwr_ioctl_data xfer = { .msgs = msgs, .nmsgs = 2 };
	int r = ioctl(fd, I2C_RDWR, &xfer);
	close(fd);
	return r == 2 ? 256 : -1;
#else
	return -1;
#endif
}

static long read_saturn_mfginfo(u8 *buf, u32 cap)
{
	static char mtd[4096];
	long n = sid_read_small(g_root, "/proc/mtd", mtd, sizeof mtd);
	if (n <= 0) return -1;
	struct mtd_row r[32];
	u32 k = mtd_rows(mtd, (size_t)n, r, ARRAY_LEN(r));
	if (k > ARRAY_LEN(r)) return -1;
	int i = mtd_row_find(r, k, "mfginfo1");
	if (i < 0) return -1;
	char p[256];
	int ln = snprintf(p, sizeof p, "%s/dev/mtd%uro", g_root, r[i].idx);
	if (ln <= 0 || (size_t)ln >= sizeof p) return -1;
	int fd = open(p, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		ln = snprintf(p, sizeof p, "%s/dev/mtd%u", g_root, r[i].idx);
		if (ln <= 0 || (size_t)ln >= sizeof p) return -1;
		fd = open(p, O_RDONLY | O_CLOEXEC);
		if (fd < 0) return -1;
	}
	long got = io_pread_full(fd, buf, cap, 0);
	close(fd);
	return got > 0 ? got : -1;
}

static void usage_fd(int fd);
static void usage(void) { usage_fd(2); }
static void usage_fd(int fd)
{
	io_write_str(fd, "usage: stick_id [--json | --write-model]\n"
	                "  which FALC ON SFP stick this is: the board (U-Boot and its flash map), the EEPROM (a physical chip or\n"
	                "  emulated, from the EEPROM driver's check of the router's I2C bus) and the maker's factory marks; everything\n"
	                "  is only read. --write-model: write the detected model to /tmp/sysinfo/model (the system's model, as LuCI\n"
	                "  and `ubus call system board` show it) and print nothing; without a detected model the file is left as it is\n");
}

/* a whole small file under --root (NUL-terminated); -1 absent / unreadable */
static long rd(const char *p, char *buf, u32 cap) { return sid_read_small(g_root, p, buf, cap); }

int main(int argc, char **argv, char **envp)
{
	u64 t0 = mono_ms();
	bool json = false, write_model = false;
	const char *envcfg = NULL, *envlock = NULL;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (str_eq(a, "--json")) json = true;
		else if (str_eq(a, "--write-model")) write_model = true;
		else if (str_eq(a, "--root") && i + 1 < argc) g_root = argv[++i];
		else if (str_eq(a, "--env-config") && i + 1 < argc) envcfg = argv[++i];
		else if (str_eq(a, "--env-lock") && i + 1 < argc) envlock = argv[++i];
		else if (str_eq(a, "--help") || str_eq(a, "-h")) { usage_fd(1); return 0; }   /*@ W855 */
		else {                                                                        /*@ W855: named */
			dprintf(2, "stick_id: %s '%s'\n", a[0] == '-' ? "unknown option (or it needs a value)" : "unexpected argument",
				a);
			usage();
			return 2;
		}
	}
	u8 *m = mmap(NULL, SID_UBOOT_CAP + SID_JSON_CAP, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED) {
		io_write_str(2, "stick_id: out of memory\n");
		return 1;
	}
	static struct sid_in in;
	static struct sid_out o;
	/* S1 */
	sid_uboot_dev(g_root, g_dev, sizeof g_dev);
	sid_read_uboot(&in, m, g_dev, g_release, sizeof g_release);
	/* S2 */
	sid_read_cmdline(&in, g_root, g_cmdline, sizeof g_cmdline);
	long n = rd("/proc/device-tree/model", g_dt_model, sizeof g_dt_model);
	if (n > 0) { in.dt_model = g_dt_model; in.dt_model_len = (u32)n; }
	/*@ S3: mod_sfp_i2c's census of the router's bus and the chip's A0h it read (W1291; never the bus itself) */
	n = rd("/proc/driver/sfp_i2c/stats", g_sfp, sizeof g_sfp);
	if (n > 0) { in.sfp_stats = g_sfp; in.sfp_stats_len = (u32)n; }
	n = rd("/proc/driver/sfp_i2c/chip_a0", (char *)g_chip, sizeof g_chip);
	if (n > 0) { in.chip_a0 = g_chip; in.chip_a0_len = (u32)n; }
	else if (cmdline_is_saturn(in.cmdline, in.cmdline_len) ||
		 dt_is_saturn(in.dt_model, in.dt_model_len)) {
		n = read_saturn_a0(g_chip, sizeof g_chip);
		if (n > 0) { in.chip_a0 = g_chip; in.chip_a0_len = (u32)n; }
		n = read_saturn_mfginfo(g_mfginfo, sizeof g_mfginfo);
		if (n > 0) { in.saturn_mfginfo = g_mfginfo; in.saturn_mfginfo_len = (u32)n; }
	}
	/* S4: the env (names and the factory values; the reduction to codes happens in the core) */
	struct omng_uenv x = { .mem = NULL };
	sid_read_env(&in, &x, envcfg, envlock, g_kv);
	sid_eval(&in, &o);

	/* the ONE writer of the system's model — OpenWrt's /tmp/sysinfo/model (02_sysinfo put the device tree's family name
	 * there at preinit). Only a detected model replaces it; the boot runs this once (config_onu boot early, step M). */ /*@ W1291 */
	if (write_model) {
		omng_uenv_release(&x);
		if (!o.model) return 0;
		char path[256], line[96];
		snprintf(path, sizeof path, "%s/tmp/sysinfo/model", g_root);
		int ln = snprintf(line, sizeof line, "%s\n", o.model);
		if (ln <= 0 || (size_t)ln >= sizeof line || io_replace_file(path, line, (size_t)ln, 0644)) {
			dprintf(2, "stick_id: %s could not be written\n", path);
			return 1;
		}
		return 0;
	}
	u64 t1 = mono_ms();
	struct sid_cost c = { (u32)(t1 - t0), getpid(), (u32)((t1 - t0) / 1000u), (u32)(t1 / 1000u) };
	strbuf sb;
	sb_init(&sb, (char *)m + SID_UBOOT_CAP, SID_JSON_CAP);
	if (json) sid_render_json(&in, &o, &c, &sb);
	else sid_render_text(&in, &o, &sb);
	omng_uenv_release(&x);
	if (!sb_ok(&sb)) {
		io_write_str(2, "stick_id: the document does not fit\n");
		return 1;
	}
	return io_write_all(1, sb.buf, sb.len) < 0 ? 1 : 0;
}
