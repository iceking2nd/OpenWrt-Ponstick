/* SPDX-License-Identifier: GPL-2.0-only */
/*@ ngd_drv.c — omci_ngd's device handles (contract: ngd_drv.h). W486, task #452 step 2d. */
#include "ngd_drv.h"
#include "base/base.h"
#include "io/io.h"
#include "mono/mono.h"
#include "gpon/gpon.h"
#include "gpon/prx300.h"
#include "gpon/saturn.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/eventfd.h>

#ifndef NGD_SANDBOX
/* ======================================================================================== the real devices */
/*@ optic event ioctls, 7.5.1 (drv_optic_event_interface.h; oracle optic_ioctl @0x1b798: type 0xdc, nr < 5,
 * nr 0 = FIFO read, 1 = enable (length must be 4, value 1 = OPTIC_ENABLE), 2 = read the flag back) */
#define NGD_FIO_OPTIC_EVENT_FIFO MIPS_IOR(220, 0, 12)
#define NGD_FIO_OPTIC_EVENT_SET  MIPS_IOW(220, 1, 4)
#define NGD_FIO_OPTIC_EVENT_GET  MIPS_IOR(220, 2, 4)

static int g_prx300_fd[4] = { -1, -1, -1, -1 }; /* 0,2=ONU (ev,live), 1,3=OPTIC (ev,live) */
static u32 g_prx300_mask[4] = { 0, 0, 0, 0 };

static int ngd_prx300_slot(int fd)
{
	if (fd < 0) return -1;
	for (int i = 0; i < 4; i++)
		if (g_prx300_fd[i] == fd) return i;
	return -1;
}

static bool ngd_is_prx300_fd(int fd)
{
	return ngd_prx300_slot(fd) >= 0;
}

int ngd_drv_open(int dev)
{
	if (prx300_is_active()) {
		int base = (dev == NGD_DEV_OPTIC) ? 1 : 0;
		int slot = (g_prx300_fd[base] < 0) ? base : (base + 2);
		int efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
		if (efd < 0) return -errno;
		g_prx300_fd[slot] = efd;
		return efd;
	}
	int fd = open(dev == NGD_DEV_OPTIC ? GPON_OPTIC_DEV : GPON_ONU_DEV, O_RDWR | O_CLOEXEC | O_NONBLOCK);
	return fd < 0 ? -errno : fd;                     /* the caller reports the error code (dev_down) */
}

int ngd_drv_enable(int dev, int fd, u32 mask)
{
	int slot = ngd_prx300_slot(fd);
	if (slot >= 0) {
		g_prx300_mask[slot] = mask;
		return 0;
	}
	if (dev == NGD_DEV_ONU) return gpon_onu_event_enable(fd, mask);
	u32 v = mask ? 1u : 0u;                    /* enum optic_activation: OPTIC_DISABLE 0, OPTIC_ENABLE 1 */
	struct gpon_exchange x = { 0, 4, &v };
	int r = ioctl(fd, NGD_FIO_OPTIC_EVENT_SET, &x);
	if (r < 0) r = -errno;
	return r < 0 ? r : x.error;
}

int ngd_drv_suspend(int dev, int fd)
{
	return ngd_drv_enable(dev, fd, 0);
}

int ngd_drv_mask(int dev, int fd, u32 *mask)
{
	int slot = ngd_prx300_slot(fd);
	if (slot >= 0) {
		*mask = g_prx300_mask[slot];
		return 0;
	}
	if (dev == NGD_DEV_ONU) return gpon_onu_event_mask(fd, mask);
	u32 v = 0xffffffffu;
	struct gpon_exchange x = { -1, 4, &v };
	int r = ioctl(fd, NGD_FIO_OPTIC_EVENT_GET, &x);
	if (r < 0) return -errno;
	if (x.error != 0 || x.length != 4) return x.error ? x.error : -EPROTO;
	*mask = v;
	return 0;
}

