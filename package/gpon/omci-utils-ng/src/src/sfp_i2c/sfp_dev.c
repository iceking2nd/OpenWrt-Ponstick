/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_dev.c — see sfp_dev.h. */
#include "sfp_dev.h"
#include "sfp_io.h"
#include "sfp_i2c.h"            /*@ ERR (W933: the daemon thread's console) */
#include "base/base.h"
#include "gpon/prx300.h"
#include "gpon/saturn.h"
#include <string.h>
#include <stdio.h>
#include <unistd.h>

static int g_fd[2] = { -1, -1 };

struct sfp_ctrl { u32 rc; u32 len; void *pdata; };
_Static_assert(sizeof(struct sfp_ctrl) == 12, "mod_sfp_i2c control block is 12 bytes on o32");
struct sfp_buf { u8 cnt[2]; u8 start[2]; u8 data[640]; u8 pad[4]; };   /* stock's 648-byte stack buffer */

int dev_sfp_fd(int minor)
{
	if (minor < 0 || minor >= 2) return -1;
	if (g_fd[minor] < 0) {
		char path[20];
		snprintf(path, sizeof path, "/dev/sfp_eeprom%d", minor);
		int fd = sio_open(path);
		g_fd[minor] = fd < 0 ? -1 : fd;        /* stock stores open()'s -1 */
	}
	return g_fd[minor];
}

static int sfp_ioctl(int minor, u32 cmd, void *buf, u32 len)
{
	int fd = dev_sfp_fd(minor);
	if (fd < 0) return fd;
	struct sfp_ctrl c = { 0, len, buf };
	int r = sio_ioctl(fd, cmd, &c);
	if (r) {
		ERR("ERROR: ioctl.err = %i, ex.error = %i\n", -1, (int)c.rc);
		return -1;
	}
	return (int)c.rc;
}

/* ONE static 648-byte buffer, never cleared: the driver uses only `count` data bytes, and bytes past them are what
 * stock's uninitialised stack buffer carried too — so no 652-byte memset per call (bench: memset/memcpy were the
 * largest item of the daemon's idle cost). Single-threaded, so one buffer is safe. */