long ngd_drv_read(int dev, int fd, u8 *buf, u32 cap, bool *overflow)
{
	*overflow = false;
	if (ngd_is_prx300_fd(fd)) return 0;
	if (dev == NGD_DEV_ONU) {
		if (cap < NGD_ONU_READ_BUF) return -EINVAL;
		return gpon_onu_event_read(fd, buf, cap, overflow);
	}
	if (cap < NGD_OPTIC_READ_BUF) return -EINVAL;
	struct gpon_exchange x = { 0, cap, buf };
	int r = ioctl(fd, NGD_FIO_OPTIC_EVENT_FIFO, &x);
	if (r < 0) return -errno;
	if (x.error != 0 || x.length == 0) return 0;   /* empty: error -1, length 0 */
	if (x.length < 8u || x.length > cap) return -EPROTO;
	return (long)x.length;
}

int ngd_drv_ploam_state(int fd, u32 st[3])
{
	if (ngd_is_prx300_fd(fd))
		return prx300_ploam_state_get(&st[0], &st[1], &st[2]);
	struct gpon_ploam_state s;
	int r = gpon_onu_ploam_state(fd, &s);
	if (r) return r;
	st[0] = s.curr_state;
	st[1] = s.previous_state;
	st[2] = s.elapsed_msec;
	return 0;
}

long ngd_drv_cli(int dev, int fd, const char *cmd, char *reply, u32 cap)
{
	if (ngd_is_prx300_fd(fd)) {
		if (!reply || !cap)
			return 0;
		if (cmd && strncmp(cmd, "lanpsg", 6) == 0) {
			bool up = false;
			u32 sp = 0, ls = 1u;
			(void)prx300_lan_status(&up, &sp);
			if (up) {
				if (sp >= 10000u) ls = 6u;
				else if (sp >= 5000u) ls = 7u;
				else if (sp >= 2500u) ls = 5u;
				else if (sp >= 1000u) ls = 4u;
				else if (sp >= 100u) ls = 3u;
				else ls = 2u;
			}
			return (long)snprintf(reply, cap,
					      "errorcode=0 port_enable=1 link_status=%u phy_duplex=1 speed=%u\n",
					      ls, sp);
		}
		if (cmd && strncmp(cmd, "lantcg", 6) == 0) {
			u64 rxb = 0, txb = 0;
			u32 rxp32 = 0, txp32 = 0;
			unsigned long long rxp = 0, txp = 0;
			if (prx300_gsw_rmon_ctp(4u, 0u, &rxb, &txb, &rxp32, &txp32) == 0) {
				rxp = rxp32;
				txp = txp32;
			} else {
				unsigned long long rxb_u = 0, txb_u = 0;
				const char *ifn = saturn_is_active() ? "eth0" : "eth0_0";
				char p[96];
				FILE *f;
				snprintf(p, sizeof p, "/sys/class/net/%s/statistics/rx_bytes", ifn);
				if ((f = fopen(p, "r"))) { (void)fscanf(f, "%llu", &rxb_u); fclose(f); rxb = rxb_u; }
				snprintf(p, sizeof p, "/sys/class/net/%s/statistics/tx_bytes", ifn);
				if ((f = fopen(p, "r"))) { (void)fscanf(f, "%llu", &txb_u); fclose(f); txb = txb_u; }
				snprintf(p, sizeof p, "/sys/class/net/%s/statistics/rx_packets", ifn);
				if ((f = fopen(p, "r"))) { (void)fscanf(f, "%llu", &rxp); fclose(f); }
				snprintf(p, sizeof p, "/sys/class/net/%s/statistics/tx_packets", ifn);
				if ((f = fopen(p, "r"))) { (void)fscanf(f, "%llu", &txp); fclose(f); }
			}
			return (long)snprintf(reply, cap,
					      "errorcode=0 rx_bytes=%llu tx_bytes=%llu rx_frames=%llu tx_frames=%llu\n",
					      (unsigned long long)rxb, (unsigned long long)txb, rxp, txp);
		}
		if (cmd && strncmp(cmd, "gpegtcg ", 8) == 0) {
			unsigned long idx = strtoul(cmd + 8, NULL, 10);
			u64 rxb = 0, txb = 0;
			u32 rxp = 0, txp = 0;
			if (idx < 16ul && prx300_gsw_rmon_ctp(2u, (u32)idx, &rxb, &txb, &rxp, &txp) == 0)
				return (long)snprintf(reply, cap,
						      "errorcode=0 rx_bytes=%llu tx_bytes=%llu rx_frames=%u tx_frames=%u\n",
						      (unsigned long long)rxb, (unsigned long long)txb,
						      (unsigned)rxp, (unsigned)txp);
			return (long)snprintf(reply, cap, "errorcode=-1\n");
		}
		if (cmd && strncmp(cmd, "opticvg", 7) == 0)
			return (long)snprintf(reply, cap, "errorcode=0 version=\"%s\"\n",
					      saturn_is_active() ? "Saturn SFF-8472 PMD I2C (i2c-0 0x50/0x51)"
								 : "PRX300 PMD I2C (0-0050/0-0051)");
		if (cmd && strncmp(cmd, "ploamsg", 7) == 0) {
			u32 c = 1u, p = 0u, e = 0u;
			(void)prx300_ploam_state_get(&c, &p, &e);
			return (long)snprintf(reply, cap,
					      "errorcode=0 curr_state=%u previous_state=%u elapsed_msec=%u\n",
					      c, p, e);
		}
		if (cmd && strncmp(cmd, "gtcsg", 5) == 0) {
			struct prx300_gtc_status st;
			if (prx300_gtc_status_get(&st) == 0)
				return (long)snprintf(reply, cap,
						      "errorcode=0 onu_id=%u ds_fec_enable=%u us_fec_enable=%u onu_response_time=%u\n",
						      st.onu_id, st.ds_fec ? 1u : 0u, st.us_fec ? 1u : 0u,
						      st.response_time);
			return (long)snprintf(reply, cap, "errorcode=-1\n");
		}
		if (cmd && strncmp(cmd, "gtcrg", 5) == 0) {
			struct prx300_gtc_status st;
			if (prx300_gtc_status_get(&st) == 0)
				return (long)snprintf(reply, cap,
						      "errorcode=0 ranged_delay=%u\n", st.eqd);
			return (long)snprintf(reply, cap, "errorcode=-1\n");
		}
		if (cmd && strncmp(cmd, "gtctcg", 6) == 0) {
			struct prx300_fec_counters fc;
			if (prx300_fec_counters_get(&fc) == 0)
				return (long)snprintf(reply, cap,
						      "errorcode=0 bip=0 fec_error_corr=%llu fec_words_corr=%llu fec_words_uncorr=%llu "
						      "hec_error_corr=0 hec_error_uncorr=0 rx_gem_frames_dropped=0\n",
						      (unsigned long long)fc.bytes_corr,
						      (unsigned long long)fc.words_corr,
						      (unsigned long long)fc.words_uncorr);
			return (long)snprintf(reply, cap, "errorcode=-1\n");
		}
		/* Unsupported Falcon CLI verb: return non-negative errorcode=-1 so live handle stays open */
		return (long)snprintf(reply, cap, "errorcode=-1\n");
	}
	return gpon_cli(fd, dev == NGD_DEV_OPTIC ? GPON_OPTIC : GPON_ONU, cmd, reply, cap);
}

int ngd_drv_open_live(int dev)
{
	return ngd_drv_open(dev);
}

int ngd_drv_typed(int fd, u32 req, void *buf, u32 len)
{
	int slot = ngd_prx300_slot(fd);
	if (slot >= 0) {
		int r = prx300_typed_ioctl((slot & 1) != 0, req, buf, len);
		return r == 0 ? 0 : 1;
	}
	struct gpon_exchange x = { 0, len, buf };
	int r = ioctl(fd, req, &x);
	if (r < 0) return -errno;
	return x.error ? 1 : 0;
}

void ngd_drv_close(int fd)
{
	int slot = ngd_prx300_slot(fd);
	if (slot >= 0)
		g_prx300_fd[slot] = -1;
	if (fd >= 0) close(fd);
}