static struct sfp_buf g_b;
int dev_set(int minor, const u8 *data, u32 len, u32 start)
{
	if (saturn_is_active()) {
		if (minor != 0 || !data || start >= 96u || len > 96u - start)
			return -1;
		u8 cur[96], want[96];
		if (saturn_i2c_eeprom_read(0, 0, cur, sizeof cur) != 0)
			return -1;
		memcpy(want, cur, sizeof want);
		memcpy(want + start, data, len);
		return saturn_i2c_a0_write(want, cur, sizeof want) >= 0 ? 0 : -1;
	}
	if (prx300_is_active()) {
		int fd = dev_sfp_fd(minor);
		if (fd < 0) return -1;
		if (start >= 256u) return 0;
		if (start + len > 256u) len = 256u - start;
		ssize_t w = pwrite(fd, data, len, (off_t)start);
		return w == (ssize_t)len ? 0 : -1;
	}
	if (len > sizeof g_b.data) len = sizeof g_b.data;
	memcpy(g_b.data, data, len);
	set_be16(g_b.cnt, len);
	set_be16(g_b.start, start);
	return sfp_ioctl(minor, SFP_NR_SET, &g_b, 644);
}
int dev_get(int minor, u8 *out, u32 len, u32 start)
{
	if (saturn_is_active()) {
		if (minor < 0 || minor >= 2 || !out)
			return -1;
		return saturn_i2c_eeprom_read(minor, start, out, len) == 0 ? 0 : -1;
	}
	if (prx300_is_active()) {
		int fd = dev_sfp_fd(minor);
		if (fd < 0) return -1;
		if (start >= 256u) { memset(out, 0, len); return 0; }
		u32 rlen = (start + len > 256u) ? (256u - start) : len;
		ssize_t r = pread(fd, out, rlen, (off_t)start);
		if (r < 0) return -1;
		if ((u32)r < len) memset(out + r, 0, len - (u32)r);
		return 0;
	}
	set_be16(g_b.cnt, len);
	set_be16(g_b.start, start);
	int r = sfp_ioctl(minor, SFP_NR_GET, &g_b, 644);
	if (r >= 0) memcpy(out, g_b.data, len > 640 ? 640 : len);
	return r;
}
int dev_set8(int minor, u32 off, u8 v) { return dev_set(minor, &v, 1, off); }
int dev_get8(int minor, u32 off, u8 *v) { return v ? dev_get(minor, v, 1, off) : -1; }
int dev_set16(int minor, u32 off, u16 v) { u8 b[2]; set_be16(b, v); return dev_set(minor, b, 2, off); }
int dev_get16(int minor, u32 off, u16 *v)
{
	u8 b[2];
	if (!v) return -1;
	int r = dev_get(minor, b, 2, off);
	if (r >= 0) *v = (u16)(b[0] << 8 | b[1]);
	return r;
}
int dev_get32(int minor, u32 off, u32 *v)
{
	u8 b[4];
	if (!v) return -1;
	int r = dev_get(minor, b, 4, off);
	if (r >= 0) *v = (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
	return r;
}
int dev_masked8(int minor, u32 off, u8 v, u8 mask)
{
	if (saturn_is_active()) return -1;
	u8 p[4];
	set_be16(p, off);
	p[2] = v;
	p[3] = mask;
	return sfp_ioctl(minor, SFP_NR_MASKED_SET, p, 4);
}
int dev_addr_set(int minor, u8 addr)
{
	if (saturn_is_active()) return -1;
	u8 a = addr;
	return sfp_ioctl(minor, SFP_NR_ADDR_SET, &a, 1);
}
int dev_addr_get(int minor, u8 *addr)
{
	if (saturn_is_active()) {
		if (!addr || minor < 0 || minor >= 2) return -1;
		*addr = (minor == 0) ? 0x50u : 0x51u;
		return 0;
	}
	return sfp_ioctl(minor, SFP_NR_ADDR_GET, addr, prx300_is_active() ? 1u : 0u);
}
int dev_current_set(int minor)
{
	if (saturn_is_active()) return 0;
	return sfp_ioctl(minor, SFP_NR_CURRENT_SET, 0, 0);
}
int dev_processing(int on)
{
	if (saturn_is_active()) return 0;
	u8 v = on ? 1 : 0;
	return sfp_ioctl(0, SFP_NR_PROCESSING, &v, 1);
}
int dev_wr_get(int minor, u8 flags[256])
{
	if (saturn_is_active()) return -1;
	set_be16(g_b.cnt, 256);
	set_be16(g_b.start, 0);
	int r = prx300_is_active()
		? sfp_ioctl(minor, SFP_NR_PRX_WR_GET, &g_b, 260u)
		: sfp_ioctl(minor, SFP_NR_WR_GET, &g_b, 644u);
	if (r == 0) memcpy(flags, g_b.data, 256);
	return r;
}
/* the read-presence twin of dev_wr_get (same 648-byte buffer, count 256, start 0); the driver's rd_get does not touch
 * write_pending, so it never changes what poll() reports. SILENT on failure (no stock "ERROR: ioctl" line): it runs once
 * per DDM pass, and the caller publishes a failure as a null state instead. */
int dev_rd_get(int minor, u8 flags[256])
{
	if (saturn_is_active() || prx300_is_active()) return -1;
	int fd = dev_sfp_fd(minor);
	if (fd < 0) return fd;
	set_be16(g_b.cnt, 256);
	set_be16(g_b.start, 0);
	struct sfp_ctrl c = { 0, 644, &g_b };
	if (sio_ioctl(fd, SFP_NR_RD_GET, &c)) return -1;
	if (c.rc == 0) memcpy(flags, g_b.data, 256);
	return (int)c.rc;
}
/*@ TASKS #624 (SFP-WP): the write-protect verbs. The driver bounds start + count to wp[]'s 256 (#FAITHFUL-DEVIATION(sfp_i2c
 * bound)) and answers -3 past it; ctrl.len = the row's size_in (4 for 4/5 — the dead stock2 wrapper @0x403a18 passes 4 too —,
 * 644 for 9 and 10, like the data verbs). */
int dev_wp_range(int minor, bool set, u32 start, u32 count)
{
	if (saturn_is_active()) return -1;
	u8 p[4];
	set_be16(p, count);
	set_be16(p + 2, start);
	return sfp_ioctl(minor, set ? SFP_NR_WP_RANGE_SET : SFP_NR_WP_RANGE_CLEAR, p, 4);
}
int dev_wp_mask_set(int minor, const u8 *mask, u32 count, u32 start)
{
	if (saturn_is_active()) return -1;
	if (count > 256) count = 256;
	memcpy(g_b.data, mask, count);
	set_be16(g_b.cnt, count);
	set_be16(g_b.start, start);
	if (prx300_is_active())
		return sfp_ioctl(minor, SFP_NR_PRX_WP_MASK_SET, &g_b, 260u);
	return sfp_ioctl(minor, SFP_NR_WP_MASK_SET, &g_b, 644);
}
int dev_wp_get(int minor, u8 wp[256])
{
	if (saturn_is_active()) return -1;
	int fd = dev_sfp_fd(minor);
	if (fd < 0) return fd;
	set_be16(g_b.cnt, 256);
	set_be16(g_b.start, 0);
	struct sfp_ctrl c = { 0, prx300_is_active() ? 260u : 644u, &g_b };
	u32 cmd = prx300_is_active() ? SFP_NR_PRX_WP_MASK_GET : SFP_NR_WP_MASK_GET;
	if (sio_ioctl(fd, cmd, &c)) return -1;
	if (c.rc == 0) memcpy(wp, g_b.data, 256);
	return (int)c.rc;
}
void dev_close_all(void)
{
	for (int i = 0; i < 2; i++) if (g_fd[i] >= 0) { sio_close(g_fd[i]); g_fd[i] = -1; }
}

struct fio { s32 error; u32 length; void *p_data; } __attribute__((packed));
int dev_fio(int fd, u32 cmd, void *buf, u32 len)
{
	if ((cmd >> 29) == 2 && buf) memset(buf, 0, len);
	struct fio x = { 0, len, buf };
	int r = sio_ioctl(fd, cmd, &x) < 0 ? -1 : 0;
	return x.error < r ? x.error : r;
}

/* ------------------------------------------------------------------------------------ -t / Realtime Values */
void sfp_print_values(const char *name, bool raw, const u16 v[5])
{
	if (name) OUT("%s:\n", name);
	if (raw) {
		OUT("Temperature:\t0x%04X\n", v[0]);
		OUT("Vcc:\t\t0x%04X\n", v[1]);
		OUT("TX Bias:\t0x%04X\n", v[2]);
		OUT("TX Power:\t0x%04X\n", v[3]);
		OUT("RX Power:\t0x%04X\n", v[4]);
		return;
	}
	/*@ stock's float path: t = (s16)raw * 2^-8f, vcc = raw / 10000.0f, bias = raw / 500.0f, mW = raw / 10000.0f, each printed
	 * "% 3.Nf"; dBm = (float)(log10((double)mW) * 10.0), "%.2f". TASKS #617: the first four print through sfp_fmt_tval, the
	 * integer formatters that give uClibc's exact text of the same raw word (test/fp_diff.py, all 65 536 inputs against stock2's
	 * own libc); the dBm is sfp_fmt_dbm, musl's log10 + "%.2f" (SFP-MUSL-FLOAT, sfp_flt.h). */
	char a[32], b[32];
	sfp_fmt_tval(a, sizeof a, 0, v[0]);
	OUT("Temperature:\t%sC\n", a);
	sfp_fmt_tval(a, sizeof a, 1, v[1]);
	OUT("Vcc:\t\t%sV\n", a);
	sfp_fmt_tval(a, sizeof a, 2, v[2]);
	OUT("TX Bias:\t%smA\n", a);
	sfp_fmt_tval(a, sizeof a, 1, v[3]);
	sfp_fmt_dbm(b, sizeof b, v[3]);
	OUT("TX Power:\t%smW (%sdBm)\n", a, b);
	sfp_fmt_tval(a, sizeof a, 1, v[4]);
	sfp_fmt_dbm(b, sizeof b, v[4]);
	OUT("RX Power:\t%smW (%sdBm)\n", a, b);
}

/* fn_403860: A2[0..39] de-interleaved into thr[4][5] (HA, LA, HW, LW) x (temp, vcc, bias, txp, rxp) */
int sfp_read_thresholds(u16 thr[4][5])
{
	u8 b[40];
	memset(thr, 0, 40);
	if (dev_get(1, b, 40, 0) < 0) return -1;
	for (int q = 0; q < 5; q++)
		for (int k = 0; k < 4; k++) thr[k][q] = (u16)(b[q * 8 + k * 2] << 8 | b[q * 8 + k * 2 + 1]);
	return 0;
}