#else
/*@ ======================================================================================== TEST BUILD ONLY: fake driver
 * "./dev/onu0" / "./dev/optic0" = SOCK_SEQPACKET sockets the test binds (sandbox/events_sbx.py), which models the
 * kernel's per-handle FIFO (capacity from the size ladder, the overflow flag, one "overflow line" per lost clone, mask
 * 0 = FIFO deleted). One record per message, every word big-endian:
 *   daemon -> fake   "ENAB" u32 mask | "MASK" | "PSTA" | "READ"      each answered by one "RPLY"
 *                    "CLIQ" u32 dev <command bytes>                  answered by "RPLY" s32 rc <reply text> (the live
 *                                                                    sampler, TASKS #498: on ./dev/<dev>.live)
 *                    "IOCT" u32 req u32 len                         answered by "RPLY" s32 rc s32 error <len bytes>
 *                    "SUSP"                                          mask 0, NO reply (the guardian, a second process
 *                                                                    sharing the socket, must not race for replies)
 *   fake -> daemon   "RPLY" s32 rc [...]    MASK: + mask; PSTA: + 3 words; READ: + s32 error + <element bytes>
 *                                           (error -1 = empty, 1 = the ONU overflow flag); rc < 0 = the ioctl failed
 *                    "WAKE"                 the FIFO became non-empty (poll readiness); skipped by the RPC reader
 * A request waits at most 2 s for its reply. The socket closing = the device going away (-EPIPE). */
#define SBX_SOCK_SEQPACKET 5          /* MIPS and generic Linux agree on 5 */
#define SBX_TAG(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))

static u8 rec[NGD_ONU_READ_BUF + 16];

int ngd_drv_open(int dev)
{
	int fd = socket(AF_UNIX, SBX_SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (fd < 0) return -errno;
	int r = io_unix_connect(fd, dev == NGD_DEV_OPTIC ? "./dev/optic0" : "./dev/onu0");
	if (r) {
		close(fd);
		return r == -ECONNREFUSED ? -ENODEV : r;
	}
	return fd;
}

static int req(int fd, u32 tag, u32 arg)
{
	u8 q[8];
	long r;
	set_be32(q, tag);
	set_be32(q + 4, arg);
	r = send(fd, q, 8, 0);
	if (r < 0) r = -errno;
	return r == 8 ? 0 : r < 0 ? (int)r : -EIO;       /* the fake gone: -EPIPE */
}

/* the next RPLY record into rec (WAKEs skipped): its length, or -errno */
static long reply(int fd)
{
	u64 dl = mono_ms() + 2000u;
	for (;;) {
		long n = recv(fd, rec, sizeof rec, MSG_DONTWAIT);
		if (n < 0) n = -errno;
		if (n == -EAGAIN) {
			if (io_poll_one(fd, POLLIN, dl) <= 0) return -ETIMEDOUT;
			continue;
		}
		if (n == 0) return -EPIPE;
		if (n < 0) return n;
		if (n >= 8 && get_be32(rec) == SBX_TAG('R', 'P', 'L', 'Y')) return n;
	}
}

int ngd_drv_open_live(int dev)
{
	int fd = socket(AF_UNIX, SBX_SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (fd < 0) return -errno;
	int r = io_unix_connect(fd, dev == NGD_DEV_OPTIC ? "./dev/optic0.live" : "./dev/onu0.live");
	if (r) {
		close(fd);
		return r == -ECONNREFUSED ? -ENODEV : r;
	}
	return fd;
}

/* "IOCT" u32 req u32 len -> "RPLY" s32 rc s32 error <len bytes> */
int ngd_drv_typed(int fd, u32 req, void *buf, u32 len)
{
	u8 q[12];
	long n;
	set_be32(q, SBX_TAG('I', 'O', 'C', 'T'));
	set_be32(q + 4, req);
	set_be32(q + 8, len);
	n = send(fd, q, 12, 0);
	if (n < 0) n = -errno;
	if (n != 12) return n < 0 ? (int)n : -EIO;
	n = reply(fd);
	if (n < 0) return (int)n;
	if (n < 12) return -EPROTO;
	if ((s32)get_be32(rec + 4) < 0) return (s32)get_be32(rec + 4);
	if ((s32)get_be32(rec + 8) != 0) return 1;
	if ((u32)n - 12u < len) return -EPROTO;
	memcpy(buf, rec + 12, len);
	return 0;
}

long ngd_drv_cli(int dev, int fd, const char *cmd, char *reply_buf, u32 cap)
{
	static u8 q[512];
	u32 n = (u32)strlen(cmd);
	long r;
	if (n + 9u > sizeof q || cap < 2) return -E2BIG;
	set_be32(q, SBX_TAG('C', 'L', 'I', 'Q'));
	set_be32(q + 4, (u32)dev);
	memcpy(q + 8, cmd, n + 1u);
	r = send(fd, q, n + 9u, 0);
	if (r < 0) r = -errno;
	if (r != (long)(n + 9u)) return r < 0 ? r : -EIO;
	r = reply(fd);
	if (r < 0) return r;
	if (r < 8) return -EPROTO;
	if ((s32)get_be32(rec + 4) != 0) return -EIO;
	u32 len = (u32)r - 8u;
	if (len >= cap) len = cap - 1u;
	memcpy(reply_buf, rec + 8, len);
	reply_buf[len] = 0;
	while (len && (reply_buf[len - 1] == '\n' || reply_buf[len - 1] == '\r')) reply_buf[--len] = 0;
	return (long)len;
}

static int rpc(int fd, u32 tag, u32 arg, u32 *out, u32 nout)
{
	long n;
	int r = req(fd, tag, arg);
	if (r) return r;
	n = reply(fd);
	if (n < 0) return (int)n;
	if ((u32)n < 8u + 4u * nout) return -EPROTO;
	for (u32 i = 0; i < nout; i++) out[i] = get_be32(rec + 8 + 4 * i);
	return (int)(s32)get_be32(rec + 4);
}

int ngd_drv_enable(int dev, int fd, u32 mask)
{
	(void)dev;
	return rpc(fd, SBX_TAG('E', 'N', 'A', 'B'), mask, NULL, 0);
}

int ngd_drv_suspend(int dev, int fd)
{
	(void)dev;
	return req(fd, SBX_TAG('S', 'U', 'S', 'P'), 0);
}

int ngd_drv_mask(int dev, int fd, u32 *mask)
{
	(void)dev;
	return rpc(fd, SBX_TAG('M', 'A', 'S', 'K'), 0, mask, 1);
}

int ngd_drv_ploam_state(int fd, u32 st[3])
{
	return rpc(fd, SBX_TAG('P', 'S', 'T', 'A'), 0, st, 3);
}

long ngd_drv_read(int dev, int fd, u8 *buf, u32 cap, bool *overflow)
{
	long n;
	s32 rc, err;
	*overflow = false;
	if (cap < (dev == NGD_DEV_ONU ? NGD_ONU_READ_BUF : NGD_OPTIC_READ_BUF)) return -EINVAL;
	int r = req(fd, SBX_TAG('R', 'E', 'A', 'D'), 0);
	if (r) return r;
	n = reply(fd);
	if (n < 0) return n;
	if (n < 12) return -EPROTO;
	rc = (s32)get_be32(rec + 4);
	err = (s32)get_be32(rec + 8);
	if (rc < 0) return rc;                     /* the ioctl failed */
	if (err < 0 || n == 12) return 0;          /* the driver's "empty" answer */
	u32 len = (u32)n - 12u;
	if (len > cap) return -EPROTO;
	memcpy(buf, rec + 12, len);
	explicit_bzero(rec, (size_t)n);
	*overflow = dev == NGD_DEV_ONU && err == 1;
	return (long)len;
}

void ngd_drv_close(int fd)
{
	if (fd >= 0) close(fd);
}
#endif
