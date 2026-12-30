/* SPDX-License-Identifier: GPL-2.0-only */
/* prx300.c — MaxLinear PRX300 / PRX126 hardware backend (pon_mbox Generic Netlink + SFF-8472 DDM). */
#include "gpon/prx300.h"
#include "gpon/saturn.h"
#include "sha256/sha256.h"
#include "gpon/gpon.h"
#include "base/base.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <sys/eventfd.h>
#include <sys/uio.h>
#include <net/if.h>
#include <arpa/inet.h>
#include <linux/netlink.h>
#include <linux/genetlink.h>
#include <linux/rtnetlink.h>
#include <linux/if_packet.h>
#include <linux/if_ether.h>
#include <linux/if_arp.h>

#define PRX300_GENL_NAME	"pon_mbox"
#define PRX300_MBOX_C_MSG	1u
#define PRX300_MBOX_C_RESET	5u

#define PRX300_MBOX_A_RW	1u
#define PRX300_MBOX_A_CMD	2u
#define PRX300_MBOX_A_ACK	3u
#define PRX300_MBOX_A_DATA	4u
#define PRX300_MBOX_A_MODE	8u

static int g_prx300_active = -1;
static int g_genl_family = -1;
static u32 g_genl_seq = 1u;
static u32 g_last_ploam_state = 0u;

static inline u32 prx300_next_seq(void)
{
	return __atomic_add_fetch(&g_genl_seq, 1u, __ATOMIC_RELAXED);
}

static int if_set_up(const char *ifname);
static int if_set_down(const char *ifname);
static void prx300_omci_ik_clear(void);

bool prx300_is_active(void)
{
	if (saturn_is_active())
		return true;
	if (g_prx300_active < 0) {
		if (access(GPON_ONU_DEV, F_OK) == 0)
			g_prx300_active = 0;
		else if (access("/dev/sfp_eeprom0", F_OK) == 0 ||
			 access("/sys/bus/i2c/devices/0-0050/eeprom", F_OK) == 0 ||
			 access("/sys/bus/i2c/devices/0-004e/eeprom", F_OK) == 0 ||
			 access("/sys/class/net/pon0", F_OK) == 0)
			g_prx300_active = 1;
		else
			g_prx300_active = 0;
	}
	return g_prx300_active == 1;
}

static u8 *nla_append(u8 *p, u16 type, const void *val, u16 len)
{
	struct nlattr hdr;
	u16 total = (u16)NLA_ALIGN(NLA_HDRLEN + len);

	hdr.nla_len = (u16)(NLA_HDRLEN + len);
	hdr.nla_type = type;
	memcpy(p, &hdr, NLA_HDRLEN);
	if (len && val)
		memcpy(p + NLA_HDRLEN, val, len);
	if (total > NLA_HDRLEN + len)
		memset(p + NLA_HDRLEN + len, 0, (size_t)(total - (NLA_HDRLEN + len)));
	return p + total;
}

static int genl_open_sock(void)
{
	struct sockaddr_nl sa;
	struct timeval tv;
	int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
	if (fd < 0)
		return -errno;

	memset(&sa, 0, sizeof sa);
	sa.nl_family = AF_NETLINK;
	if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
		int e = -errno;
		close(fd);
		return e;
	}

	tv.tv_sec = 2;
	tv.tv_usec = 0;
	(void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	(void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
	return fd;
}

static int genl_resolve_family(int fd)
{
	u8 buf[256];
	struct nlmsghdr *nlh;
	struct genlmsghdr *gh;
	u8 *p;
	ssize_t n;
	u32 seq;

	int cached = __atomic_load_n(&g_genl_family, __ATOMIC_ACQUIRE);
	if (cached > 0)
		return cached;

	memset(buf, 0, sizeof buf);
	nlh = (struct nlmsghdr *)buf;
	gh = (struct genlmsghdr *)(buf + NLMSG_HDRLEN);
	seq = prx300_next_seq();

	nlh->nlmsg_type = GENL_ID_CTRL;
	nlh->nlmsg_flags = NLM_F_REQUEST;
	nlh->nlmsg_seq = seq;
	gh->cmd = CTRL_CMD_GETFAMILY;
	gh->version = 1;

	p = buf + NLMSG_HDRLEN + GENL_HDRLEN;
	p = nla_append(p, CTRL_ATTR_FAMILY_NAME, PRX300_GENL_NAME, (u16)(strlen(PRX300_GENL_NAME) + 1u));
	nlh->nlmsg_len = (u32)(p - buf);

	if (send(fd, buf, nlh->nlmsg_len, 0) < 0)
		return -errno;

	n = recv(fd, buf, sizeof buf, 0);
	if (n < (ssize_t)(NLMSG_HDRLEN + GENL_HDRLEN))
		return n < 0 ? -errno : -EPROTO;

	if (nlh->nlmsg_type == NLMSG_ERROR) {
		struct nlmsgerr *err = (struct nlmsgerr *)(buf + NLMSG_HDRLEN);
		return err->error ? err->error : -EIO;
	}

	p = buf + NLMSG_HDRLEN + GENL_HDRLEN;
	while (p + NLA_HDRLEN <= buf + n) {
		struct nlattr a;
		memcpy(&a, p, NLA_HDRLEN);
		if (a.nla_len < NLA_HDRLEN || p + a.nla_len > buf + n)
			break;
		if ((a.nla_type & NLA_TYPE_MASK) == CTRL_ATTR_FAMILY_ID &&
		    a.nla_len >= NLA_HDRLEN + 2) {
			u16 fam = 0;
			memcpy(&fam, p + NLA_HDRLEN, 2);
			__atomic_store_n(&g_genl_family, (int)fam, __ATOMIC_RELEASE);
			return (int)fam;
		}
		p += NLA_ALIGN(a.nla_len);
	}
	return -ENOENT;
}

int prx300_mbox_send(u16 cmd, u8 rw, const void *in, u32 in_len, void *out, u32 out_cap)
{
	if (saturn_is_active())
		return -EOPNOTSUPP;
	u8 buf[1024];
	struct nlmsghdr *nlh;
	struct genlmsghdr *gh;
	u8 *p;
	u8 ack = 1u;
	ssize_t n;
	int fd, fam, ret = 0;

	if (in_len > 512u)
		return -EMSGSIZE;

	fd = genl_open_sock();
	if (fd < 0)
		return fd;

	fam = genl_resolve_family(fd);
	if (fam < 0) {
		close(fd);
		return fam;
	}

	memset(buf, 0, sizeof buf);
	nlh = (struct nlmsghdr *)buf;
	gh = (struct genlmsghdr *)(buf + NLMSG_HDRLEN);

	nlh->nlmsg_type = (u16)fam;
	nlh->nlmsg_flags = NLM_F_REQUEST;
	nlh->nlmsg_seq = prx300_next_seq();
	gh->cmd = PRX300_MBOX_C_MSG;
	gh->version = 1;

	p = buf + NLMSG_HDRLEN + GENL_HDRLEN;
	p = nla_append(p, PRX300_MBOX_A_RW, &rw, 1u);
	p = nla_append(p, PRX300_MBOX_A_CMD, &cmd, 2u);
	p = nla_append(p, PRX300_MBOX_A_ACK, &ack, 1u);
	if (in && in_len)
		p = nla_append(p, PRX300_MBOX_A_DATA, in, (u16)in_len);
	nlh->nlmsg_len = (u32)(p - buf);

	if (send(fd, buf, nlh->nlmsg_len, 0) < 0) {
		ret = -errno;
		close(fd);
		return ret;
	}

	n = recv(fd, buf, sizeof buf, 0);
	close(fd);
	if (n < (ssize_t)(NLMSG_HDRLEN + GENL_HDRLEN))
		return n < 0 ? -errno : -EPROTO;

	if (nlh->nlmsg_type == NLMSG_ERROR) {
		struct nlmsgerr *err = (struct nlmsgerr *)(buf + NLMSG_HDRLEN);
		return err->error ? err->error : -EIO;
	}

	p = buf + NLMSG_HDRLEN + GENL_HDRLEN;
	while (p + NLA_HDRLEN <= buf + n) {
		struct nlattr a;
		memcpy(&a, p, NLA_HDRLEN);
		if (a.nla_len < NLA_HDRLEN || p + a.nla_len > buf + n)
			break;
		if ((a.nla_type & NLA_TYPE_MASK) == PRX300_MBOX_A_DATA) {
			u32 dlen = (u32)(a.nla_len - NLA_HDRLEN);
			if (out && out_cap) {
				u32 copy = dlen < out_cap ? dlen : out_cap;
				memcpy(out, p + NLA_HDRLEN, copy);
			}
			return (int)dlen;
		}
		p += NLA_ALIGN(a.nla_len);
	}
	return 0;
}

int prx300_mbox_reset(u8 mode)
{
	if (saturn_is_active())
		return -EOPNOTSUPP;
	u8 buf[128];
	struct nlmsghdr *nlh;
	struct genlmsghdr *gh;
	u8 *p;
	int fd, fam, ret = 0;

	fd = genl_open_sock();
	if (fd < 0)
		return fd;
	fam = genl_resolve_family(fd);
	if (fam < 0) {
		close(fd);
		return fam;
	}

	memset(buf, 0, sizeof buf);
	nlh = (struct nlmsghdr *)buf;
	gh = (struct genlmsghdr *)(buf + NLMSG_HDRLEN);
	nlh->nlmsg_type = (u16)fam;
	nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
	nlh->nlmsg_seq = prx300_next_seq();
	gh->cmd = PRX300_MBOX_C_RESET;
	gh->version = 1;

	p = buf + NLMSG_HDRLEN + GENL_HDRLEN;
	p = nla_append(p, PRX300_MBOX_A_MODE, &mode, 1u);
	nlh->nlmsg_len = (u32)(p - buf);

	if (send(fd, buf, nlh->nlmsg_len, 0) < 0)
		ret = -errno;
	else {
		ssize_t n = recv(fd, buf, sizeof buf, 0);
		if (n >= (ssize_t)(NLMSG_HDRLEN + sizeof(struct nlmsgerr)) &&
		    nlh->nlmsg_type == NLMSG_ERROR) {
			struct nlmsgerr *err = (struct nlmsgerr *)(buf + NLMSG_HDRLEN);
			ret = err->error;
		}
	}
	close(fd);
	return ret;
}

static u32 prx300_norm_ploam(u32 raw)
{
	/* PRX300 XGS-PON / XG-PON FW reports O1=10/11, O2-3=20/23, O4=40, O5=50/51, O6=60, O7=70
	 * or legacy GPON 0..7. Normalize both to standard ITU-T O1..O7 (1..7). */
	if (raw <= 7u)
		return raw;
	if (raw >= 10u && raw < 80u)
		return raw / 10u;
	return 1u;
}

int prx300_ploam_state_get(u32 *curr, u32 *prev, u32 *elapsed_ms)
{
	if (saturn_is_active())
		return saturn_ploam_state_get(curr, prev, elapsed_ms);
	u32 rep[6];
	int n;

	memset(rep, 0, sizeof rep);
	n = prx300_mbox_send(PRX300_PLOAM_STATE_CMD_ID, PRX300_MBOX_D_READ, NULL, 0, rep, sizeof rep);
	if (n < 8)
		return n < 0 ? n : -EPROTO;

	/* PONFW 0x2024 reply: rep[1] (bytes 4..7) = current PLOAM state (O1=10..O7=70 or 0..7) */
	u32 st = prx300_norm_ploam(rep[1] & 0xffu);
	u32 prev_st = __atomic_exchange_n(&g_last_ploam_state, st, __ATOMIC_RELAXED);
	if (st < 5u && prev_st >= 5u)
		prx300_omci_ik_clear();
	if (prev)
		*prev = prev_st;
	if (curr)
		*curr = st;
	if (elapsed_ms)
		*elapsed_ms = 0u;
	return 0;
}

int prx300_fw_version_get(char *out, u32 cap)
{
	u32 rep[4];
	int n;

	if (!out || cap < 8u)
		return -EINVAL;
	if (saturn_is_active()) {
		snprintf(out, cap, "Saturn-CA8271S (native-6.18)");
		return 0;
	}
	memset(rep, 0, sizeof rep);
	n = prx300_mbox_send(PRX300_FW_VERSION_CMD_ID, PRX300_MBOX_D_READ, NULL, 0, rep, sizeof rep);
	if (n < 8)
		return n < 0 ? n : -EPROTO;

	/* rep[1] = major.minor.patch.build in bytes [31:24].[23:16].[15:8].[7:0] */
	snprintf(out, cap, "PRX300 PON FW v%u.%u.%u.%u",
		 (rep[1] >> 24) & 0xffu, (rep[1] >> 16) & 0xffu,
		 (rep[1] >> 8) & 0xffu, rep[1] & 0xffu);
	return 0;
}

int prx300_gtc_status_get(struct prx300_gtc_status *st)
{
	u8 rep[52];
	int n;

	if (!st)
		return -EINVAL;
	if (saturn_is_active()) {
		memset(st, 0, sizeof *st);
		return saturn_gtc_status_get(&st->onu_id, &st->eqd, &st->ds_fec, &st->us_fec);
	}
	memset(rep, 0, sizeof rep);
	n = prx300_mbox_send(PRX300_GTC_STATUS_CMD_ID, PRX300_MBOX_D_READ, NULL, 0, rep, sizeof rep);
	if (n < 36)
		return n < 0 ? n : -EPROTO;

	memset(st, 0, sizeof *st);
	st->response_time = get_be32(rep + 8);
	st->gtc_stat = get_be32(rep + 12);
	st->psm_state = get_be32(rep + 20);
	{
		u32 fec = get_be32(rep + 24);
		st->ds_fec = (fec & 1u) != 0u;
		st->us_fec = ((fec >> 1) & 1u) != 0u;
	}
	st->onu_id = get_be32(rep + 28);
	st->eqd = get_be32(rep + 32);
	return 0;
}

int prx300_fec_counters_get(struct prx300_fec_counters *fc)
{
	u8 rep[68];
	int n;

	if (!fc)
		return -EINVAL;
	memset(rep, 0, sizeof rep);
	n = prx300_mbox_send(PRX300_FEC_COUNTERS_CMD_ID, PRX300_MBOX_D_READ, NULL, 0, rep, sizeof rep);
	if (n < 56)
		return n < 0 ? n : -EPROTO;
	prx300_fec_decode(rep, fc);
	return 0;
}

void prx300_fec_decode(const u8 *rep, struct prx300_fec_counters *fc)
{
	memset(fc, 0, sizeof *fc);
	/* the stock libpon's decoding (prx300.h): until now these three were read one field off — @0x0f as the corrected
	 * codewords, @0x17 as the uncorrectable ones, @0x1f as the corrected bytes */
	fc->bytes_corr = ((u64)rep[15] << 32) | (u64)get_be32(rep + 16);
	fc->words_corr = ((u64)rep[23] << 32) | (u64)get_be32(rep + 24);
	fc->words_uncorr = ((u64)rep[31] << 32) | (u64)get_be32(rep + 32);
	fc->frames = ((u64)rep[39] << 32) | (u64)get_be32(rep + 40);
	fc->words = fc->frames * PRX300_FEC_WORDS_PER_FRAME;
	fc->fec_sec = (u64)get_be32(rep + 52);
}

void prx300_ploam_counters_decode(const u8 *ds, u32 ds_len, const u8 *us, u32 us_len,
				  struct prx300_ploam_counters *c)
{
	u32 i;

	if (!c)
		return;
	memset(c, 0, sizeof *c);
	if (ds) {
		for (i = 0; i < PRX300_PLOAM_DS__N && (i + 1u) * 4u <= ds_len; i++)
			c->ds[i] = get_be32(ds + i * 4u);
	}
	if (us) {
		for (i = 0; i < PRX300_PLOAM_US__N && (i + 1u) * 4u <= us_len; i++)
			c->us[i] = get_be32(us + i * 4u);
	}
}

int prx300_ploam_counters_get(struct prx300_ploam_counters *c)
{
	u8 ds[PRX300_PLOAM_DS__N * 4u];
	u8 us[PRX300_PLOAM_US__N * 4u];
	int dn, un;

	if (!c)
		return -EINVAL;
	memset(c, 0, sizeof *c);
	dn = prx300_mbox_send(PRX300_PLOAM_DS_COUNTERS_CMD_ID, PRX300_MBOX_D_READ,
			      NULL, 0, ds, sizeof ds);
	if (dn < (int)sizeof ds)
		return dn < 0 ? dn : -EPROTO;
	un = prx300_mbox_send(PRX300_PLOAM_US_COUNTERS_CMD_ID, PRX300_MBOX_D_READ,
			      NULL, 0, us, sizeof us);
	if (un < (int)sizeof us)
		return un < 0 ? un : -EPROTO;
	prx300_ploam_counters_decode(ds, (u32)dn, us, (u32)un, c);
	return 0;
}

void prx300_at24_ensure_bound(void)
{
	static const char *const devs[] = { "0-0050", "0-0051", "0-004e", "0-004f" };
	static time_t last_try = 0;

	if (access("/sys/bus/i2c/devices/0-0051/eeprom", F_OK) == 0 ||
	    access("/sys/bus/i2c/devices/0-004f/eeprom", F_OK) == 0)
		return;

	struct timespec ts;
	time_t now = (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) ? ts.tv_sec : 0;
	if (last_try != 0 && now != 0 && (now - last_try) < 3)
		return;
	last_try = now ? now : 1;

	for (size_t i = 0; i < sizeof(devs) / sizeof(devs[0]); i++) {
		char ep[64];
		snprintf(ep, sizeof ep, "/sys/bus/i2c/devices/%s/eeprom", devs[i]);
		if (access(ep, F_OK) == 0)
			continue;
		int fd = open("/sys/bus/i2c/drivers/at24/bind", O_WRONLY | O_CLOEXEC);
		if (fd < 0)
			return;
		ssize_t wn = write(fd, devs[i], strlen(devs[i]));
		(void)wn;
		close(fd);
	}
}

int prx300_ddm_read(struct prx300_ddm *ddm)
{
	u8 a2[16];
	int fd;
	ssize_t n;

	if (!ddm)
		return -EINVAL;
	memset(ddm, 0, sizeof *ddm);

	if (saturn_is_active()) {
		bool psds_los = true, laser_en = true;
		int rc = saturn_ddm_read(a2, &psds_los, &laser_en);
		if (rc < 0)
			return rc;
		ddm->raw_temp = get_be16(a2 + 0);
		ddm->raw_vcc = get_be16(a2 + 2);
		ddm->raw_bias = get_be16(a2 + 4);
		ddm->raw_tx = get_be16(a2 + 6);
		ddm->raw_rx = get_be16(a2 + 8);
		ddm->status_ctrl = a2[14];
		ddm->temp_c100 = ((s32)(s16)ddm->raw_temp * 100) / 256;
		ddm->vcc_mv = ((u32)ddm->raw_vcc + 5u) / 10u;
		ddm->bias_ua = (u32)ddm->raw_bias * 2u;
		ddm->tx_nw = (u32)ddm->raw_tx * 100u;
		ddm->rx_nw = (u32)ddm->raw_rx * 100u;
		ddm->tx_enabled = laser_en && !(ddm->status_ctrl & 0x80u);
		ddm->rx_los = psds_los || ((ddm->status_ctrl & 0x02u) != 0u) || ddm->raw_rx == 0u;
		return 0;
	}

	prx300_at24_ensure_bound();

	/* Prefer live physical PMD EEPROM (0-0051 on Potrontec/WAS-110, 0-004f on EVA_PON)
	 * over cached /dev/sfp_eeprom1; test pread() since at24 creates sysfs even on NACK. */
	static const char *const paths[] = {
		"/sys/bus/i2c/devices/0-0051/eeprom",
		"/sys/bus/i2c/devices/0-004f/eeprom",
		"/dev/sfp_eeprom1",
	};
	n = -1;
	int last_err = ENOENT;
	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		fd = open(paths[i], O_RDONLY | O_CLOEXEC);
		if (fd < 0) {
			last_err = errno;
			continue;
		}
		n = pread(fd, a2, sizeof a2, 96);
		if (n < 0)
			last_err = errno;
		close(fd);
		if (n >= 15)
			break;
	}
	if (n < 15)
		return n < 0 ? -last_err : -EIO;

	ddm->raw_temp = get_be16(a2 + 0);
	ddm->raw_vcc = get_be16(a2 + 2);
	ddm->raw_bias = get_be16(a2 + 4);
	ddm->raw_tx = get_be16(a2 + 6);
	ddm->raw_rx = get_be16(a2 + 8);
	ddm->status_ctrl = a2[14];

	ddm->temp_c100 = ((s32)(s16)ddm->raw_temp * 100) / 256;
	ddm->vcc_mv = ((u32)ddm->raw_vcc + 5u) / 10u;
	ddm->bias_ua = (u32)ddm->raw_bias * 2u;
	ddm->tx_nw = (u32)ddm->raw_tx * 100u;
	ddm->rx_nw = (u32)ddm->raw_rx * 100u;
	/* Treat <= 0.9 uW (-30 dBm, e.g. 1-LSB 0x0001 = -39.9 dBm ADC floor) as off */
	ddm->tx_enabled = !(ddm->status_ctrl & 0x80u) && ddm->raw_tx >= 10u;
	ddm->rx_los = (ddm->status_ctrl & 0x02u) != 0u || ddm->raw_rx == 0u;
	return 0;
}

int prx300_lan_status(bool *up, u32 *speed_mbps)
{
	if (saturn_is_active())
		return saturn_lan_status(up, speed_mbps);
	static const char *const ifaces[] = { "eth0_0", "eth0_0_1_lct" };
	char path[96], buf[64];
	int fd;
	ssize_t n;

	if (up)
		*up = false;
	if (speed_mbps)
		*speed_mbps = 0u;

	for (size_t i = 0; i < sizeof(ifaces) / sizeof(ifaces[0]); i++) {
		snprintf(path, sizeof path, "/sys/class/net/%s/operstate", ifaces[i]);
		fd = open(path, O_RDONLY | O_CLOEXEC);
		if (fd < 0)
			continue;
		n = read(fd, buf, sizeof buf - 1u);
		close(fd);
		if (n > 0) {
			buf[n] = '\0';
			if (strncmp(buf, "up", 2) == 0 || strncmp(buf, "unknown", 7) == 0) {
				if (up)
					*up = true;
				snprintf(path, sizeof path, "/sys/class/net/%s/speed", ifaces[i]);
				fd = open(path, O_RDONLY | O_CLOEXEC);
				if (fd >= 0) {
					n = read(fd, buf, sizeof buf - 1u);
					close(fd);
					if (n > 0) {
						buf[n] = '\0';
						long sp = strtol(buf, NULL, 10);
						if (sp > 0 && speed_mbps)
							*speed_mbps = (u32)sp;
					}
				}
				break;
			}
		}
	}
	if (up && *up && speed_mbps && *speed_mbps == 0u)
		*speed_mbps = 10000u; /* PRX126 10GBASE-R host link */
	return 0;
}

#define PRX_SWAPI_DEV "/dev/switch_api/0"

struct prx_gsw_rmon_port_cnt {
	u32 ePortType;
	u16 nPortId;
	u32 nSubIfIdGroup;
	u32 bPceBypass;
	u32 nRxExtendedVlanDiscardPkts;
	u32 nMtuExceedDiscardPkts;
	u32 nTxUnderSizeGoodPkts;
	u32 nTxOversizeGoodPkts;
	u32 nRxGoodPkts;
	u32 nRxUnicastPkts;
	u32 nRxBroadcastPkts;
	u32 nRxMulticastPkts;
	u32 nRxFCSErrorPkts;
	u32 nRxUnderSizeGoodPkts;
	u32 nRxOversizeGoodPkts;
	u32 nRxUnderSizeErrorPkts;
	u32 nRxGoodPausePkts;
	u32 nRxOversizeErrorPkts;
	u32 nRxAlignErrorPkts;
	u32 nRxFilteredPkts;
	u32 nRx64BytePkts;
	u32 nRx127BytePkts;
	u32 nRx255BytePkts;
	u32 nRx511BytePkts;
	u32 nRx1023BytePkts;
	u32 nRxMaxBytePkts;
	u32 nTxGoodPkts;
	u32 nTxUnicastPkts;
	u32 nTxBroadcastPkts;
	u32 nTxMulticastPkts;
	u32 nTxSingleCollCount;
	u32 nTxMultCollCount;
	u32 nTxLateCollCount;
	u32 nTxExcessCollCount;
	u32 nTxCollCount;
	u32 nTxPauseCount;
	u32 nTx64BytePkts;
	u32 nTx127BytePkts;
	u32 nTx255BytePkts;
	u32 nTx511BytePkts;
	u32 nTx1023BytePkts;
	u32 nTxMaxBytePkts;
	u32 nTxDroppedPkts;
	u32 nTxAcmDroppedPkts;
	u32 nRxDroppedPkts;
	u64 nRxGoodBytes;
	u64 nRxBadBytes;
	u64 nTxGoodBytes;
};

struct prx_gsw_mac_table_read {
	u32 bInitial;
	u32 bLast;
	u32 nFId;
	u32 nPortId;
	u16 nPortMap[16];
	int nAgeTimer;
	u16 nSVLAN_Id;
	u32 bStaticEntry;
	u16 nSubIfId;
	u8 nMAC[6];
	u8 nFilterFlag;
	u32 bIgmpControlled;
	u32 bEntryChanged;
	u8 nAssociatedMAC[6];
	u32 hitstatus;
	u16 nTci;
};

#define PRX_GSW_RMON_PORT_GET      _IOWR('A', 0x01, struct prx_gsw_rmon_port_cnt)
#define PRX_GSW_MAC_TABLE_ENTRY_READ _IOWR('B', 0x03, struct prx_gsw_mac_table_read)

int prx300_gsw_rmon_ctp(u16 logical_port, u32 subif_group,
			u64 *rx_bytes, u64 *tx_bytes,
			u32 *rx_pkts, u32 *tx_pkts)
{
	struct prx_gsw_rmon_port_cnt cnt;
	int fd, rc;

	fd = open(PRX_SWAPI_DEV, O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;

	memset(&cnt, 0, sizeof cnt);
	cnt.ePortType = 2u; /* GSW_CTP_PORT */
	cnt.nPortId = logical_port;
	cnt.nSubIfIdGroup = subif_group;
	cnt.bPceBypass = 0u;
	rc = ioctl(fd, PRX_GSW_RMON_PORT_GET, &cnt);
	if (rc < 0) {
		int err = -errno;
		close(fd);
		return err;
	}
	if (rc > 0) {
		close(fd);
		return -EIO;
	}

	u64 tx_b = cnt.nTxGoodBytes;
	u32 tx_p = cnt.nTxGoodPkts;

	/* CPU-injected frames (e.g. pon_mgmt / gem-omci) bypass PCE on PON CTPs */
	if (logical_port == 2u && tx_p == 0u) {
		struct prx_gsw_rmon_port_cnt bypass;
		memset(&bypass, 0, sizeof bypass);
		bypass.ePortType = 2u;
		bypass.nPortId = logical_port;
		bypass.nSubIfIdGroup = subif_group;
		bypass.bPceBypass = 1u;
		if (ioctl(fd, PRX_GSW_RMON_PORT_GET, &bypass) == 0 && bypass.nTxGoodPkts > 0u) {
			tx_b = bypass.nTxGoodBytes;
			tx_p = bypass.nTxGoodPkts;
		}
	}

	close(fd);
	if (rx_bytes) *rx_bytes = cnt.nRxGoodBytes;
	if (tx_bytes) *tx_bytes = tx_b;
	if (rx_pkts) *rx_pkts = cnt.nRxGoodPkts;
	if (tx_pkts) *tx_pkts = tx_p;
	return 0;
}

/* every RMON count of one CTP for the PM counters (prx300.h enum prx300_rmon_ctr). Unlike prx300_gsw_rmon_ctp no PCE-bypass
 * fallback: a counter that switched source would run backwards */
static int prx300_rmon_read_hw(u16 logical_port, u32 subif_group, struct prx300_rmon *out)
{
	struct prx_gsw_rmon_port_cnt c;
	int fd, rc;

	fd = open(PRX_SWAPI_DEV, O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	memset(&c, 0, sizeof c);
	c.ePortType = 2u; /* GSW_CTP_PORT */
	c.nPortId = logical_port;
	c.nSubIfIdGroup = subif_group;
	rc = ioctl(fd, PRX_GSW_RMON_PORT_GET, &c);
	if (rc < 0)
		rc = -errno;
	else if (rc > 0)
		rc = -EIO;
	close(fd);
	if (rc != 0)
		return rc;
	memset(out, 0, sizeof *out);
	out->v[PRX300_RMON_RX_PKTS] = c.nRxGoodPkts;
	out->v[PRX300_RMON_RX_BYTES] = c.nRxGoodBytes;
	out->v[PRX300_RMON_RX_BC] = c.nRxBroadcastPkts;
	out->v[PRX300_RMON_RX_MC] = c.nRxMulticastPkts;
	out->v[PRX300_RMON_RX_FCS] = c.nRxFCSErrorPkts;
	out->v[PRX300_RMON_RX_UNDER] = c.nRxUnderSizeGoodPkts;
	out->v[PRX300_RMON_RX_OVER] = c.nRxOversizeGoodPkts;
	out->v[PRX300_RMON_RX_FRAG] = c.nRxUnderSizeErrorPkts;
	out->v[PRX300_RMON_RX_ALIGN] = c.nRxAlignErrorPkts;
	out->v[PRX300_RMON_RX64] = c.nRx64BytePkts;
	out->v[PRX300_RMON_RX127] = c.nRx127BytePkts;
	out->v[PRX300_RMON_RX255] = c.nRx255BytePkts;
	out->v[PRX300_RMON_RX511] = c.nRx511BytePkts;
	out->v[PRX300_RMON_RX1023] = c.nRx1023BytePkts;
	out->v[PRX300_RMON_RXMAX] = c.nRxMaxBytePkts;
	out->v[PRX300_RMON_RX_DROP] = c.nRxDroppedPkts;
	out->v[PRX300_RMON_TX_PKTS] = c.nTxGoodPkts;
	out->v[PRX300_RMON_TX_BYTES] = c.nTxGoodBytes;
	out->v[PRX300_RMON_TX_BC] = c.nTxBroadcastPkts;
	out->v[PRX300_RMON_TX_MC] = c.nTxMulticastPkts;
	out->v[PRX300_RMON_TX64] = c.nTx64BytePkts;
	out->v[PRX300_RMON_TX127] = c.nTx127BytePkts;
	out->v[PRX300_RMON_TX255] = c.nTx255BytePkts;
	out->v[PRX300_RMON_TX511] = c.nTx511BytePkts;
	out->v[PRX300_RMON_TX1023] = c.nTx1023BytePkts;
	out->v[PRX300_RMON_TXMAX] = c.nTxMaxBytePkts;
	out->v[PRX300_RMON_TX_SGL_COL] = c.nTxSingleCollCount;
	out->v[PRX300_RMON_TX_MUL_COL] = c.nTxMultCollCount;
	out->v[PRX300_RMON_TX_LATE_COL] = c.nTxLateCollCount;
	out->v[PRX300_RMON_TX_EXC_COL] = c.nTxExcessCollCount;
	out->v[PRX300_RMON_TX_DROP] = c.nTxDroppedPkts;
	out->v[PRX300_RMON_TX_OVER] = c.nTxOversizeGoodPkts;
	out->v[PRX300_RMON_TX_UNDER] = c.nTxUnderSizeGoodPkts;
	return 0;
}

int prx300_gsw_mac_table(struct prx300_mac_entry *out, u32 cap)
{
	struct prx_gsw_mac_table_read rd;
	int fd;
	u32 n = 0u;

	fd = open(PRX_SWAPI_DEV, O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;

	for (u32 iter = 0u; iter < 2048u; iter++) {
		int r;
		memset(&rd, 0, sizeof rd);
		rd.bInitial = (iter == 0u) ? 1u : 0u;
		r = ioctl(fd, PRX_GSW_MAC_TABLE_ENTRY_READ, &rd);
		if (r < 0) {
			int err = -errno;
			close(fd);
			return n > 0u ? (int)n : err;
		}
		if (r != 0 || rd.bLast != 0u)
			break;
		if ((rd.nMAC[0] | rd.nMAC[1] | rd.nMAC[2] | rd.nMAC[3] | rd.nMAC[4] | rd.nMAC[5]) == 0u)
			continue;
		if (out && n < cap) {
			memcpy(out[n].mac, rd.nMAC, 6u);
			out[n].fid = rd.nFId;
			out[n].bp = rd.nPortId;
			out[n].subif = rd.nSubIfId;
			out[n].age = rd.nAgeTimer;
			out[n].is_static = (rd.bStaticEntry != 0u);
			out[n].hit = (rd.hitstatus != 0u || rd.bEntryChanged != 0u);
			n++;
		}
	}
	close(fd);
	return (int)n;
}

static int prx300_tx_disable_write(bool dis)
{
	if (saturn_is_active())
		return saturn_tx_disable_write(dis);
	int fd = open("/sys/kernel/debug/pon_mbox/tx_disable", O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	ssize_t n = write(fd, dis ? "1\n" : "0\n", 2u);
	int err = (n == 2) ? 0 : (n < 0 ? -errno : -EIO);
	close(fd);
	return err;
}

int prx300_typed_ioctl(bool is_optic, u32 req, void *buf, u32 len)
{
	u8 *b = (u8 *)buf;

	if (is_optic && req == 0x2000cf06u) /* FIO_BOSA_TX_ENABLE */
		return prx300_tx_disable_write(false);
	if (is_optic && req == 0x2000cf07u) /* FIO_BOSA_TX_DISABLE */
		return prx300_tx_disable_write(true);

	if (!buf || !len)
		return -EINVAL;

	if (is_optic) {
		struct prx300_ddm ddm;
		if (prx300_ddm_read(&ddm) < 0)
			return -EIO;

		switch (req) {
		case 0x4020cf0cu: /* TY_RX (32 B): rx_enable @0, rssi @4, los @16, lol @20 */
			if (len < 24u) return -EINVAL;
			memset(buf, 0, len);
			set_be32(b + 0, 1u);
			set_be32(b + 4, (u32)(((u64)ddm.rx_nw * 131072ull + 500000ull) / 1000000ull));
			set_be32(b + 16, ddm.rx_los ? 1u : 0u);
			set_be32(b + 20, ddm.rx_los ? 1u : 0u);
			return 0;
		case 0x4018cf0du: /* TY_TX (24 B): tx_enable @0, bias @4, mod @6, thr @12, slope @14 */
			if (len < 16u) return -EINVAL;
			memset(buf, 0, len);
			set_be32(b + 0, ddm.tx_enabled ? 1u : 0u);
			{
				u32 bias_q8 = (u32)(((u64)ddm.bias_ua * 256ull + 500ull) / 1000ull);
				if (bias_q8 > 0xffffu) bias_q8 = 0xffffu;
				set_be16(b + 4, (u16)bias_q8);
				if (ddm.tx_nw > 0u) {
					/* omcid_conv_tx_power computes P_uW = slope * (2*bias + mod) / 32768.
					 * Keep bias exact at @4 (used by ANI-G Test bias) and add mod at @6
					 * only when 2*bias is too small to keep slope <= 0xfffe (0xffff is
					 * SLOPE_NOT_KNOWN in omcid). */
					u64 target_n = ((u64)ddm.tx_nw * 32768ull + 500ull) / 1000ull;
					u32 denom = 2u * bias_q8;
					u64 min_denom = (target_n + 0xfffdu) / 0xfffeu;
					if (min_denom < 256u)
						min_denom = 256u;
					if ((u64)denom < min_denom) {
						u64 need = min_denom - (u64)denom;
						if (need > 0xffffu)
							need = 0xffffu;
						set_be16(b + 6, (u16)need);
						denom += (u32)need;
					}
					u64 slope = (target_n + (u64)(denom / 2u)) / (u64)denom;
					if (slope > 0xfffeu)
						slope = 0xfffeu;
					set_be16(b + 14, (u16)slope);
				}
			}
			return 0;
		case 0x4002cb03u: /* TY_LT (2 B): laser temperature in Kelvin (SFP DDM) */
			if (len < 2u) return -EINVAL;
			memset(buf, 0, len);
			{
				s32 k = (ddm.temp_c100 + 27315 + 50) / 100;
				if (k < 0) k = 0;
				set_be16(b + 0, (u16)k);
			}
			return 0;
		case 0x4002cb02u: /* TY_DT (2 B): SoC die temperature in Kelvin (prefer thermal_zone0) */
			if (len < 2u) return -EINVAL;
			memset(buf, 0, len);
			{
				s32 temp_c100 = ddm.temp_c100;
				FILE *tf = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
				if (tf) {
					long mc = 0;
					if (fscanf(tf, "%ld", &mc) == 1 && mc > -50000 && mc < 150000)
						temp_c100 = (s32)(mc / 10);
					fclose(tf);
				}
				s32 k = (temp_c100 + 27315 + 50) / 100;
				if (k < 0) k = 0;
				set_be16(b + 0, (u16)k);
			}
			return 0;
		case 0x4004cb0au: /* TY_VCC (4 B): u16 @2 in V * 16384 */
			if (len < 4u) return -EINVAL;
			memset(buf, 0, len);
			{
				u32 vq14 = (u32)(((u64)ddm.vcc_mv * 16384ull + 500ull) / 1000ull);
				if (vq14 > 0xffffu) vq14 = 0xffffu;
				set_be16(b + 2, (u16)vq14);
			}
			return 0;
		case 0x405cc90fu: /* otop ext-status (92 B): manage@26, bias@44, rssi@60, pll@72, los@76 */
			if (len < 80u) return -EINVAL;
			memset(buf, 0, len);
			b[26] = 1u; /* OMU */
			{
				u32 bias_q8 = (u32)(((u64)ddm.bias_ua * 256ull + 500ull) / 1000ull);
				if (bias_q8 > 0xffffu) bias_q8 = 0xffffu;
				set_be16(b + 44, (u16)bias_q8);
			}
			set_be32(b + 60, (u32)(((u64)ddm.rx_nw * 131072ull + 500000ull) / 1000000ull));
			set_be32(b + 72, 1u);
			set_be32(b + 76, ddm.rx_los ? 1u : 0u);
			return 0;
		default:
			return -ENOTTY;
		}
	}

	switch (req) {
	case 0x400c0604u: { /* TY_PLOAM (12 B): curr @0, prev @4, elapsed_ms @8 */
		u32 cur = 0, prev = 0, el = 0;
		if (len < 12u) return -EINVAL;
		memset(buf, 0, len);
		if (prx300_ploam_state_get(&cur, &prev, &el) < 0)
			return -EIO;
		set_be32(b + 0, cur);
		set_be32(b + 4, prev);
		set_be32(b + 8, el);
		return 0;
	}
	case 0x40080802u: /* TY_PSM (8 B): normal active */
		memset(buf, 0, len);
		return 0;
	case GPON_FIO_ONU_VERSION_GET: { /* 480 B: 5 x 80-byte strings */
		if (len < 400u) return -EINVAL;
		memset(buf, 0, len);
		if (saturn_is_active()) {
			snprintf((char *)(b + 0), 80u, "Saturn-CA8271S (native-6.18)");
			snprintf((char *)(b + 80), 80u, "ca_saturn_pon (Linux 6.18)");
			snprintf((char *)(b + 160), 80u, "CA8271S Taroko V0.2");
			snprintf((char *)(b + 240), 80u, "Nokia XS-010S-Q SFP+");
			snprintf((char *)(b + 320), 80u, "ca_saturn_eth");
			return 0;
		}
		if (prx300_fw_version_get((char *)(b + 0), 80u) < 0)
			snprintf((char *)(b + 0), 80u, "PRX300 PON FW");
		snprintf((char *)(b + 80), 80u, "pon_mbox (Linux 6.18)");
		snprintf((char *)(b + 160), 80u, "PRX300 rev 1.3");
		snprintf((char *)(b + 240), 80u, "PRX126 SFP+ XGS-PON");
		snprintf((char *)(b + 320), 80u, "pon_eth");
		return 0;
	}
	case 0x80040706u: /* FIO_LAN_PORT_DISABLE */
		return if_set_down(saturn_is_active() ? "eth0" : "eth0_0_1_lct");
	case 0x80040705u: /* FIO_LAN_PORT_ENABLE */
		return if_set_up(saturn_is_active() ? "eth0" : "eth0_0_1_lct");
	default:
		return -ENOTTY;
	}
}

/* ---- PRX300 credentials (SN / Registration ID) ---- */

static u8 g_prx300_sn[8] = { 'P', 'O', 'T', 'R', 0x00, 0x00, 0x00, 0x01 };
static u8 g_prx300_reg[36];
static u8 g_prx300_mode = PRX300_PON_MODE_XGSPON;
static bool g_prx300_line_en = false;

void prx300_cred_get(u8 sn[8], u8 reg_id[36])
{
	if (sn)
		memcpy(sn, g_prx300_sn, 8u);
	if (reg_id)
		memcpy(reg_id, g_prx300_reg, 36u);
}

int prx300_cred_hw_read(u8 sn[8], u8 reg_id[36], u8 *mode_out)
{
	u8 mode = PRX300_PON_MODE_XGSPON;
	u8 rep[44];
	int n;
	FILE *f = fopen("/sys/kernel/debug/pon_mbox/status", "r");
	if (f) {
		char line[128];
		while (fgets(line, sizeof line, f)) {
			unsigned m = 0;
			if (sscanf(line, "mode: %u", &m) == 1 && m >= 1u && m <= 3u) {
				mode = (u8)m;
				break;
			}
		}
		fclose(f);
	}
	if (mode_out)
		*mode_out = mode;
	memset(rep, 0, sizeof rep);
	if (mode == PRX300_PON_MODE_GPON) {
		n = prx300_mbox_send(PRX300_GPON_CRED_CMD_ID, PRX300_MBOX_D_READ, NULL, 0, rep, 20u);
		if (n < 20)
			return n < 0 ? n : -EPROTO;
		if (sn)
			memcpy(sn, rep, 8u);
		if (reg_id) {
			memset(reg_id, 0, 36u);
			memcpy(reg_id, rep + 10, 10u);
		}
		return 0;
	}
	n = prx300_mbox_send(PRX300_XGPON_CRED_CMD_ID, PRX300_MBOX_D_READ, NULL, 0, rep, 44u);
	if (n < 44)
		return n < 0 ? n : -EPROTO;
	if (sn)
		memcpy(sn, rep, 8u);
	if (reg_id)
		memcpy(reg_id, rep + 8, 36u);
	return 0;
}

int prx300_cred_set(const u8 sn[8], const u8 *reg_id, u32 reg_len, u8 pon_mode)
{
	u8 payload[44];

	if (sn && sn != g_prx300_sn)
		memcpy(g_prx300_sn, sn, 8u);
	if (reg_id && reg_len) {
		u32 copy = reg_len < 36u ? reg_len : 36u;
		if (reg_id != g_prx300_reg)
			memmove(g_prx300_reg, reg_id, copy);
		if (copy < sizeof g_prx300_reg)
			memset(g_prx300_reg + copy, 0, sizeof g_prx300_reg - copy);
	}
	if (pon_mode != PRX300_PON_MODE_UNKNOWN)
		g_prx300_mode = pon_mode;

	memset(payload, 0, sizeof payload);
	memcpy(payload, g_prx300_sn, 8u);
	if (g_prx300_mode == PRX300_PON_MODE_GPON) {
		/* PONFW_GPON_CRED_CMD_ID (0x2056, 20 B): SN[0..7], pad[8..9], Password[10..19] */
		memcpy(payload + 10, g_prx300_reg, 10u);
		return prx300_mbox_send(PRX300_GPON_CRED_CMD_ID, PRX300_MBOX_D_WRITE,
					payload, 20u, NULL, 0);
	}
	memcpy(payload + 8, g_prx300_reg, 36u);
	return prx300_mbox_send(PRX300_XGPON_CRED_CMD_ID, PRX300_MBOX_D_WRITE,
				payload, 44u, NULL, 0);
}

/* ---- Compact AES-128-CMAC (RFC 4493) + GPON OMCI CRC-32 for PRX300 OMCI MIC ---- */

static const u8 aes_sbox[256] = {
	0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
	0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
	0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
	0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
	0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
	0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
	0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
	0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
	0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
	0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
	0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
	0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
	0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
	0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
	0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
	0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static u8 aes_xtime(u8 x) { return (u8)((x << 1) ^ ((x & 0x80u) ? 0x1bu : 0u)); }

static void aes128_encrypt(const u8 key[16], const u8 in[16], u8 out[16])
{
	static const u8 rcon[10] = { 0x01,0x02,0x04,0x08,0x10,0x20,0x40,0x80,0x1b,0x36 };
	u8 rk[176], s[16];
	int i, r;

	memcpy(rk, key, 16u);
	for (i = 16; i < 176; i += 4) {
		u8 t[4] = { rk[i - 4], rk[i - 3], rk[i - 2], rk[i - 1] };
		if ((i & 15) == 0) {
			u8 tmp = t[0];
			t[0] = aes_sbox[t[1]] ^ rcon[(i / 16) - 1];
			t[1] = aes_sbox[t[2]];
			t[2] = aes_sbox[t[3]];
			t[3] = aes_sbox[tmp];
		}
		for (int j = 0; j < 4; j++)
			rk[i + j] = rk[i - 16 + j] ^ t[j];
	}

	for (i = 0; i < 16; i++)
		s[i] = in[i] ^ rk[i];

	for (r = 1; r <= 10; r++) {
		u8 t[16];
		for (i = 0; i < 16; i++)
			s[i] = aes_sbox[s[i]];
		/* ShiftRows */
		t[0]=s[0];  t[1]=s[5];  t[2]=s[10]; t[3]=s[15];
		t[4]=s[4];  t[5]=s[9];  t[6]=s[14]; t[7]=s[3];
		t[8]=s[8];  t[9]=s[13]; t[10]=s[2]; t[11]=s[7];
		t[12]=s[12];t[13]=s[1]; t[14]=s[6]; t[15]=s[11];
		if (r < 10) {
			for (i = 0; i < 16; i += 4) {
				u8 a = t[i], b = t[i+1], c = t[i+2], d = t[i+3];
				u8 e = a ^ b ^ c ^ d;
				s[i]   = a ^ e ^ aes_xtime(a ^ b);
				s[i+1] = b ^ e ^ aes_xtime(b ^ c);
				s[i+2] = c ^ e ^ aes_xtime(c ^ d);
				s[i+3] = d ^ e ^ aes_xtime(d ^ a);
			}
		} else {
			memcpy(s, t, 16u);
		}
		for (i = 0; i < 16; i++)
			s[i] ^= rk[r * 16 + i];
	}
	memcpy(out, s, 16u);
}

static void cmac_subkey(const u8 in[16], u8 out[16])
{
	u8 carry = 0;
	for (int i = 15; i >= 0; i--) {
		out[i] = (u8)((in[i] << 1) | carry);
		carry = (in[i] & 0x80u) ? 1u : 0u;
	}
	if (in[0] & 0x80u)
		out[15] ^= 0x87u;
}

static void prx300_omci_cmac_mic(const u8 key[16], u8 dir, const u8 *msg, u32 len, u8 mic[4])
{
	u8 zero[16] = { 0 }, l[16], k1[16], k2[16], x[16] = { 0 }, blk[16];
	u32 total = 1u + len;
	u32 nblk = (total + 15u) / 16u;
	bool complete = (total % 16u) == 0u;

	aes128_encrypt(key, zero, l);
	cmac_subkey(l, k1);
	cmac_subkey(k1, k2);

	for (u32 b = 0; b < nblk; b++) {
		u32 off = b * 16u;
		memset(blk, 0, 16u);
		for (u32 i = 0; i < 16u; i++) {
			u32 pos = off + i;
			if (pos < total)
				blk[i] = (pos == 0u) ? dir : msg[pos - 1u];
			else if (pos == total)
				blk[i] = 0x80u;
		}
		if (b + 1u == nblk) {
			const u8 *sk = complete ? k1 : k2;
			for (u32 i = 0; i < 16u; i++)
				blk[i] ^= sk[i];
		}
		for (u32 i = 0; i < 16u; i++)
			x[i] ^= blk[i];
		aes128_encrypt(key, x, x);
	}
	memcpy(mic, x, 4u);
}

static void prx300_omci_crc32(const u8 *msg, u32 len, u8 out[4])
{
	u32 crc = 0xffffffffu;
	for (u32 i = 0; i < len; i++) {
		crc ^= (u32)msg[i] << 24;
		for (int b = 0; b < 8; b++)
			crc = (crc & 0x80000000u) ? ((crc << 1) ^ 0x04c11db7u) : (crc << 1);
	}
	crc ^= 0xffffffffu;
	set_be32(out, crc);
}

/* ---- PRX300 pon_eth RTNL netdev helpers (tcont / gem / bridge) ---- */

static int if_set_flags(const char *ifname, unsigned int add_flags)
{
	struct ifreq ifr;
	int fd, rc = 0;

	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -errno;
	memset(&ifr, 0, sizeof ifr);
	snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", ifname);
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) < 0) {
		rc = -errno;
	} else {
		unsigned int cur_flags = (unsigned int)(unsigned short)ifr.ifr_flags;
		if ((cur_flags & add_flags) != add_flags) {
			ifr.ifr_flags = (short)(cur_flags | add_flags);
			if (ioctl(fd, SIOCSIFFLAGS, &ifr) < 0)
				rc = -errno;
		}
	}
	close(fd);
	return rc;
}

static int if_set_up(const char *ifname)
{
	return if_set_flags(ifname, IFF_UP);
}

static int if_set_down(const char *ifname)
{
	struct ifreq ifr;
	int fd, rc = 0;

	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -errno;
	memset(&ifr, 0, sizeof ifr);
	snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", ifname);
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) < 0) {
		rc = -errno;
	} else {
		ifr.ifr_flags &= (short)~IFF_UP;
		if (ioctl(fd, SIOCSIFFLAGS, &ifr) < 0)
			rc = -errno;
	}
	close(fd);
	return rc;
}

static bool prx300_if_get_mac(const char *ifname, u8 mac[6])
{
	struct ifreq ifr;
	int fd;
	bool ok = false;

	if (!ifname || !ifname[0])
		return false;
	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return false;
	memset(&ifr, 0, sizeof ifr);
	snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", ifname);
	if (ioctl(fd, SIOCGIFHWADDR, &ifr) == 0) {
		memcpy(mac, ifr.ifr_hwaddr.sa_data, 6u);
		ok = true;
	}
	close(fd);
	return ok;
}

static int if_set_mtu(const char *ifname, int mtu)
{
	struct ifreq ifr;
	int fd, rc = 0;

	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -errno;
	memset(&ifr, 0, sizeof ifr);
	snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", ifname);
	ifr.ifr_mtu = mtu;
	if (ioctl(fd, SIOCSIFMTU, &ifr) < 0)
		rc = -errno;
	close(fd);
	return rc;
}

static int if_set_mac(const char *ifname, const u8 mac[6])
{
	struct ifreq ifr;
	int fd, rc = 0;

	fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -errno;
	memset(&ifr, 0, sizeof ifr);
	snprintf(ifr.ifr_name, sizeof ifr.ifr_name, "%s", ifname);
	ifr.ifr_hwaddr.sa_family = ARPHRD_ETHER;
	memcpy(ifr.ifr_hwaddr.sa_data, mac, 6u);
	if (ioctl(fd, SIOCSIFHWADDR, &ifr) < 0)
		rc = -errno;
	close(fd);
	return rc;
}

static u8 *rta_append(u8 *p, u16 type, const void *val, u16 len)
{
	struct rtattr rta;
	u16 total = (u16)RTA_ALIGN(RTA_LENGTH(len));

	rta.rta_len = (u16)RTA_LENGTH(len);
	rta.rta_type = type;
	memcpy(p, &rta, sizeof rta);
	if (len && val)
		memcpy(p + sizeof rta, val, len);
	if (total > RTA_LENGTH(len))
		memset(p + RTA_LENGTH(len), 0, (size_t)(total - RTA_LENGTH(len)));
	return p + total;
}

static int rtnl_send_ack(const void *msg, u32 len)
{
	u8 buf[512];
	struct sockaddr_nl sa;
	struct nlmsghdr *nlh = (struct nlmsghdr *)buf;
	int fd, rc = 0;

	fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
	if (fd < 0)
		return -errno;
	memset(&sa, 0, sizeof sa);
	sa.nl_family = AF_NETLINK;
	if (bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
		rc = -errno;
		close(fd);
		return rc;
	}
	if (send(fd, msg, len, 0) < 0) {
		rc = -errno;
	} else {
		ssize_t n = recv(fd, buf, sizeof buf, 0);
		if (n >= (ssize_t)(NLMSG_HDRLEN + sizeof(struct nlmsgerr)) &&
		    nlh->nlmsg_type == NLMSG_ERROR) {
			struct nlmsgerr *err = (struct nlmsgerr *)(buf + NLMSG_HDRLEN);
			rc = err->error;
		}
	}
	close(fd);
	return rc;
}

static int if_set_master(const char *ifname, const char *master_name)
{
	u8 buf[256];
	struct nlmsghdr *nlh = (struct nlmsghdr *)buf;
	struct ifinfomsg *ifi = (struct ifinfomsg *)(buf + NLMSG_HDRLEN);
	u32 ifidx = if_nametoindex(ifname);
	u32 master_idx = master_name ? if_nametoindex(master_name) : 0u;
	u8 *p;

	if (ifidx == 0u || (master_name && master_idx == 0u))
		return -ENODEV;

	memset(buf, 0, sizeof buf);
	nlh->nlmsg_type = RTM_SETLINK;
	nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
	nlh->nlmsg_seq = prx300_next_seq();
	ifi->ifi_family = AF_UNSPEC;
	ifi->ifi_index = (int)ifidx;

	p = buf + NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(*ifi));
	p = rta_append(p, IFLA_MASTER, &master_idx, 4u);
	nlh->nlmsg_len = (u32)(p - buf);
	return rtnl_send_ack(buf, nlh->nlmsg_len);
}

static void if_disable_ipv6(const char *ifname)
{
	char path[96];
	FILE *f;

	if (!ifname || !ifname[0])
		return;
	snprintf(path, sizeof path, "/proc/sys/net/ipv6/conf/%s/disable_ipv6", ifname);
	f = fopen(path, "w");
	if (f) {
		fputs("1\n", f);
		fclose(f);
	}
}

static u8 g_igmp_ver = 0u;
static bool g_nto1_mode = false;

static void br_set_sysfs(const char *brname, const char *attr, const char *val)
{
	char path[96];
	FILE *f;

	if (!brname || !attr || !val)
		return;
	snprintf(path, sizeof path, "/sys/class/net/%s/bridge/%s", brname, attr);
	f = fopen(path, "w");
	if (f) {
		fprintf(f, "%s\n", val);
		fclose(f);
	}
}

static void prx300_br_port_set_sysfs(const char *brname, const char *ifname,
				     const char *attr, const char *val)
{
	char path[128];
	FILE *f;

	if (!brname || !brname[0] || !ifname || !ifname[0] || !attr || !val)
		return;
	snprintf(path, sizeof path, "/sys/class/net/%s/brif/%s/%s", brname, ifname, attr);
	f = fopen(path, "w");
	if (f) {
		fprintf(f, "%s\n", val);
		fclose(f);
	}
}

static void prx300_br_port_set_isolated(const char *brname, const char *ifname, bool on)
{
	prx300_br_port_set_sysfs(brname, ifname, "isolated", on ? "1" : "0");
}

static int if_enslave_port(const char *ifname, const char *brname, bool isolate)
{
	char path[112];
	int rc = 0;

	if (!ifname || !ifname[0] || !brname || !brname[0])
		return -EINVAL;
	snprintf(path, sizeof path, "/sys/class/net/%s/brif/%s", brname, ifname);
	if (access(path, F_OK) != 0)
		rc = if_set_master(ifname, brname);
	if (rc == 0 && isolate)
		prx300_br_port_set_isolated(brname, ifname, true);
	return rc;
}

static int prx300_bridge_ensure_cfg(const char *brname)
{
	u8 buf[256];
	struct nlmsghdr *nlh = (struct nlmsghdr *)buf;
	struct ifinfomsg *ifi = (struct ifinfomsg *)(buf + NLMSG_HDRLEN);
	u8 *p, *linkinfo_start;
	int rc;

	if (if_nametoindex(brname) == 0) {
		memset(buf, 0, sizeof buf);
		nlh->nlmsg_type = RTM_NEWLINK;
		nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_CREATE | NLM_F_EXCL | NLM_F_ACK;
		nlh->nlmsg_seq = prx300_next_seq();
		ifi->ifi_family = AF_UNSPEC;

		p = buf + NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(*ifi));
		p = rta_append(p, IFLA_IFNAME, brname, (u16)(strlen(brname) + 1u));
		linkinfo_start = p;
		p = rta_append(p, IFLA_LINKINFO, NULL, 0);
		p = rta_append(p, IFLA_INFO_KIND, "bridge", 7u);
		{
			struct rtattr hdr;
			u16 len = (u16)(p - linkinfo_start);
			memcpy(&hdr, linkinfo_start, sizeof hdr);
			hdr.rta_len = len;
			memcpy(linkinfo_start, &hdr, sizeof hdr);
		}
		nlh->nlmsg_len = (u32)(p - buf);

		rc = rtnl_send_ack(buf, nlh->nlmsg_len);
		if (rc != 0 && rc != -EEXIST)
			return rc;
	}
	if_disable_ipv6(brname);
	br_set_sysfs(brname, "stp_state", "0");
	br_set_sysfs(brname, "forward_delay", "0");
	br_set_sysfs(brname, "multicast_snooping", "0");
	if (g_igmp_ver >= 1u && g_igmp_ver <= 3u)
		br_set_sysfs(brname, "multicast_igmp_version",
			     g_igmp_ver == 3u ? "3" : "2");
	return if_set_up(brname);
}

static int prx300_hex_nibble(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static bool prx300_parse_mac_str(const char *s, u8 mac[6])
{
	if (!s)
		return false;
	while (*s == ' ' || *s == '\t' || *s == '\'' || *s == '"')
		s++;
	for (int i = 0; i < 6; i++) {
		int hi = prx300_hex_nibble(s[i * 3]);
		int lo = prx300_hex_nibble(s[i * 3 + 1]);
		if (hi < 0 || lo < 0)
			return false;
		if (i < 5 && s[i * 3 + 2] != ':')
			return false;
		mac[i] = (u8)((hi << 4) | lo);
	}
	return true;
}

static bool prx300_mac_is_valid_unicast(const u8 mac[6])
{
	if ((mac[0] & 1u) != 0u)
		return false;
	for (int i = 0; i < 6; i++)
		if (mac[i] != 0u)
			return true;
	return false;
}

static bool prx300_uci_tok(const char **sp, char *out, size_t cap)
{
	const char *s = *sp;
	size_t n = 0;

	while (*s == ' ' || *s == '\t')
		s++;
	if (!*s || *s == '\n' || *s == '\r' || *s == '#') {
		*sp = s;
		if (cap)
			out[0] = '\0';
		return false;
	}
	if (*s == '\'' || *s == '"') {
		char q = *s++;
		while (*s && *s != q && *s != '\n' && *s != '\r') {
			if (n + 1u < cap)
				out[n++] = *s;
			s++;
		}
		if (*s == q)
			s++;
	} else {
		while (*s && *s != ' ' && *s != '\t' && *s != '\n' && *s != '\r' && *s != '#') {
			if (n + 1u < cap)
				out[n++] = *s;
			s++;
		}
	}
	if (cap)
		out[n] = '\0';
	*sp = s;
	return true;
}

static bool prx300_uci_opt_read(const char *path, const char *sec_name,
				 const char *opt_name, char *out, size_t cap)
{
	FILE *f = fopen(path, "re");
	char line[256];
	bool in_sec = false;

	if (!f)
		return false;
	while (fgets(line, sizeof line, f)) {
		const char *p = line;
		char kw[32], k[64], v[128];

		if (!prx300_uci_tok(&p, kw, sizeof kw))
			continue;
		if (strcmp(kw, "config") == 0) {
			in_sec = prx300_uci_tok(&p, k, sizeof k) &&
				 prx300_uci_tok(&p, v, sizeof v) &&
				 strcmp(v, sec_name) == 0;
		} else if (in_sec && strcmp(kw, "option") == 0) {
			if (prx300_uci_tok(&p, k, sizeof k) &&
			    prx300_uci_tok(&p, v, sizeof v) &&
			    strcmp(k, opt_name) == 0 && v[0]) {
				snprintf(out, cap, "%s", v);
				fclose(f);
				return true;
			}
		}
	}
	fclose(f);
	return false;
}

static bool prx300_uci_netif_claimed(const char *ifname)
{
	FILE *f;
	char line[256], cur_dev[64], cur_proto[32], cur_auto[8], cur_dis[8];
	bool in_if = false;

	if (!ifname || !ifname[0])
		return false;
	f = fopen("/etc/config/network", "re");
	if (!f)
		return false;

	cur_dev[0] = cur_proto[0] = cur_auto[0] = cur_dis[0] = '\0';
	while (fgets(line, sizeof line, f)) {
		const char *p = line;
		char kw[32], k[64], v[128];

		if (!prx300_uci_tok(&p, kw, sizeof kw))
			continue;
		if (strcmp(kw, "config") == 0) {
			if (in_if && strcmp(cur_dev, ifname) == 0 &&
			    cur_proto[0] && strcmp(cur_proto, "none") != 0 &&
			    strcmp(cur_auto, "0") != 0 &&
			    strcmp(cur_dis, "1") != 0) {
				fclose(f);
				return true;
			}
			in_if = prx300_uci_tok(&p, k, sizeof k) &&
				strcmp(k, "interface") == 0;
			cur_dev[0] = cur_proto[0] = cur_auto[0] = cur_dis[0] = '\0';
		} else if (in_if && strcmp(kw, "option") == 0) {
			if (prx300_uci_tok(&p, k, sizeof k) &&
			    prx300_uci_tok(&p, v, sizeof v)) {
				if (strcmp(k, "device") == 0 || strcmp(k, "ifname") == 0)
					snprintf(cur_dev, sizeof cur_dev, "%s", v);
				else if (strcmp(k, "proto") == 0)
					snprintf(cur_proto, sizeof cur_proto, "%s", v);
				else if (strcmp(k, "auto") == 0)
					snprintf(cur_auto, sizeof cur_auto, "%s", v);
				else if (strcmp(k, "disabled") == 0)
					snprintf(cur_dis, sizeof cur_dis, "%s", v);
			}
		}
	}
	if (in_if && strcmp(cur_dev, ifname) == 0 &&
	    cur_proto[0] && strcmp(cur_proto, "none") != 0 &&
	    strcmp(cur_auto, "0") != 0 &&
	    strcmp(cur_dis, "1") != 0) {
		fclose(f);
		return true;
	}
	fclose(f);
	return false;
}

static bool prx300_uci_device_mac(const char *path, const char *dev_name,
				   char *out, size_t cap)
{
	FILE *f = fopen(path, "re");
	char line[256], cur_name[64], cur_mac[32];
	bool in_dev = false;

	if (!f)
		return false;
	cur_name[0] = '\0';
	cur_mac[0] = '\0';
	while (fgets(line, sizeof line, f)) {
		const char *p = line;
		char kw[32], k[64], v[128];

		if (!prx300_uci_tok(&p, kw, sizeof kw))
			continue;
		if (strcmp(kw, "config") == 0) {
			if (in_dev && strcmp(cur_name, dev_name) == 0 && cur_mac[0]) {
				snprintf(out, cap, "%s", cur_mac);
				fclose(f);
				return true;
			}
			in_dev = prx300_uci_tok(&p, k, sizeof k) && strcmp(k, "device") == 0;
			cur_name[0] = '\0';
			cur_mac[0] = '\0';
			if (in_dev && prx300_uci_tok(&p, v, sizeof v))
				snprintf(cur_name, sizeof cur_name, "%s", v);
		} else if (in_dev && strcmp(kw, "option") == 0) {
			if (!prx300_uci_tok(&p, k, sizeof k) || !prx300_uci_tok(&p, v, sizeof v))
				continue;
			if (strcmp(k, "name") == 0)
				snprintf(cur_name, sizeof cur_name, "%s", v);
			else if (strcmp(k, "macaddr") == 0)
				snprintf(cur_mac, sizeof cur_mac, "%s", v);
		}
	}
	fclose(f);
	if (in_dev && strcmp(cur_name, dev_name) == 0 && cur_mac[0]) {
		snprintf(out, cap, "%s", cur_mac);
		return true;
	}
	return false;
}

static bool prx300_base_ethaddr(u8 base[6])
{
	static const u8 fallback[6] = { 0x00, 0xe0, 0x92, 0x00, 0x01, 0x40 };
	char buf[256];
	bool ok = false;
	FILE *f = fopen("/proc/cmdline", "re");

	if (f) {
		if (fgets(buf, sizeof buf, f)) {
			const char *p = strstr(buf, "ethaddr=");
			while (p && p != buf && p[-1] != ' ' && p[-1] != '\t')
				p = strstr(p + 8, "ethaddr=");
			if (p)
				ok = prx300_parse_mac_str(p + 8, base);
		}
		fclose(f);
	}
	if (!ok) {
		FILE *p = popen("fw_printenv -n ethaddr 2>/dev/null", "r");
		if (p) {
			if (fgets(buf, sizeof buf, p))
				ok = prx300_parse_mac_str(buf, base);
			pclose(p);
		}
	}
	if (!ok)
		memcpy(base, fallback, 6u);
	return ok;
}

static int prx300_eeprom_iphost_mac(u8 mac[6])
{
	static const char *const eeprom[] = {
		"/sys/bus/i2c/devices/0-0050/eeprom",
		"/sys/bus/i2c/devices/0-004e/eeprom",
		"/dev/sfp_eeprom0",
	};
	u8 sn[12];
	for (u32 i = 0; i < sizeof eeprom / sizeof eeprom[0]; i++) {
		int fd = open(eeprom[i], O_RDONLY | O_CLOEXEC);
		ssize_t n;
		if (fd < 0)
			continue;
		n = pread(fd, sn, sizeof sn, 68);
		close(fd);
		if (n == (ssize_t)sizeof sn) {
			prx300_iphost_mac_from_serial(sn, sizeof sn, mac);
			return 0;
		}
	}
	return -ENOENT;
}

void prx300_mgmt_mac(u8 mac[6])
{
	char val[64];
	u8 base_mac[6], lct_mac[6];
	bool have_base;

	/* 1. Explicit UCI gpon.onu.mgmt_mac (verbatim unicast MAC) */
	if (prx300_uci_opt_read("/etc/config/gpon", "onu", "mgmt_mac", val, sizeof val) &&
	    prx300_parse_mac_str(val, mac) && prx300_mac_is_valid_unicast(mac))
		return;

	/* 2. Explicit UCI network.mgmt / pon_mgmt / host_dev / host macaddr */
	if ((prx300_uci_opt_read("/etc/config/network", "mgmt", "macaddr", val, sizeof val) ||
	     prx300_uci_device_mac("/etc/config/network", PRX300_MGMT_IFNAME, val, sizeof val) ||
	     prx300_uci_opt_read("/etc/config/network", "host_dev", "macaddr", val, sizeof val) ||
	     prx300_uci_device_mac("/etc/config/network", "host", val, sizeof val)) &&
	    prx300_parse_mac_str(val, mac) && prx300_mac_is_valid_unicast(mac))
		return;

	/* 3. Read factory U-Boot base ethaddr */
	have_base = prx300_base_ethaddr(base_mac);

	/* 4. Lantiq-compatible LCT MAC clone: if LCT/LAN MAC was customized away from ethaddr, follow it */
	if ((prx300_uci_device_mac("/etc/config/network", "eth0_0_1_lct", val, sizeof val) &&
	     prx300_parse_mac_str(val, lct_mac) && prx300_mac_is_valid_unicast(lct_mac) &&
	     (!have_base || memcmp(lct_mac, base_mac, 6u) != 0)) ||
	    (prx300_uci_device_mac("/etc/config/network", "br-lan", val, sizeof val) &&
	     prx300_parse_mac_str(val, lct_mac) && prx300_mac_is_valid_unicast(lct_mac) &&
	     (!have_base || memcmp(lct_mac, base_mac, 6u) != 0)) ||
	    (prx300_uci_opt_read("/etc/config/network", "lct", "macaddr", val, sizeof val) &&
	     prx300_parse_mac_str(val, lct_mac) && prx300_mac_is_valid_unicast(lct_mac) &&
	     (!have_base || memcmp(lct_mac, base_mac, 6u) != 0)) ||
	    (prx300_uci_opt_read("/etc/config/network", "lan", "macaddr", val, sizeof val) &&
	     prx300_parse_mac_str(val, lct_mac) && prx300_mac_is_valid_unicast(lct_mac) &&
	     (!have_base || memcmp(lct_mac, base_mac, 6u) != 0))) {
		memcpy(mac, lct_mac, 6u);
		return;
	}

	/* 5. Default derived MAC from U-Boot ethaddr (+1 on octet 5) */
	if (have_base) {
		memcpy(mac, base_mac, 6u);
		mac[0] &= 0xfcu;
		mac[5] = (mac[5] >= 0xfeu) ? (u8)(mac[5] - 1u) : (u8)(mac[5] + 1u);
		return;
	}

	/* 6. Last resort when ethaddr is unavailable: derive from SFP EEPROM serial, else static fallback */
	if (prx300_eeprom_iphost_mac(mac) == 0)
		return;
	memcpy(mac, base_mac, 6u);
	mac[0] &= 0xfcu;
	mac[5] = (mac[5] >= 0xfeu) ? (u8)(mac[5] - 1u) : (u8)(mac[5] + 1u);
}

static bool prx300_mgmt_mac_matches(void)
{
	u8 want_mac[6], cur_mac[6];

	prx300_mgmt_mac(want_mac);
	return prx300_if_get_mac(PRX300_MGMT_IFNAME, cur_mac) &&
	       memcmp(cur_mac, want_mac, 6u) == 0;
}

static int prx300_vlan_netdev_add_ext(const char *parent, const char *ifname, u16 vid,
				      const u8 *mac, bool is_mgmt, s8 egress_pcp)
{
	u8 buf[512];
	struct nlmsghdr *nlh = (struct nlmsghdr *)buf;
	struct ifinfomsg *ifi = (struct ifinfomsg *)(buf + NLMSG_HDRLEN);
	u8 *p, *linkinfo_start, *infodata_start;
	u32 link_idx;
	int rc;

	if (!parent || !parent[0] || !ifname || !ifname[0])
		return -EINVAL;
	if (if_nametoindex(ifname) == 0) {
		link_idx = if_nametoindex(parent);
		if (link_idx == 0)
			return -ENODEV;

		memset(buf, 0, sizeof buf);
		nlh->nlmsg_type = RTM_NEWLINK;
		nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_CREATE | NLM_F_EXCL | NLM_F_ACK;
		nlh->nlmsg_seq = prx300_next_seq();
		ifi->ifi_family = AF_UNSPEC;

		p = buf + NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(*ifi));
		p = rta_append(p, IFLA_IFNAME, ifname, (u16)(strlen(ifname) + 1u));
		p = rta_append(p, IFLA_LINK, &link_idx, 4u);
		if (mac)
			p = rta_append(p, IFLA_ADDRESS, mac, 6u);

		linkinfo_start = p;
		p = rta_append(p, IFLA_LINKINFO, NULL, 0);
		p = rta_append(p, IFLA_INFO_KIND, "vlan", 5u);
		infodata_start = p;
		p = rta_append(p, IFLA_INFO_DATA, NULL, 0);
		p = rta_append(p, IFLA_VLAN_ID, &vid, 2u);
		if (egress_pcp >= 0 && egress_pcp <= 7) {
			u8 *qos_start = p;
			struct rtattr qhdr;
			p = rta_append(p, IFLA_VLAN_EGRESS_QOS, NULL, 0);
			for (u32 skb_prio = 0u; skb_prio < 8u; skb_prio++) {
				struct ifla_vlan_qos_mapping mapping = { skb_prio, (u32)egress_pcp };
				p = rta_append(p, IFLA_VLAN_QOS_MAPPING, &mapping, (u16)sizeof mapping);
			}
			memcpy(&qhdr, qos_start, sizeof qhdr);
			qhdr.rta_len = (u16)(p - qos_start);
			memcpy(qos_start, &qhdr, sizeof qhdr);
		}
		{
			struct rtattr hdr;
			u16 len = (u16)(p - infodata_start);
			memcpy(&hdr, infodata_start, sizeof hdr);
			hdr.rta_len = len;
			memcpy(infodata_start, &hdr, sizeof hdr);
			len = (u16)(p - linkinfo_start);
			memcpy(&hdr, linkinfo_start, sizeof hdr);
			hdr.rta_len = len;
			memcpy(linkinfo_start, &hdr, sizeof hdr);
		}
		nlh->nlmsg_len = (u32)(p - buf);

		rc = rtnl_send_ack(buf, nlh->nlmsg_len);
		if (rc != 0 && rc != -EEXIST)
			return rc;
	}
	if (is_mgmt)
		return if_set_up(ifname);
	if_disable_ipv6(ifname);
	return if_set_flags(ifname, IFF_UP | IFF_PROMISC);
}

static int prx300_vlan_netdev_add_pcp(const char *parent, const char *ifname, u16 vid, s8 pcp)
{
	return prx300_vlan_netdev_add_ext(parent, ifname, vid, NULL, false, pcp);
}

static int prx300_vlan_mgmt_add(const char *parent, const char *ifname, u16 vid, const u8 mac[6])
{
	if_disable_ipv6(parent);
	(void)if_set_flags(parent, IFF_UP | IFF_PROMISC);
	return prx300_vlan_netdev_add_ext(parent, ifname, vid, mac, true, -1);
}

static u16 g_mgmt_gem_id = 0u;
static s32 g_mgmt_vid = 0;
static s32 g_mgmt_rvid = 0;

static bool prx300_mgmt_is_bridge(void)
{
	return access("/sys/class/net/" PRX300_MGMT_IFNAME "/bridge", F_OK) == 0;
}

static void prx300_mgmt_del_locked(void)
{
	DIR *d = opendir("/sys/class/net/" PRX300_MGMT_IFNAME "/brif");
	if (d) {
		struct dirent *de;
		char ports[16][16];
		u32 cnt = 0u;
		while ((de = readdir(d)) != NULL && cnt < 16u) {
			if (de->d_name[0] == '.' || strlen(de->d_name) >= sizeof(ports[0]))
				continue;
			snprintf(ports[cnt++], sizeof(ports[0]), "%s", de->d_name);
		}
		closedir(d);
		for (u32 i = 0u; i < cnt; i++) {
			(void)if_set_master(ports[i], NULL);
			(void)prx300_gem_netdev_del(ports[i]);
		}
	}
	if (g_mgmt_rvid >= 1 && g_mgmt_rvid <= 4094) {
		char lan_vif[16];
		snprintf(lan_vif, sizeof lan_vif, "eth0_0.%d", g_mgmt_rvid);
		if (if_nametoindex(lan_vif) != 0u) {
			(void)if_set_master(lan_vif, NULL);
			(void)prx300_gem_netdev_del(lan_vif);
		}
	}
	if (g_mgmt_gem_id != 0u && g_mgmt_vid >= 1 && g_mgmt_vid <= 4094) {
		char gem_vif[16];
		snprintf(gem_vif, sizeof gem_vif, "gem%u.%d", (unsigned)g_mgmt_gem_id, g_mgmt_vid);
		if (if_nametoindex(gem_vif) != 0u) {
			(void)if_set_master(gem_vif, NULL);
			(void)prx300_gem_netdev_del(gem_vif);
		}
	}
	(void)prx300_gem_netdev_del(PRX300_MGMT_IFNAME);
}

static int prx300_mgmt_bridge_create(const u8 mac[6])
{
	u8 buf[256];
	struct nlmsghdr *nlh = (struct nlmsghdr *)buf;
	struct ifinfomsg *ifi = (struct ifinfomsg *)(buf + NLMSG_HDRLEN);
	u8 *p, *linkinfo_start;
	int rc;

	if (if_nametoindex(PRX300_MGMT_IFNAME) == 0u) {
		memset(buf, 0, sizeof buf);
		nlh->nlmsg_type = RTM_NEWLINK;
		nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_CREATE | NLM_F_EXCL | NLM_F_ACK;
		nlh->nlmsg_seq = prx300_next_seq();
		ifi->ifi_family = AF_UNSPEC;

		p = buf + NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(*ifi));
		p = rta_append(p, IFLA_IFNAME, PRX300_MGMT_IFNAME, (u16)(strlen(PRX300_MGMT_IFNAME) + 1u));
		linkinfo_start = p;
		p = rta_append(p, IFLA_LINKINFO, NULL, 0);
		p = rta_append(p, IFLA_INFO_KIND, "bridge", 7u);
		{
			struct rtattr hdr;
			u16 len = (u16)(p - linkinfo_start);
			memcpy(&hdr, linkinfo_start, sizeof hdr);
			hdr.rta_len = len;
			memcpy(linkinfo_start, &hdr, sizeof hdr);
		}
		nlh->nlmsg_len = (u32)(p - buf);

		rc = rtnl_send_ack(buf, nlh->nlmsg_len);
		if (rc != 0 && rc != -EEXIST)
			return rc;
	}
	br_set_sysfs(PRX300_MGMT_IFNAME, "stp_state", "0");
	br_set_sysfs(PRX300_MGMT_IFNAME, "forward_delay", "0");
	br_set_sysfs(PRX300_MGMT_IFNAME, "multicast_snooping", "0");
	(void)if_set_mac(PRX300_MGMT_IFNAME, mac);
	return if_set_up(PRX300_MGMT_IFNAME);
}

static void prx300_mgmt_apply_locked(void)
{
	char gem_if[16];
	u8 mac[6];

	if (g_mgmt_gem_id == 0u || g_mgmt_vid < 1 || g_mgmt_vid > 4094) {
		prx300_mgmt_del_locked();
		return;
	}

	snprintf(gem_if, sizeof gem_if, "gem%u", (unsigned)g_mgmt_gem_id);
	if (if_nametoindex(gem_if) == 0u)
		return;

	if (g_mgmt_rvid >= 1 && g_mgmt_rvid <= 4094) {
		char gem_vif[16], lan_vif[16];
		char p1[112], p2[112];

		snprintf(gem_vif, sizeof gem_vif, "gem%u.%d", (unsigned)g_mgmt_gem_id, g_mgmt_vid);
		snprintf(lan_vif, sizeof lan_vif, "eth0_0.%d", g_mgmt_rvid);
		if (if_nametoindex(PRX300_MGMT_IFNAME) != 0u && !prx300_mgmt_is_bridge())
			prx300_mgmt_del_locked();

		if_disable_ipv6("eth0_0");
		(void)if_set_flags("eth0_0", IFF_UP | IFF_PROMISC);
		if_disable_ipv6(gem_if);
		(void)if_set_flags(gem_if, IFF_UP | IFF_PROMISC);

		prx300_mgmt_mac(mac);
		(void)prx300_mgmt_bridge_create(mac);
		if (if_nametoindex(gem_vif) == 0u)
			(void)prx300_vlan_netdev_add_pcp(gem_if, gem_vif, (u16)g_mgmt_vid, -1);
		if (if_nametoindex(lan_vif) == 0u)
			(void)prx300_vlan_netdev_add_pcp("eth0_0", lan_vif, (u16)g_mgmt_rvid, -1);

		snprintf(p1, sizeof p1, "/sys/class/net/" PRX300_MGMT_IFNAME "/brif/%s", gem_vif);
		snprintf(p2, sizeof p2, "/sys/class/net/" PRX300_MGMT_IFNAME "/brif/%s", lan_vif);
		if (access(p1, F_OK) != 0)
			(void)if_enslave_port(gem_vif, PRX300_MGMT_IFNAME, true);
		if (access(p2, F_OK) != 0)
			(void)if_enslave_port(lan_vif, PRX300_MGMT_IFNAME, false);
		(void)if_set_up(PRX300_MGMT_IFNAME);
		return;
	}

	if (if_nametoindex(PRX300_MGMT_IFNAME) != 0u) {
		if (prx300_mgmt_is_bridge()) {
			prx300_mgmt_del_locked();
		} else {
			if_disable_ipv6(gem_if);
			(void)if_set_flags(gem_if, IFF_UP | IFF_PROMISC);
			(void)if_set_up(PRX300_MGMT_IFNAME);
			return;
		}
	}

	prx300_mgmt_mac(mac);
	(void)prx300_vlan_mgmt_add(gem_if, PRX300_MGMT_IFNAME, (u16)g_mgmt_vid, mac);
}

void prx300_mgmt_prepare(u16 gem_id, s32 olt_vid, s32 router_vid)
{
	bool have, want_br, is_br;

	if (gem_id == 0u || olt_vid < 1 || olt_vid > 4094) {
		gem_id = 0u;
		olt_vid = 0;
		router_vid = 0;
	}
	if (router_vid < 1 || router_vid > 4094)
		router_vid = 0;
	have = (if_nametoindex(PRX300_MGMT_IFNAME) != 0u);
	want_br = (gem_id != 0u && router_vid != 0);
	is_br = have && prx300_mgmt_is_bridge();
	if (gem_id != g_mgmt_gem_id || olt_vid != g_mgmt_vid || router_vid != g_mgmt_rvid ||
	    (gem_id == 0u && have) ||
	    (gem_id != 0u && have && (is_br != want_br || !prx300_mgmt_mac_matches()))) {
		prx300_mgmt_del_locked();
		g_mgmt_gem_id = 0u;
		g_mgmt_vid = 0;
		g_mgmt_rvid = 0;
	}
}

void prx300_mgmt_sync(u16 gem_id, s32 olt_vid, s32 router_vid)
{
	if (saturn_is_active())
		return;
	bool have, want_br, is_br;

	if (gem_id == 0u || olt_vid < 1 || olt_vid > 4094) {
		gem_id = 0u;
		olt_vid = 0;
		router_vid = 0;
	}
	if (router_vid < 1 || router_vid > 4094)
		router_vid = 0;
	have = (if_nametoindex(PRX300_MGMT_IFNAME) != 0u);
	want_br = (gem_id != 0u && router_vid != 0);
	is_br = have && prx300_mgmt_is_bridge();
	if (gem_id != 0u && have && (is_br != want_br || !prx300_mgmt_mac_matches())) {
		prx300_mgmt_del_locked();
		have = false;
	}
	if (gem_id == g_mgmt_gem_id && olt_vid == g_mgmt_vid && router_vid == g_mgmt_rvid &&
	    ((gem_id == 0u && !have) || (gem_id != 0u && have)))
		return;

	g_mgmt_gem_id = gem_id;
	g_mgmt_vid = olt_vid;
	g_mgmt_rvid = router_vid;
	prx300_mgmt_apply_locked();
}

#define PRX300_SVC_RULE_MAX	32u
#define PRX300_MANAGED_VLAN_MAX	64u
#define PRX300_MANAGED_BR_MAX	32u
#define PRX300_MANAGED_PORT_MAX	(PRX300_MANAGED_VLAN_MAX + 16u)

struct prx300_vlan_spec {
	char ifname[16];
	char parent[16];
	u16 vid;
	s8 pcp;
};

struct prx300_port_spec {
	char ifname[16];
	char brname[16];
	bool isolate;
};

struct prx300_svc_desired {
	struct prx300_vlan_spec vlans[PRX300_MANAGED_VLAN_MAX];
	u32 n_vlans;
	char brs[PRX300_MANAGED_BR_MAX][16];
	u32 n_brs;
	struct prx300_port_spec ports[PRX300_MANAGED_PORT_MAX];
	u32 n_ports;
};

static struct prx300_svc_rule g_svc_rules[PRX300_SVC_RULE_MAX];
static u32 g_svc_nrules = 0u;
static bool g_svc_applied = false;
static u32 g_svc_claims = 0u;
static struct prx300_vlan_spec g_cur_vlans[PRX300_MANAGED_VLAN_MAX];
static u32 g_n_cur_vlans = 0u;
static char g_managed_brs[PRX300_MANAGED_BR_MAX][16];
static u32 g_n_managed_brs = 0u;
static struct prx300_port_spec g_cur_ports[PRX300_MANAGED_PORT_MAX];
static u32 g_n_cur_ports = 0u;

static void prx300_track_name(char list[][16], u32 *cnt, u32 cap, const char *name)
{
	if (!name || !name[0])
		return;
	for (u32 i = 0; i < *cnt; i++) {
		if (strcmp(list[i], name) == 0)
			return;
	}
	if (*cnt < cap)
		snprintf(list[(*cnt)++], 16u, "%s", name);
}

static bool prx300_is_digits(const char *s)
{
	if (!s || !s[0])
		return false;
	for (const char *p = s; *p; p++) {
		if (*p < '0' || *p > '9')
			return false;
	}
	return true;
}

static bool prx300_is_managed_vlan_name(const char *name)
{
	if (!name || !name[0])
		return false;
	if (strncmp(name, "eth0_0.", 7) == 0)
		return prx300_is_digits(name + 7);
	if (strncmp(name, "gem", 3) == 0) {
		const char *dot = strchr(name + 3, '.');
		if (!dot || dot == name + 3)
			return false;
		for (const char *p = name + 3; p < dot; p++) {
			if (*p < '0' || *p > '9')
				return false;
		}
		return prx300_is_digits(dot + 1);
	}
	return false;
}

static bool prx300_is_managed_br_name(const char *name)
{
	if (!name || !name[0])
		return false;
	if (strcmp(name, "swu0") == 0 || strcmp(name, "sw1") == 0)
		return true;
	if (strncmp(name, "swv", 3) == 0)
		return prx300_is_digits(name + 3);
	return false;
}

static bool prx300_is_data_gem_name(const char *name)
{
	return name && strncmp(name, "gem", 3) == 0 && prx300_is_digits(name + 3);
}

static bool prx300_is_data_tcont_name(const char *name)
{
	return name && strncmp(name, "tcont", 5) == 0 && prx300_is_digits(name + 5);
}

static void prx300_vlan_del_clean(const char *ifname)
{
	if (!ifname || !ifname[0] || if_nametoindex(ifname) == 0u)
		return;
	(void)if_set_master(ifname, NULL);
	(void)prx300_gem_netdev_del(ifname);
}

static void prx300_del_vlan_children_of(const char *parent)
{
	DIR *d;
	struct dirent *de;
	char names[64][16];
	u32 cnt = 0u;
	size_t plen;

	if (!parent || !parent[0])
		return;
	plen = strlen(parent);
	d = opendir("/sys/class/net");
	if (d) {
		while ((de = readdir(d)) != NULL && cnt < 64u) {
			size_t len = strlen(de->d_name);
			if (de->d_name[0] == '.' || len >= sizeof(names[0]))
				continue;
			if (strncmp(de->d_name, parent, plen) == 0 &&
			    de->d_name[plen] == '.' &&
			    prx300_is_digits(de->d_name + plen + 1u)) {
				snprintf(names[cnt++], sizeof(names[0]), "%s", de->d_name);
			}
		}
		closedir(d);
	}
	for (u32 k = 0u; k < cnt; k++)
		prx300_vlan_del_clean(names[k]);

	{
		u32 keep_v = 0u;
		for (u32 i = 0u; i < g_n_cur_vlans; i++) {
			if (strcmp(g_cur_vlans[i].parent, parent) != 0)
				g_cur_vlans[keep_v++] = g_cur_vlans[i];
		}
		g_n_cur_vlans = keep_v;
	}
	{
		u32 keep_p = 0u;
		for (u32 i = 0u; i < g_n_cur_ports; i++) {
			bool is_child = (strncmp(g_cur_ports[i].ifname, parent, plen) == 0 &&
					 g_cur_ports[i].ifname[plen] == '.' &&
					 prx300_is_digits(g_cur_ports[i].ifname + plen + 1u));
			if (!is_child && strcmp(g_cur_ports[i].ifname, parent) != 0)
				g_cur_ports[keep_p++] = g_cur_ports[i];
		}
		g_n_cur_ports = keep_p;
	}
	if (if_nametoindex(parent) != 0u)
		(void)if_set_master(parent, NULL);
}

static void prx300_netdev_del_matching(bool (*match)(const char *), bool unenslave)
{
	DIR *d;
	struct dirent *de;
	char names[128][16];
	u32 cnt = 0u;

	if (!match)
		return;
	d = opendir("/sys/class/net");
	if (!d)
		return;
	while ((de = readdir(d)) != NULL && cnt < 128u) {
		size_t len;
		if (de->d_name[0] == '.')
			continue;
		len = strlen(de->d_name);
		if (len == 0u || len >= sizeof(names[0]))
			continue;
		if (match(de->d_name))
			snprintf(names[cnt++], sizeof(names[0]), "%s", de->d_name);
	}
	closedir(d);

	for (u32 k = 0u; k < cnt; k++) {
		if (unenslave)
			(void)if_set_master(names[k], NULL);
		(void)prx300_gem_netdev_del(names[k]);
	}
}

static void prx300_svc_teardown(void)
{
	bool legacy_brlan = (access("/sys/class/net/br-lan/brif/eth0_0", F_OK) == 0);

	for (u32 i = 0u; i < g_n_cur_ports; i++) {
		if (legacy_brlan && strcmp(g_cur_ports[i].ifname, "eth0_0") == 0)
			continue;
		if (if_nametoindex(g_cur_ports[i].ifname) != 0u)
			(void)if_set_master(g_cur_ports[i].ifname, NULL);
	}
	g_n_cur_ports = 0u;

	for (u32 i = 0u; i < g_n_cur_vlans; i++)
		prx300_vlan_del_clean(g_cur_vlans[i].ifname);
	g_n_cur_vlans = 0u;
	prx300_netdev_del_matching(prx300_is_managed_vlan_name, true);

	if (!legacy_brlan &&
	    (access("/sys/class/net/swu0/brif/eth0_0", F_OK) == 0 ||
	     access("/sys/class/net/sw1/brif/eth0_0", F_OK) == 0)) {
		(void)if_set_master("eth0_0", NULL);
	}

	for (u32 i = 0u; i < g_n_managed_brs; i++)
		(void)prx300_gem_netdev_del(g_managed_brs[i]);
	g_n_managed_brs = 0u;
	prx300_netdev_del_matching(prx300_is_managed_br_name, false);
}

static bool prx300_vlan_spec_equal(const struct prx300_vlan_spec *a,
				   const struct prx300_vlan_spec *b)
{
	return strcmp(a->parent, b->parent) == 0 &&
	       a->vid == b->vid &&
	       a->pcp == b->pcp;
}

static int prx300_find_vlan_spec(const struct prx300_vlan_spec *list, u32 cnt,
				 const char *ifname)
{
	for (u32 i = 0u; i < cnt; i++) {
		if (strcmp(list[i].ifname, ifname) == 0)
			return (int)i;
	}
	return -1;
}

static int prx300_find_br_name(const char list[][16], u32 cnt, const char *brname)
{
	for (u32 i = 0u; i < cnt; i++) {
		if (strcmp(list[i], brname) == 0)
			return (int)i;
	}
	return -1;
}

static int prx300_find_port_spec(const struct prx300_port_spec *list, u32 cnt,
				 const char *ifname)
{
	for (u32 i = 0u; i < cnt; i++) {
		if (strcmp(list[i].ifname, ifname) == 0)
			return (int)i;
	}
	return -1;
}

static void prx300_want_vlan(struct prx300_svc_desired *d, const char *parent,
			     const char *ifname, u16 vid, s8 pcp)
{
	int idx;

	if (!parent || !parent[0] || !ifname || !ifname[0])
		return;
	idx = prx300_find_vlan_spec(d->vlans, d->n_vlans, ifname);
	if (idx >= 0) {
		if (d->vlans[idx].pcp < 0 && pcp >= 0 && pcp <= 7)
			d->vlans[idx].pcp = pcp;
		return;
	}
	if (d->n_vlans >= PRX300_MANAGED_VLAN_MAX)
		return;
	snprintf(d->vlans[d->n_vlans].ifname, sizeof(d->vlans[0].ifname), "%s", ifname);
	snprintf(d->vlans[d->n_vlans].parent, sizeof(d->vlans[0].parent), "%s", parent);
	d->vlans[d->n_vlans].vid = vid;
	d->vlans[d->n_vlans].pcp = (pcp >= 0 && pcp <= 7) ? pcp : -1;
	d->n_vlans++;
}

static void prx300_want_br(struct prx300_svc_desired *d, const char *brname)
{
	prx300_track_name(d->brs, &d->n_brs, PRX300_MANAGED_BR_MAX, brname);
}

static void prx300_want_port(struct prx300_svc_desired *d, const char *ifname,
			     const char *brname, bool isolate)
{
	int idx;

	if (!ifname || !ifname[0] || !brname || !brname[0])
		return;
	idx = prx300_find_port_spec(d->ports, d->n_ports, ifname);
	if (idx >= 0) {
		snprintf(d->ports[idx].brname, sizeof(d->ports[0].brname), "%s", brname);
		d->ports[idx].isolate = isolate;
		return;
	}
	if (d->n_ports >= PRX300_MANAGED_PORT_MAX)
		return;
	snprintf(d->ports[d->n_ports].ifname, sizeof(d->ports[0].ifname), "%s", ifname);
	snprintf(d->ports[d->n_ports].brname, sizeof(d->ports[0].brname), "%s", brname);
	d->ports[d->n_ports].isolate = isolate;
	d->n_ports++;
}

static s8 prx300_lan_pcp_for_vid(s32 vid)
{
	s8 fb = -1;

	for (u32 i = 0; i < g_svc_nrules; i++) {
		const struct prx300_svc_rule *r = &g_svc_rules[i];
		if (r->router_vid != vid || r->router_pcp < 0 || r->router_pcp > 7)
			continue;
		if (r->mc)
			return r->router_pcp;
		if (fb < 0)
			fb = r->router_pcp;
	}
	return fb;
}

static bool prx300_svc_rules_equal(const struct prx300_svc_rule *a,
				   const struct prx300_svc_rule *b, u32 cnt)
{
	for (u32 i = 0; i < cnt; i++) {
		if (a[i].gem_id != b[i].gem_id ||
		    a[i].router_vid != b[i].router_vid ||
		    a[i].olt_vid != b[i].olt_vid ||
		    a[i].router_pcp != b[i].router_pcp ||
		    a[i].olt_pcp != b[i].olt_pcp ||
		    a[i].mc != b[i].mc)
			return false;
	}
	return true;
}

static void prx300_br_classify(const struct prx300_svc_desired *d, const char *brname,
			       bool *has_mc, bool *has_uc)
{
	*has_mc = false;
	*has_uc = false;
	for (u32 i = 0u; i < d->n_ports; i++) {
		const struct prx300_port_spec *wp = &d->ports[i];
		unsigned long gid;
		char *end = NULL;

		if (strcmp(wp->brname, brname) != 0)
			continue;
		if (strncmp(wp->ifname, "gem", 3) != 0)
			continue;
		gid = strtoul(wp->ifname + 3, &end, 10);
		if (!end || end == wp->ifname + 3 || (*end != '\0' && *end != '.'))
			continue;
		for (u32 j = 0u; j < g_svc_nrules; j++) {
			if ((unsigned long)g_svc_rules[j].gem_id != gid)
				continue;
			if (g_svc_rules[j].mc)
				*has_mc = true;
			else
				*has_uc = true;
		}
	}
}

static void prx300_br_apply_mcast_cfg(const char *brname, bool has_mc, bool has_uc)
{
	br_set_sysfs(brname, "multicast_snooping", has_mc ? "1" : "0");
	if (has_mc) {
		br_set_sysfs(brname, "multicast_querier", has_uc ? "0" : "1");
		br_set_sysfs(brname, "multicast_igmp_version",
			     g_igmp_ver == 3u ? "3" : "2");
	}
}

/* Rule i has a claimed GEM device: bit i set (the UCI interface owns that device) */
static u32 prx300_svc_claim_mask(const struct prx300_svc_rule *rules, u32 nr)
{
	u32 mask = 0u;
	if (!rules)
		return mask;
	for (u32 i = 0; i < nr && i < 32u; i++) {
		const struct prx300_svc_rule *r = &rules[i];
		char gem_if[16], gem_vif[24];
		if (r->mc)
			continue;
		snprintf(gem_if, sizeof gem_if, "gem%u", (unsigned)r->gem_id);
		if (r->router_vid >= 1 && r->router_vid <= 4094 &&
		    r->olt_vid >= 1 && r->olt_vid <= 4094) {
			snprintf(gem_vif, sizeof gem_vif, "%s.%d", gem_if, r->olt_vid);
			if (prx300_uci_netif_claimed(gem_vif))
				mask |= 1u << i;
		} else if (r->router_vid == PRX300_SVC_VID_UNTAGGED &&
			   r->olt_vid >= 1 && r->olt_vid <= 4094) {
			snprintf(gem_vif, sizeof gem_vif, "%s.%d", gem_if, r->olt_vid);
			if (prx300_uci_netif_claimed(gem_vif))
				mask |= 1u << i;
		} else if ((r->router_vid == PRX300_SVC_VID_UNTAGGED || r->router_vid == PRX300_SVC_VID_ANY) &&
			   (r->olt_vid == PRX300_SVC_VID_UNTAGGED || r->olt_vid == PRX300_SVC_VID_ANY)) {
			if (prx300_uci_netif_claimed(gem_if))
				mask |= 1u << i;
		}
	}
	return mask;
}

/* True if ifname is the GEM VLAN subinterface of a claimed rule (it belongs to netifd) */
static bool prx300_claim_vif(const struct prx300_svc_rule *rules, u32 nr, u32 claims, const char *ifname)
{
	for (u32 i = 0; i < nr && i < 32u; i++) {
		const struct prx300_svc_rule *r = &rules[i];
		char gem_vif[24];
		if (!(claims & (1u << i)) || r->mc || r->olt_vid < 1 || r->olt_vid > 4094)
			continue;
		if (r->router_vid != PRX300_SVC_VID_UNTAGGED &&
		    (r->router_vid < 1 || r->router_vid > 4094))
			continue;
		snprintf(gem_vif, sizeof gem_vif, "gem%u.%d", (unsigned)r->gem_id, r->olt_vid);
		if (strcmp(gem_vif, ifname) == 0)
			return true;
	}
	return false;
}

static void prx300_want_swv(struct prx300_svc_desired *d, s32 rvid, char br_out[16])
{
	char lan_vif[16];
	s8 lan_pcp = prx300_lan_pcp_for_vid(rvid);

	snprintf(lan_vif, sizeof lan_vif, "eth0_0.%d", rvid);
	snprintf(br_out, 16u, "swv%d", rvid);
	prx300_want_vlan(d, "eth0_0", lan_vif, (u16)rvid, lan_pcp);
	prx300_want_br(d, br_out);
	prx300_want_port(d, lan_vif, br_out, false);
}

static void prx300_want_tagged(struct prx300_svc_desired *d, const char *gem_if,
			       u16 gem_id, s32 rvid, s32 ovid, s8 gpcp)
{
	char gem_vif[16], br[16];

	snprintf(gem_vif, sizeof gem_vif, "gem%u.%d", (unsigned)gem_id, ovid);
	prx300_want_swv(d, rvid, br);
	prx300_want_vlan(d, gem_if, gem_vif, (u16)ovid, gpcp);
	prx300_want_port(d, gem_vif, br, true);
}

static void prx300_want_tagged_nto1(struct prx300_svc_desired *d, const char *gem_if,
				    u16 gem_id, s32 rvid, s32 ovid, s8 gpcp)
{
	char gem_vif[16], lan_vif[16], br[16];
	s8 lan_pcp = prx300_lan_pcp_for_vid(rvid);

	snprintf(gem_vif, sizeof gem_vif, "gem%u.%d", (unsigned)gem_id, ovid);
	snprintf(lan_vif, sizeof lan_vif, "eth0_0.%d", rvid);
	snprintf(br, sizeof br, "swv%d", ovid);
	prx300_want_vlan(d, "eth0_0", lan_vif, (u16)rvid, lan_pcp);
	prx300_want_vlan(d, gem_if, gem_vif, (u16)ovid, gpcp);
	prx300_want_br(d, br);
	/* Router VLAN ports are isolated from each other; GEM port is non-isolated so MAC learning works both ways */
	prx300_want_port(d, lan_vif, br, true);
	prx300_want_port(d, gem_vif, br, false);
}

static bool prx300_rule_is_nto1(u16 gem_id, s32 ovid, s32 rvid)
{
	if (!g_nto1_mode)
		return false;
	for (u32 j = 0; j < g_svc_nrules; j++) {
		const struct prx300_svc_rule *o = &g_svc_rules[j];
		if (!o->mc && o->gem_id == gem_id && o->olt_vid == ovid &&
		    o->router_vid >= 1 && o->router_vid <= 4094 &&
		    o->router_vid != rvid)
			return true;
	}
	return false;
}

static void prx300_want_untag(struct prx300_svc_desired *d, const char *gem_if,
			      u16 gem_id, s32 ovid, s8 gpcp, bool legacy_brlan)
{
	char gem_vif[16];

	snprintf(gem_vif, sizeof gem_vif, "gem%u.%d", (unsigned)gem_id, ovid);
	prx300_want_vlan(d, gem_if, gem_vif, (u16)ovid, gpcp);
	if (legacy_brlan) {
		prx300_want_port(d, gem_vif, "br-lan", true);
	} else {
		prx300_want_br(d, "swu0");
		prx300_want_port(d, "eth0_0", "swu0", false);
		prx300_want_port(d, gem_vif, "swu0", true);
	}
}

static void prx300_want_transp(struct prx300_svc_desired *d, const char *gem_if,
			       bool legacy_brlan)
{
	if (legacy_brlan) {
		prx300_want_port(d, gem_if, "br-lan", true);
	} else {
		int eidx = prx300_find_port_spec(d->ports, d->n_ports, "eth0_0");
		if (eidx >= 0 && strcmp(d->ports[eidx].brname, "sw1") != 0)
			return;
		prx300_want_br(d, "sw1");
		if (eidx < 0)
			prx300_want_port(d, "eth0_0", "sw1", false);
		prx300_want_port(d, gem_if, "sw1", true);
	}
}

static void prx300_svc_apply_locked(void)
{
	static struct prx300_svc_desired d;
	bool legacy_brlan, has_untag = false;
	bool want_v_kept[PRX300_MANAGED_VLAN_MAX];
	char base_gems[32][16];
	u32 n_base_gems = 0u;

	if (g_svc_nrules == 0u) {
		prx300_svc_teardown();
		g_svc_applied = true;
		g_svc_claims = 0u;
		return;
	}

	{
		u32 claims = prx300_svc_claim_mask(g_svc_rules, g_svc_nrules);
		g_svc_claims = claims;
	}

	memset(&d, 0, sizeof d);
	memset(want_v_kept, 0, sizeof want_v_kept);
	legacy_brlan = (access("/sys/class/net/br-lan/brif/eth0_0", F_OK) == 0);

	/* Detect whether any active rule claims untagged eth0_0 via swu0 (e.g. uvlan PVID),
	 * so a co-existing transparent (any->any) rule cannot hijack the base GEM into an orphan sw1. */
	for (u32 i = 0; i < g_svc_nrules; i++) {
		const struct prx300_svc_rule *r = &g_svc_rules[i];
		char gem_if[16];
		if (r->router_vid == PRX300_SVC_VID_UNTAGGED &&
		    r->olt_vid >= 1 && r->olt_vid <= 4094) {
			snprintf(gem_if, sizeof gem_if, "gem%u", (unsigned)r->gem_id);
			if (if_nametoindex(gem_if) != 0u) {
				has_untag = true;
				break;
			}
		}
	}

	for (u32 i = 0; i < g_svc_nrules; i++) {
		const struct prx300_svc_rule *r = &g_svc_rules[i];
		char gem_if[16];

		snprintf(gem_if, sizeof gem_if, "gem%u", (unsigned)r->gem_id);
		if (if_nametoindex(gem_if) == 0u)
			continue;
		prx300_track_name(base_gems, &n_base_gems, 32u, gem_if);

		if (r->router_vid >= 1 && r->router_vid <= 4094 &&
		    r->olt_vid >= 1 && r->olt_vid <= 4094) {
			/* Case 1: Tagged <-> Tagged (N:1 shared bridge when multiple router VIDs share one OLT VID).
			 * If an active L3 UCI interface (e.g. PPPoE/DHCP WAN) claims gem<id>.<olt_vid>,
			 * leave that VLAN subinterface unbridged for netifd instead of deleting/enslaving it. */
			char gem_vif[24];
			snprintf(gem_vif, sizeof gem_vif, "%s.%d", gem_if, r->olt_vid);
			if (!r->mc && (g_svc_claims & (1u << i)))
				continue;
			if (!r->mc && prx300_rule_is_nto1(r->gem_id, r->olt_vid, r->router_vid))
				prx300_want_tagged_nto1(&d, gem_if, r->gem_id, r->router_vid,
							r->olt_vid, r->olt_pcp);
			else
				prx300_want_tagged(&d, gem_if, r->gem_id, r->router_vid,
						   r->olt_vid, r->olt_pcp);
		} else if (r->router_vid == PRX300_SVC_VID_UNTAGGED &&
			   r->olt_vid >= 1 && r->olt_vid <= 4094) {
			/* Case 2: Untagged on Router <-> Tagged on OLT.
			 * If another rule for the same GEM + OLT VID already bridges it
			 * tagged (e.g. tvlan overrides an overlapping uvlan), do not
			 * steal gem<id>.<olt_vid> back into swu0. */
			char gem_vif[24];
			bool shadowed = false;
			snprintf(gem_vif, sizeof gem_vif, "%s.%d", gem_if, r->olt_vid);
			if (!r->mc && (g_svc_claims & (1u << i)))
				continue;
			for (u32 j = 0; j < g_svc_nrules; j++) {
				const struct prx300_svc_rule *o = &g_svc_rules[j];
				if (o->gem_id == r->gem_id && o->olt_vid == r->olt_vid &&
				    o->router_vid >= 1 && o->router_vid <= 4094) {
					shadowed = true;
					break;
				}
			}
			if (!shadowed)
				prx300_want_untag(&d, gem_if, r->gem_id, r->olt_vid,
						  r->olt_pcp, legacy_brlan);
		} else if ((!r->mc &&
			    (r->router_vid == PRX300_SVC_VID_UNTAGGED || r->router_vid == PRX300_SVC_VID_ANY) &&
			    (r->olt_vid == PRX300_SVC_VID_UNTAGGED || r->olt_vid == PRX300_SVC_VID_ANY)) ||
			   (r->mc && r->router_vid == PRX300_SVC_VID_UNTAGGED &&
			    (r->olt_vid == PRX300_SVC_VID_UNTAGGED || r->olt_vid == PRX300_SVC_VID_ANY))) {
			/* Case 3: Transparent Unicast or explicit untagged Multicast */
			if (!r->mc && (g_svc_claims & (1u << i)))
				continue;
			if (!has_untag)
				prx300_want_transp(&d, gem_if, legacy_brlan);
		} else if (r->mc && r->router_vid >= 1 && r->router_vid <= 4094 &&
			   (r->olt_vid == PRX300_SVC_VID_UNTAGGED || r->olt_vid == PRX300_SVC_VID_ANY)) {
			/* Case 4a: Multicast to specific router VLAN without explicit OLT VID (e.g. mcast_vlan='43@5') */
			char br[16];
			prx300_want_swv(&d, r->router_vid, br);
			if (r->olt_vid == PRX300_SVC_VID_UNTAGGED) {
				prx300_want_port(&d, gem_if, br, true);
			} else {
				bool matched = false;
				for (u32 j = 0; j < g_svc_nrules; j++) {
					const struct prx300_svc_rule *u = &g_svc_rules[j];
					if (!u->mc && u->router_vid == r->router_vid &&
					    u->olt_vid >= 1 && u->olt_vid <= 4094) {
						prx300_want_tagged(&d, gem_if, r->gem_id, r->router_vid,
								   u->olt_vid, -1);
						matched = true;
					}
				}
				if (!matched)
					prx300_want_tagged(&d, gem_if, r->gem_id, r->router_vid,
							   r->router_vid, -1);
			}
		} else if (r->mc && r->router_vid == PRX300_SVC_VID_ANY &&
			   r->olt_vid == PRX300_SVC_VID_ANY) {
			/* Case 4b: Multicast GEM without OLT ME 309/310 or user mcast_vlan — mirror unicast services */
			bool matched = false;
			for (u32 j = 0; j < g_svc_nrules; j++) {
				const struct prx300_svc_rule *u = &g_svc_rules[j];
				if (u->mc)
					continue;
				if (u->router_vid >= 1 && u->router_vid <= 4094 &&
				    u->olt_vid >= 1 && u->olt_vid <= 4094) {
					prx300_want_tagged(&d, gem_if, r->gem_id, u->router_vid,
							   u->olt_vid, -1);
					matched = true;
				} else if (u->router_vid == PRX300_SVC_VID_UNTAGGED &&
					   u->olt_vid >= 1 && u->olt_vid <= 4094) {
					prx300_want_untag(&d, gem_if, r->gem_id, u->olt_vid,
							  -1, legacy_brlan);
					matched = true;
				} else if (!has_untag &&
					   (u->router_vid == PRX300_SVC_VID_UNTAGGED || u->router_vid == PRX300_SVC_VID_ANY) &&
					   (u->olt_vid == PRX300_SVC_VID_UNTAGGED || u->olt_vid == PRX300_SVC_VID_ANY)) {
					prx300_want_transp(&d, gem_if, legacy_brlan);
					matched = true;
				}
			}
			if (!matched && !has_untag)
				prx300_want_transp(&d, gem_if, legacy_brlan);
		}
	}

	/* 1. Un-enslave removed, moved, or recreating ports before deleting VLANs/bridges */
	for (u32 i = 0u; i < g_n_cur_ports; i++) {
		const struct prx300_port_spec *cp = &g_cur_ports[i];
		int wp_idx = prx300_find_port_spec(d.ports, d.n_ports, cp->ifname);
		int cv_idx = prx300_find_vlan_spec(g_cur_vlans, g_n_cur_vlans, cp->ifname);
		int wv_idx = prx300_find_vlan_spec(d.vlans, d.n_vlans, cp->ifname);
		bool master_chg = (wp_idx < 0) || (strcmp(cp->brname, d.ports[wp_idx].brname) != 0);
		bool vlan_chg = (cv_idx >= 0) &&
				(wv_idx < 0 ||
				 !prx300_vlan_spec_equal(&g_cur_vlans[cv_idx], &d.vlans[wv_idx]) ||
				 if_nametoindex(cp->ifname) == 0u);

		if (legacy_brlan && strcmp(cp->ifname, "eth0_0") == 0)
			continue;
		if ((master_chg || vlan_chg) && if_nametoindex(cp->ifname) != 0u)
			(void)if_set_master(cp->ifname, NULL);
	}

	/* 2. Delete removed or changed VLAN netdevs (the claimed GEM VLAN subinterface
	 * belongs to the UCI interface: keep it and its state for netifd) */
	for (u32 i = 0u; i < g_n_cur_vlans; i++) {
		int wv_idx = prx300_find_vlan_spec(d.vlans, d.n_vlans, g_cur_vlans[i].ifname);
		if (wv_idx < 0 || !prx300_vlan_spec_equal(&g_cur_vlans[i], &d.vlans[wv_idx])) {
			if (prx300_claim_vif(g_svc_rules, g_svc_nrules, g_svc_claims, g_cur_vlans[i].ifname))
				continue;
			prx300_vlan_del_clean(g_cur_vlans[i].ifname);
		}
	}

	/* 3. Delete bridges no longer needed (now empty of ports) */
	for (u32 i = 0u; i < g_n_managed_brs; i++) {
		if (prx300_find_br_name(d.brs, d.n_brs, g_managed_brs[i]) < 0)
			(void)prx300_gem_netdev_del(g_managed_brs[i]);
	}

	/* 4. Ensure base interfaces (eth0_0 + active GEMs) remain UP and PROMISC */
	if_disable_ipv6("eth0_0");
	/* Align eth0_0 hardware MTU with ME 11 Max frame size (2000 - 18 = 1982,
	 * matching 8311 libponnet.so) so 1500B IPoE + VLAN/QinQ frames pass cleanly. */
	(void)if_set_mtu("eth0_0", 1982);
	(void)if_set_flags("eth0_0", IFF_UP | IFF_PROMISC);
	for (u32 i = 0u; i < n_base_gems; i++) {
		if_disable_ipv6(base_gems[i]);
		(void)if_set_mtu(base_gems[i], 1982);
		(void)if_set_flags(base_gems[i], IFF_UP | IFF_PROMISC);
	}

	/* 5. Create missing or changed VLAN subinterfaces; skip identical existing ones */
	for (u32 i = 0u; i < d.n_vlans; i++) {
		int cv_idx = prx300_find_vlan_spec(g_cur_vlans, g_n_cur_vlans, d.vlans[i].ifname);
		bool exists = (if_nametoindex(d.vlans[i].ifname) != 0u);
		if (cv_idx >= 0 && prx300_vlan_spec_equal(&g_cur_vlans[cv_idx], &d.vlans[i]) && exists) {
			want_v_kept[i] = true;
			continue;
		}
		if (exists)
			prx300_vlan_del_clean(d.vlans[i].ifname);
		(void)prx300_vlan_netdev_add_pcp(d.vlans[i].parent, d.vlans[i].ifname,
						 d.vlans[i].vid, d.vlans[i].pcp);
	}
	for (u32 i = 0u; i < d.n_vlans; i++) {
		(void)if_set_mtu(d.vlans[i].ifname, 1982);
		(void)if_set_flags(d.vlans[i].ifname, IFF_UP | IFF_PROMISC);
	}

	/* 6. Ensure missing bridges and apply multicast snooping policy */
	for (u32 i = 0u; i < d.n_brs; i++) {
		bool has_mc = false, has_uc = false;

		prx300_br_classify(&d, d.brs[i], &has_mc, &has_uc);
		if (prx300_find_br_name(g_managed_brs, g_n_managed_brs, d.brs[i]) < 0 ||
		    if_nametoindex(d.brs[i]) == 0u)
			(void)prx300_bridge_ensure_cfg(d.brs[i]);
		if (if_nametoindex(d.brs[i]) != 0u)
			prx300_br_apply_mcast_cfg(d.brs[i], has_mc, has_uc);
	}

	/* 7. Enslave missing, moved, or recreated bridge ports; skip unchanged ones */
	for (u32 i = 0u; i < d.n_ports; i++) {
		const struct prx300_port_spec *wp = &d.ports[i];
		int wv_idx = prx300_find_vlan_spec(d.vlans, d.n_vlans, wp->ifname);
		bool recreated = (wv_idx >= 0 && !want_v_kept[wv_idx]);
		int cp_idx = prx300_find_port_spec(g_cur_ports, g_n_cur_ports, wp->ifname);
		char brif_path[112];
		bool in_br, has_mc = false, has_uc = false;

		prx300_br_classify(&d, wp->brname, &has_mc, &has_uc);
		snprintf(brif_path, sizeof brif_path, "/sys/class/net/%s/brif/%s",
			 wp->brname, wp->ifname);
		in_br = (access(brif_path, F_OK) == 0);
		if (!recreated && cp_idx >= 0 &&
		    strcmp(g_cur_ports[cp_idx].brname, wp->brname) == 0 && in_br) {
			if (g_cur_ports[cp_idx].isolate != wp->isolate)
				prx300_br_port_set_isolated(wp->brname, wp->ifname, wp->isolate);
		} else if (if_nametoindex(wp->brname) != 0u && if_nametoindex(wp->ifname) != 0u) {
			(void)if_enslave_port(wp->ifname, wp->brname, wp->isolate);
			if (!wp->isolate)
				prx300_br_port_set_isolated(wp->brname, wp->ifname, false);
		}
		if (has_mc && access(brif_path, F_OK) == 0) {
			if (strncmp(wp->ifname, "gem", 3) == 0)
				prx300_br_port_set_sysfs(wp->brname, wp->ifname,
							 "multicast_router", "2");
			else
				prx300_br_port_set_sysfs(wp->brname, wp->ifname,
							 "multicast_fast_leave", "1");
		}
	}

	/* 7b. Raise bridge MTU and ensure every managed bridge is UP */
	for (u32 i = 0u; i < d.n_brs; i++) {
		(void)if_set_mtu(d.brs[i], 1982);
		(void)if_set_up(d.brs[i]);
	}

	/* 8. Commit tracked active state */
	g_n_cur_vlans = 0u;
	for (u32 i = 0u; i < d.n_vlans && g_n_cur_vlans < PRX300_MANAGED_VLAN_MAX; i++) {
		if (if_nametoindex(d.vlans[i].ifname) != 0u)
			g_cur_vlans[g_n_cur_vlans++] = d.vlans[i];
	}
	g_n_managed_brs = 0u;
	for (u32 i = 0u; i < d.n_brs; i++) {
		if (if_nametoindex(d.brs[i]) != 0u)
			prx300_track_name(g_managed_brs, &g_n_managed_brs,
					  PRX300_MANAGED_BR_MAX, d.brs[i]);
	}
	g_n_cur_ports = 0u;
	for (u32 i = 0u; i < d.n_ports && g_n_cur_ports < PRX300_MANAGED_PORT_MAX; i++) {
		char brif_path[112];
		snprintf(brif_path, sizeof brif_path, "/sys/class/net/%s/brif/%s",
			 d.ports[i].brname, d.ports[i].ifname);
		if (access(brif_path, F_OK) == 0)
			g_cur_ports[g_n_cur_ports++] = d.ports[i];
	}
	g_svc_applied = true;
}

void prx300_igmp_ver_set(u8 ver)
{
	u8 norm = (ver >= 1u && ver <= 3u) ? ver : 0u;
	const char *sval = (norm == 3u) ? "3" : "2";

	if (norm == g_igmp_ver)
		return;
	g_igmp_ver = norm;
	if (g_igmp_ver == 0u)
		return;
	for (u32 i = 0; i < g_n_managed_brs; i++)
		br_set_sysfs(g_managed_brs[i], "multicast_igmp_version", sval);
}

void prx300_nto1_mode_set(bool enable)
{
	if (g_nto1_mode != enable) {
		g_nto1_mode = enable;
		g_svc_applied = false;
	}
}

void prx300_svc_ensure_up(void)
{
	if (saturn_is_active())
		return;
	if (!g_svc_applied)
		return;
	(void)if_set_flags("eth0_0", IFF_UP | IFF_PROMISC);
	for (u32 i = 0u; i < g_svc_nrules; i++) {
		char gem_if[16];
		snprintf(gem_if, sizeof gem_if, "gem%u", (unsigned)g_svc_rules[i].gem_id);
		if (if_nametoindex(gem_if) != 0u)
			(void)if_set_flags(gem_if, IFF_UP | IFF_PROMISC);
	}
	for (u32 i = 0u; i < g_n_cur_vlans; i++) {
		if (if_nametoindex(g_cur_vlans[i].ifname) != 0u)
			(void)if_set_flags(g_cur_vlans[i].ifname, IFF_UP | IFF_PROMISC);
	}
	for (u32 i = 0u; i < g_n_managed_brs; i++) {
		if (if_nametoindex(g_managed_brs[i]) != 0u)
			(void)if_set_up(g_managed_brs[i]);
	}
}

void prx300_svc_sync(const struct prx300_svc_rule *rules, u32 nrules)
{
	if (saturn_is_active()) {
		saturn_svc_sync(rules, nrules);
		return;
	}
	u32 cnt = nrules > PRX300_SVC_RULE_MAX ? PRX300_SVC_RULE_MAX : nrules;
	u32 claims = prx300_svc_claim_mask(rules, cnt);

	if (g_svc_applied && cnt == g_svc_nrules &&
	    (cnt == 0u || prx300_svc_rules_equal(g_svc_rules, rules, cnt)) &&
	    claims == g_svc_claims) {
		prx300_svc_ensure_up();
		return;
	}

	if (cnt && rules)
		memcpy(g_svc_rules, rules, cnt * sizeof(rules[0]));
	g_svc_nrules = cnt;
	prx300_svc_apply_locked();
}

static int prx300_tcont_netdev_add(const char *ifname, u16 tcont_idx, u16 alloc_id)
{
	u8 buf[512];
	struct nlmsghdr *nlh = (struct nlmsghdr *)buf;
	struct ifinfomsg *ifi = (struct ifinfomsg *)(buf + NLMSG_HDRLEN);
	u8 *p, *linkinfo_start, *infodata_start;
	u32 link_idx;
	int rc;

	if (!ifname || !ifname[0])
		return -EINVAL;
	if (if_nametoindex(ifname) != 0)
		return 0;

	link_idx = if_nametoindex("pon0");
	if (link_idx == 0)
		return -ENODEV;

	memset(buf, 0, sizeof buf);
	nlh->nlmsg_type = RTM_NEWLINK;
	nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_CREATE | NLM_F_EXCL | NLM_F_ACK;
	nlh->nlmsg_seq = prx300_next_seq();
	ifi->ifi_family = AF_UNSPEC;

	p = buf + NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(*ifi));
	p = rta_append(p, IFLA_IFNAME, ifname, (u16)(strlen(ifname) + 1u));
	p = rta_append(p, IFLA_LINK, &link_idx, 4u);

	linkinfo_start = p;
	p = rta_append(p, IFLA_LINKINFO, NULL, 0);
	p = rta_append(p, IFLA_INFO_KIND, "tcont", 6u);
	infodata_start = p;
	p = rta_append(p, IFLA_INFO_DATA, NULL, 0);
	p = rta_append(p, 1u /* IFLA_PON_TCONT_IDX */, &tcont_idx, 2u);
	p = rta_append(p, 2u /* IFLA_PON_TCONT_ID */, &alloc_id, 2u);
	{
		struct rtattr hdr;
		u16 len = (u16)(p - infodata_start);
		memcpy(&hdr, infodata_start, sizeof hdr);
		hdr.rta_len = len;
		memcpy(infodata_start, &hdr, sizeof hdr);
		len = (u16)(p - linkinfo_start);
		memcpy(&hdr, linkinfo_start, sizeof hdr);
		hdr.rta_len = len;
		memcpy(linkinfo_start, &hdr, sizeof hdr);
	}
	nlh->nlmsg_len = (u32)(p - buf);

	rc = rtnl_send_ack(buf, nlh->nlmsg_len);
	return (rc == 0 || rc == -EEXIST) ? 0 : rc;
}

static const u8 PRX300_OMCI_MAC_ONU[6] = { 0x02, 0x50, 0xf1, 0x00, 0x00, 0x01 };

static int prx300_gem_netdev_add_ext(const char *ifname, u8 gem_idx, u16 gem_id,
				     u32 tcont_ifidx, u8 dir, u8 enc, u8 traffic_type, u8 mc)
{
	u8 buf[512];
	struct nlmsghdr *nlh = (struct nlmsghdr *)buf;
	struct ifinfomsg *ifi = (struct ifinfomsg *)(buf + NLMSG_HDRLEN);
	u8 *p, *linkinfo_start, *infodata_start;
	u32 link_idx;
	u16 max_sz = mc ? 4095u : 2048u;
	int rc;

	if (!ifname || !ifname[0])
		return -EINVAL;
	if (if_nametoindex(ifname) != 0) {
		if (traffic_type == 1u)
			return 0;
		(void)if_set_mtu(ifname, 1982);
		return if_set_up(ifname);
	}

	link_idx = if_nametoindex("pon0");
	if (link_idx == 0)
		return -ENODEV;
	(void)if_set_up("pon0");

	memset(buf, 0, sizeof buf);
	nlh->nlmsg_type = RTM_NEWLINK;
	nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_CREATE | NLM_F_EXCL | NLM_F_ACK;
	nlh->nlmsg_seq = prx300_next_seq();
	ifi->ifi_family = AF_UNSPEC;

	p = buf + NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(*ifi));
	p = rta_append(p, IFLA_IFNAME, ifname, (u16)(strlen(ifname) + 1u));
	p = rta_append(p, IFLA_LINK, &link_idx, 4u);
	if (traffic_type == 1u) {
		u32 mtu = 2030u;
		p = rta_append(p, IFLA_ADDRESS, PRX300_OMCI_MAC_ONU, 6u);
		p = rta_append(p, IFLA_MTU, &mtu, 4u);
	} else {
		/* Data GEM MTU = ME 11 max frame (2000) - 18, set before
		 * dp_register_subif_ext() so PPv4 GPID max_pkt_size = 1996.
		 */
		u32 mtu = 1982u;
		p = rta_append(p, IFLA_MTU, &mtu, 4u);
	}

	linkinfo_start = p;
	p = rta_append(p, IFLA_LINKINFO, NULL, 0);
	p = rta_append(p, IFLA_INFO_KIND, "gem", 4u);
	infodata_start = p;
	p = rta_append(p, IFLA_INFO_DATA, NULL, 0);
	p = rta_append(p, 1u /* IFLA_PON_GEM_IDX */, &gem_idx, 1u);
	p = rta_append(p, 2u /* IFLA_PON_GEM_ID */, &gem_id, 2u);
	if (tcont_ifidx)
		p = rta_append(p, 3u /* IFLA_PON_GEM_TCONT */, &tcont_ifidx, 4u);
	p = rta_append(p, 4u /* IFLA_PON_GEM_DIR */, &dir, 1u);
	p = rta_append(p, 5u /* IFLA_PON_GEM_ENC */, &enc, 1u);
	p = rta_append(p, 6u /* IFLA_PON_GEM_TRAFFIC_TYPE */, &traffic_type, 1u);
	p = rta_append(p, 7u /* IFLA_PON_GEM_MAX_SIZE */, &max_sz, 2u);
	p = rta_append(p, 8u /* IFLA_PON_GEM_MC */, &mc, 1u);
	{
		struct rtattr hdr;
		u16 len = (u16)(p - infodata_start);
		memcpy(&hdr, infodata_start, sizeof hdr);
		hdr.rta_len = len;
		memcpy(infodata_start, &hdr, sizeof hdr);
		len = (u16)(p - linkinfo_start);
		memcpy(&hdr, linkinfo_start, sizeof hdr);
		hdr.rta_len = len;
		memcpy(linkinfo_start, &hdr, sizeof hdr);
	}
	nlh->nlmsg_len = (u32)(p - buf);

	rc = rtnl_send_ack(buf, nlh->nlmsg_len);
	if (rc == 0 || rc == -EEXIST)
		return (traffic_type == 1u) ? 0 : if_set_up(ifname);
	return rc;
}

static int prx300_gem_netdev_change_enc(const char *ifname, u8 enc)
{
	u8 buf[256];
	struct nlmsghdr *nlh = (struct nlmsghdr *)buf;
	struct ifinfomsg *ifi = (struct ifinfomsg *)(buf + NLMSG_HDRLEN);
	u8 *p, *linkinfo_start, *infodata_start;
	u32 ifidx = if_nametoindex(ifname);

	if (!ifidx)
		return -ENODEV;

	memset(buf, 0, sizeof buf);
	nlh->nlmsg_type = RTM_NEWLINK;
	nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
	nlh->nlmsg_seq = prx300_next_seq();
	ifi->ifi_family = AF_UNSPEC;
	ifi->ifi_index = (int)ifidx;

	p = buf + NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(*ifi));
	linkinfo_start = p;
	p = rta_append(p, IFLA_LINKINFO, NULL, 0);
	p = rta_append(p, IFLA_INFO_KIND, "gem", 4u);
	infodata_start = p;
	p = rta_append(p, IFLA_INFO_DATA, NULL, 0);
	enc &= 0x3u;
	p = rta_append(p, 5u /* IFLA_PON_GEM_ENC */, &enc, 1u);
	{
		struct rtattr hdr;
		u16 len = (u16)(p - infodata_start);
		memcpy(&hdr, infodata_start, sizeof hdr);
		hdr.rta_len = len;
		memcpy(infodata_start, &hdr, sizeof hdr);
		len = (u16)(p - linkinfo_start);
		memcpy(&hdr, linkinfo_start, sizeof hdr);
		hdr.rta_len = len;
		memcpy(linkinfo_start, &hdr, sizeof hdr);
	}
	nlh->nlmsg_len = (u32)(p - buf);

	return rtnl_send_ack(buf, nlh->nlmsg_len);
}

int prx300_gem_netdev_add(const char *ifname, u8 gem_idx, u16 gem_id)
{
	u8 tt = (gem_idx == 0u) ? 1u : 0u;
	int rc = prx300_gem_netdev_add_ext(ifname, gem_idx, gem_id, 0u, 3u, 0u, tt, 0u);
	if (rc == 0 && tt == 1u)
		return if_set_up(ifname);
	return rc;
}

int prx300_gem_netdev_del(const char *ifname)
{
	u8 buf[256];
	struct nlmsghdr *nlh = (struct nlmsghdr *)buf;
	struct ifinfomsg *ifi = (struct ifinfomsg *)(buf + NLMSG_HDRLEN);
	u32 ifidx;

	if (!ifname || !ifname[0])
		return -EINVAL;
	ifidx = if_nametoindex(ifname);
	if (ifidx == 0)
		return 0;

	memset(buf, 0, sizeof buf);
	nlh->nlmsg_type = RTM_DELLINK;
	nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
	nlh->nlmsg_seq = prx300_next_seq();
	ifi->ifi_family = AF_UNSPEC;
	ifi->ifi_index = (int)ifidx;
	nlh->nlmsg_len = (u32)(NLMSG_HDRLEN + NLMSG_ALIGN(sizeof(*ifi)));
	return rtnl_send_ack(buf, nlh->nlmsg_len);
}

/* ---- PRX300 PON IP startup initialization & AF_PACKET 0x88b7 OMCI transport ---- */

static const u8 PRX300_OMCI_MAC_PON[6] = { 0x02, 0x50, 0xf1, 0x00, 0x00, 0x02 };
static const u8 PRX300_OMCI_PROTO[5]   = { 0x00, 0x19, 0xa7, 0x00, 0x02 };

static u8 g_omci_ik_fw[16];
static bool g_omci_ik_fw_valid = false;
static u8 g_omci_ik_msk[16];
static bool g_omci_ik_msk_valid = false;
static bool g_omci_ik_use_msk = false;
static bool g_omci_ik_msk_verified = false;
static u32 g_omci_ik_mismatch_logged = 0u;

static void prx300_omci_ik_clear(void)
{
	memset(g_omci_ik_fw, 0, sizeof g_omci_ik_fw);
	memset(g_omci_ik_msk, 0, sizeof g_omci_ik_msk);
	g_omci_ik_fw_valid = false;
	g_omci_ik_msk_valid = false;
	g_omci_ik_use_msk = false;
	g_omci_ik_msk_verified = false;
	g_omci_ik_mismatch_logged = 0u;
}

u8 prx300_pon_mode_get(void)
{
	return g_prx300_mode;
}

int prx300_pon_tag_get(u8 pon_tag[8])
{
	static const u8 zero8[8] = { 0 };
	u8 fallback[8];
	bool have_any = false;
	u8 rates[2];

	if (!pon_tag)
		return -EINVAL;

	/* Prefer 10G US rate (1) on XGS-PON, 2.5G US rate (0) on XG-PON, then check the other. */
	if (g_prx300_mode == PRX300_PON_MODE_XGSPON) {
		rates[0] = 1u;
		rates[1] = 0u;
	} else {
		rates[0] = 0u;
		rates[1] = 1u;
	}

	for (u32 r = 0; r < 2u; r++) {
		for (u8 idx = 0; idx < 4u; idx++) {
			u8 req[4] = { 0u, 0u, 0u, (u8)((rates[r] << 2) | idx) };
			u8 rep[36];
			int n;

			memset(rep, 0, sizeof rep);
			n = prx300_mbox_send(PRX300_BURST_PROFILE_CMD_ID, PRX300_MBOX_D_READ,
					     req, sizeof req, rep, sizeof rep);
			if (n >= 32) {
				if (!have_any) {
					memcpy(fallback, rep + 24, 8u);
					have_any = true;
				}
				if (memcmp(rep + 24, zero8, 8u) != 0) {
					memcpy(pon_tag, rep + 24, 8u);
					return 0;
				}
			}
		}
	}

	if (have_any) {
		memcpy(pon_tag, fallback, 8u);
		return 0;
	}
	return -ENODATA;
}

int prx300_xgpon_sn_get(u8 sn[8])
{
	static const u8 zero8[8] = { 0 };
	u8 rep[48];
	int n;

	if (!sn)
		return -EINVAL;
	memset(rep, 0, sizeof rep);
	n = prx300_mbox_send(PRX300_XGPON_CRED_CMD_ID, PRX300_MBOX_D_READ,
			     NULL, 0, rep, sizeof rep);
	if (n >= 8 && memcmp(rep, zero8, 8u) != 0) {
		memcpy(sn, rep, 8u);
		return 0;
	}
	return -ENODATA;
}

void prx300_omci_ik_set_msk(const u8 omci_ik[16])
{
	if (!omci_ik || g_prx300_mode == PRX300_PON_MODE_GPON)
		return;
	memcpy(g_omci_ik_msk, omci_ik, 16u);
	g_omci_ik_msk_valid = true;
	g_omci_ik_use_msk = true;
	g_omci_ik_msk_verified = false;
	g_omci_ik_mismatch_logged = 0u;
	syslog(LOG_NOTICE, "[prx300] omci_ik: activated me332-msk key for OMCI MIC");
}
static unsigned int g_omci_ifidx = 0u;

static u8 prx300_read_uci_pon_mode(void)
{
	FILE *f = fopen("/etc/config/gpon", "r");
	char line[256];
	u8 mode = PRX300_PON_MODE_XGSPON;

	if (!f)
		return mode;
	while (fgets(line, sizeof line, f)) {
		if (strstr(line, "pon_mode")) {
			if (strstr(line, "xgspon"))
				mode = PRX300_PON_MODE_XGSPON;
			else if (strstr(line, "xgpon"))
				mode = PRX300_PON_MODE_XGPON;
			else if (strstr(line, "gpon"))
				mode = PRX300_PON_MODE_GPON;
			break;
		}
	}
	fclose(f);
	return mode;
}

static bool prx300_parse_sn_str(const char *s, u8 out[8])
{
	size_t len;

	if (!s)
		return false;
	while (*s == ' ' || *s == '\t' || *s == '\'' || *s == '"')
		s++;
	len = strlen(s);
	while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
			   s[len - 1] == ' ' || s[len - 1] == '\t' ||
			   s[len - 1] == '\'' || s[len - 1] == '"'))
		len--;

	if (len == 12u) {
		/* Standard 4-char ASCII vendor + 8 hex digits (e.g. ANYKEC762EE0) */
		memcpy(out, s, 4u);
		for (int i = 0; i < 4; i++) {
			int hi = prx300_hex_nibble(s[4 + i * 2]);
			int lo = prx300_hex_nibble(s[4 + i * 2 + 1]);
			if (hi < 0 || lo < 0)
				return false;
			out[4 + i] = (u8)((hi << 4) | lo);
		}
		return true;
	}
	if (len == 16u) {
		/* Raw 16 hex digits */
		for (int i = 0; i < 8; i++) {
			int hi = prx300_hex_nibble(s[i * 2]);
			int lo = prx300_hex_nibble(s[i * 2 + 1]);
			if (hi < 0 || lo < 0)
				return false;
			out[i] = (u8)((hi << 4) | lo);
		}
		return true;
	}
	return false;
}

static bool prx300_extract_uci_val(const char *line, const char *key, char *out, size_t cap)
{
	const char *p = strstr(line, key);
	size_t i = 0;
	char quote = 0;

	if (!p)
		return false;
	p += strlen(key);
	if (*p != ' ' && *p != '\t')
		return false;
	while (*p == ' ' || *p == '\t')
		p++;
	if (*p == '\'' || *p == '"')
		quote = *p++;
	while (*p && i + 1u < cap) {
		if (quote ? (*p == quote) : (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n'))
			break;
		out[i++] = *p++;
	}
	out[i] = '\0';
	return i > 0;
}

static bool prx300_parse_npassword_env(const char *s, u8 out[36])
{
	char buf[256];
	size_t len;

	if (!s || !out)
		return false;
	memset(out, 0, 36u);
	while (*s == ' ' || *s == '\t')
		s++;
	len = strlen(s);
	while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
			   s[len - 1] == ' ' || s[len - 1] == '\t'))
		len--;
	if (len == 0u || len >= sizeof buf)
		return false;
	memcpy(buf, s, len);
	buf[len] = '\0';

	if (buf[0] == '0' && (buf[1] == 'x' || buf[1] == 'X')) {
		const char *p = buf;
		u32 cnt = 0u;
		while (*p) {
			int v;
			if (cnt >= 36u || p[0] != '0' || (p[1] != 'x' && p[1] != 'X'))
				break;
			v = prx300_hex_nibble(p[2]);
			if (v < 0)
				break;
			p += 3;
			if (*p && *p != ' ' && *p != '\t') {
				int lo = prx300_hex_nibble(*p);
				if (lo < 0)
					break;
				v = (v << 4) | lo;
				p++;
			}
			if (*p && *p != ' ' && *p != '\t')
				break;
			out[cnt++] = (u8)v;
			while (*p == ' ' || *p == '\t')
				p++;
		}
		if (*p == '\0' && cnt > 0u)
			return true;
		memset(out, 0, 36u);
	}

	if (len >= 2u && len <= 72u && (len % 2u) == 0u) {
		bool all_hex = true;
		for (size_t i = 0u; i < len / 2u; i++) {
			int hi = prx300_hex_nibble(buf[i * 2u]);
			int lo = prx300_hex_nibble(buf[i * 2u + 1u]);
			if (hi < 0 || lo < 0) {
				all_hex = false;
				break;
			}
			out[i] = (u8)((hi << 4) | lo);
		}
		if (all_hex)
			return true;
		memset(out, 0, 36u);
	}

	if (len <= 36u) {
		memcpy(out, buf, len);
		return true;
	}
	return false;
}

static void prx300_load_uci_creds(void)
{
	FILE *f = fopen("/etc/config/gpon", "r");
	char line[256], val[128], pw[128] = { 0 };
	bool have_sn = false, pw_hex = false;

	if (f) {
		while (fgets(line, sizeof line, f)) {
			if (prx300_extract_uci_val(line, "option nSerial", val, sizeof val) ||
			    prx300_extract_uci_val(line, "option serial_number", val, sizeof val)) {
				if (prx300_parse_sn_str(val, g_prx300_sn))
					have_sn = true;
			} else if (prx300_extract_uci_val(line, "option ploam_password_fmt", val, sizeof val)) {
				pw_hex = (strcmp(val, "hex") == 0);
			} else if (prx300_extract_uci_val(line, "option ploam_password", val, sizeof val)) {
				snprintf(pw, sizeof pw, "%s", val);
			}
		}
		fclose(f);
	}

	if (!have_sn) {
		FILE *p = popen("fw_printenv -n nSerial 2>/dev/null", "r");
		if (p) {
			if (fgets(val, sizeof val, p))
				(void)prx300_parse_sn_str(val, g_prx300_sn);
			pclose(p);
		}
	}

	memset(g_prx300_reg, 0, sizeof g_prx300_reg);
	if (pw[0]) {
		if (pw_hex) {
			const char *p = pw;
			size_t out_i = 0;
			while (*p == ' ' || *p == '\t')
				p++;
			if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
				p += 2;
			while (*p && out_i < sizeof g_prx300_reg) {
				while (*p == ' ' || *p == '\t' || *p == ':' || *p == '-')
					p++;
				if (!p[0] || !p[1])
					break;
				int hi = prx300_hex_nibble(p[0]);
				int lo = prx300_hex_nibble(p[1]);
				if (hi < 0 || lo < 0)
					break;
				g_prx300_reg[out_i++] = (u8)((hi << 4) | lo);
				p += 2;
			}
		} else {
			size_t len = strlen(pw);
			if (len > sizeof g_prx300_reg)
				len = sizeof g_prx300_reg;
			memcpy(g_prx300_reg, pw, len);
		}
	} else {
		FILE *p = popen("fw_printenv -n nPassword 2>/dev/null", "r");
		if (p) {
			if (fgets(val, sizeof val, p))
				(void)prx300_parse_npassword_env(val, g_prx300_reg);
			pclose(p);
		}
	}
}

/* Activate or stop PON FW state machine (O1 <-> O2/O3/O4/O5) via PONFW_GPON_CFG
 * (0x2003 76B for XG-PON/XGS-PON, 0x200f 44B for GPON). */
static int prx300_pon_set_active(bool enable)
{
	int rc;

	if (g_prx300_mode == PRX300_PON_MODE_GPON) {
		u8 cfg[44];
		memset(cfg, 0, sizeof cfg);
		memcpy(cfg + 0, g_prx300_sn, 8u);
		memcpy(cfg + 10, g_prx300_reg, 10u);
		set_be16(cfg + 22, 10000u); /* t1 */
		set_be16(cfg + 24, 1000u);  /* t2 */
		cfg[31] = enable ? (1u << 3) : ((1u << 3) | (1u << 0)); /* dg_dis=1, stop=!enable */
		rc = prx300_mbox_send(PRX300_GPON_CFG_CMD_ID, PRX300_MBOX_D_WRITE,
				      cfg, sizeof cfg, NULL, 0);
	} else {
		u8 cfg[76];
		memset(cfg, 0, sizeof cfg);
		memcpy(cfg + 0, g_prx300_sn, 8u);
		memcpy(cfg + 8, g_prx300_reg, 36u);
		set_be16(cfg + 44, enable ? 0x0400u : 0x1400u); /* ds_fcs_en=1 (bit 10), stop=!enable (bit 12) */
		cfg[46] = 0u;                /* plev_cap=0 */
		/* Mode sub-id from libpon fapi_pon_gpon_cfg_set: XGPON=1, XGSPON=0 */
		cfg[47] = (g_prx300_mode == PRX300_PON_MODE_XGPON) ? 1u : 0u;
		set_be16(cfg + 48, 65535u);  /* ploam_timeout_0 */
		set_be16(cfg + 50, 10000u);  /* ploam_timeout_1 */
		set_be16(cfg + 52, 125u);    /* ploam_timeout_2 (0x007d) */
		set_be16(cfg + 54, 25u);     /* ploam_timeout_3 (0x0019) */
		set_be16(cfg + 56, 125u);    /* ploam_timeout_4 (0x007d) */
		set_be16(cfg + 58, 125u);    /* ploam_timeout_5 (0x007d) */
		set_be16(cfg + 60, 10000u);  /* ploam_timeout_6 */
		set_be16(cfg + 62, 80u);     /* ploam_timeout_cpl */
		set_be32(cfg + 64, 0u);      /* ploam_timeout_cpi */
		rc = prx300_mbox_send(PRX300_XGPON_CFG_CMD_ID, PRX300_MBOX_D_WRITE,
				      cfg, sizeof cfg, NULL, 0);
	}
	if (rc == 0) {
		g_prx300_line_en = enable;
		if (!enable)
			prx300_omci_ik_clear();
	}
	return rc;
}

static int prx300_pon_activate(void)
{
	return prx300_pon_set_active(true);
}

static bool prx300_mbox_status_read(u8 *cur_mode, bool *serdes_ready)
{
	FILE *f = fopen("/sys/kernel/debug/pon_mbox/status", "r");
	char line[128];
	unsigned int m = 0;
	bool have = false;
	bool ready = false;

	if (cur_mode)
		*cur_mode = PRX300_PON_MODE_UNKNOWN;
	if (serdes_ready)
		*serdes_ready = false;
	if (!f)
		return false;

	while (fgets(line, sizeof line, f)) {
		if (sscanf(line, "mode: %u", &m) == 1) {
			if (cur_mode)
				*cur_mode = (u8)m;
			have = true;
		} else if (strstr(line, "serdes_ready: 1")) {
			ready = true;
		}
	}
	fclose(f);
	if (serdes_ready)
		*serdes_ready = ready;
	return have;
}

static bool prx300_serdes_is_ready(void)
{
	bool ready = false;
	(void)prx300_mbox_status_read(NULL, &ready);
	return ready;
}

static int prx300_reg_read(u32 addr, u32 *out)
{
	u8 req[8] = { 0, 0, 0, 1,
		      (u8)(addr >> 24), (u8)(addr >> 16), (u8)(addr >> 8), (u8)addr };
	u8 rep[16] = { 0 };
	int n = prx300_mbox_send(0x00e1u, PRX300_MBOX_D_READ, req, sizeof req, rep, sizeof rep);
	if (n < 12)
		return n < 0 ? n : -EIO;
	if (out)
		*out = get_be32(rep + 8);
	return 0;
}

static void prx300_sha256_56(const u8 msg[56], char hex_out[65])
{
	static const u32 k[64] = {
		0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
		0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
		0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
		0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
		0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
		0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
		0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
		0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
	};
	u32 h[8] = {
		0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
		0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
	};
	u8 buf[128];

	memset(buf, 0, sizeof buf);
	memcpy(buf, msg, 56u);
	buf[56] = 0x80u;
	/* 56 bytes = 448 bits (0x01c0) in big-endian at end of second 64-byte block */
	buf[126] = 0x01u;
	buf[127] = 0xc0u;

	for (int blk = 0; blk < 2; blk++) {
		u32 w[64], a, b, c, d, e, f, g, hh;
		for (int i = 0; i < 16; i++)
			w[i] = get_be32(buf + blk * 64 + i * 4);
		for (int i = 16; i < 64; i++) {
			u32 s0 = ((w[i - 15] >> 7) | (w[i - 15] << 25)) ^
				 ((w[i - 15] >> 18) | (w[i - 15] << 14)) ^ (w[i - 15] >> 3);
			u32 s1 = ((w[i - 2] >> 17) | (w[i - 2] << 15)) ^
				 ((w[i - 2] >> 19) | (w[i - 2] << 13)) ^ (w[i - 2] >> 10);
			w[i] = w[i - 16] + s0 + w[i - 7] + s1;
		}
		a = h[0]; b = h[1]; c = h[2]; d = h[3];
		e = h[4]; f = h[5]; g = h[6]; hh = h[7];
		for (int i = 0; i < 64; i++) {
			u32 S1 = ((e >> 6) | (e << 26)) ^ ((e >> 11) | (e << 21)) ^ ((e >> 25) | (e << 7));
			u32 ch = (e & f) ^ ((~e) & g);
			u32 t1 = hh + S1 + ch + k[i] + w[i];
			u32 S0 = ((a >> 2) | (a << 30)) ^ ((a >> 13) | (a << 19)) ^ ((a >> 22) | (a << 10));
			u32 maj = (a & b) ^ (a & c) ^ (b & c);
			u32 t2 = S0 + maj;
			hh = g; g = f; f = e; e = d + t1;
			d = c; c = b; b = a; a = t1 + t2;
		}
		h[0] += a; h[1] += b; h[2] += c; h[3] += d;
		h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
	}
	for (int i = 0; i < 8; i++)
		snprintf(hex_out + i * 8, 9u, "%08x", h[i]);
	hex_out[64] = '\0';
}

/* Auto-detect PRX126 / WAS-110 optical burst TX polarity & GPIO24 mode
 * (matching 8311 get_8311_module_type + optic-db):
 *   - Potrontec / FullVision: tx_en_mode=3, tx_pup_mode=0, gpio24_mode=1
 *   - BFW / WAS-110:          tx_en_mode=0, tx_pup_mode=1, gpio24_mode=0
 * Optional UCI overrides in /etc/config/gpon: tx_en_mode, tx_pup_mode, gpio24_mode. */
static void prx300_detect_optic_modes(u8 *tx_en_mode, u8 *tx_pup_mode, u8 *gpio24_mode,
				      const char **mod_name)
{
	const char *name = "potron";
	u8 en = 3u, pup = 0u, g24 = 1u;
	bool matched = false;

	prx300_at24_ensure_bound();

	{
		static const char *const a2_paths[] = {
			"/sys/bus/i2c/devices/0-0051/eeprom",
			"/sys/bus/i2c/devices/0-004f/eeprom",
		};
		u8 hdr[56];
		ssize_t r = -1;
		for (size_t i = 0; i < sizeof(a2_paths) / sizeof(a2_paths[0]); i++) {
			int fd = open(a2_paths[i], O_RDONLY | O_CLOEXEC);
			if (fd < 0)
				continue;
			r = read(fd, hdr, sizeof hdr);
			close(fd);
			if (r == (ssize_t)sizeof hdr)
				break;
		}
		if (r == (ssize_t)sizeof hdr) {
			char hash[65];
			prx300_sha256_56(hdr, hash);
			if (strcmp(hash, "cbd13cd3cea10e799c3ae93733f0ab5d7f1f3f48598111164e46634b2aaccb40") == 0) {
				name = "potron";
				en = 3u; pup = 0u; g24 = 1u;
				matched = true;
			} else if (strcmp(hash, "e5804f95828218c3ed61ce649bfdc9ed7eb41364a81ad900a08050e3fc77b21d") == 0) {
				name = "fullvision";
				en = 3u; pup = 0u; g24 = 1u;
				matched = true;
			} else if (strcmp(hash, "d28ab047c3574a085ee78f087ad8ab96ae3a75f4bc3ee8c286fae6fa374b0055") == 0) {
				name = "bfw";
				en = 0u; pup = 1u; g24 = 0u;
				matched = true;
			}
		}
	}

	if (!matched) {
		FILE *f = fopen("/proc/cmdline", "r");
		if (f) {
			char cmd[1024];
			if (fgets(cmd, sizeof cmd, f)) {
				if (strstr(cmd, "102m(system_sw),6m(ptdata)")) {
					name = "bfw";
					en = 0u; pup = 1u; g24 = 0u;
				} else if (strstr(cmd, "108m(system_sw)")) {
					name = "potron";
					en = 3u; pup = 0u; g24 = 1u;
				}
			}
			fclose(f);
		}
	}

	{
		FILE *f = fopen("/etc/config/gpon", "r");
		if (f) {
			char line[256], val[64];
			while (fgets(line, sizeof line, f)) {
				if (prx300_extract_uci_val(line, "option tx_en_mode", val, sizeof val)) {
					unsigned long v = strtoul(val, NULL, 0);
					if (v <= 3ul)
						en = (u8)v;
				} else if (prx300_extract_uci_val(line, "option tx_pup_mode", val, sizeof val)) {
					unsigned long v = strtoul(val, NULL, 0);
					if (v <= 3ul)
						pup = (u8)v;
				} else if (prx300_extract_uci_val(line, "option gpio24_mode", val, sizeof val)) {
					unsigned long v = strtoul(val, NULL, 0);
					if (v <= 1ul)
						g24 = (u8)v;
				}
			}
			fclose(f);
		}
	}

	*tx_en_mode = en;
	*tx_pup_mode = pup;
	*gpio24_mode = g24;
	if (mod_name)
		*mod_name = name;
}

static void prx300_pon_bringup(u8 want_mode, bool already_reset)
{
	struct prx300_ddm ddm;
	bool has_signal = (prx300_ddm_read(&ddm) == 0 && !ddm.rx_los);
	u32 clk_ps = (want_mode == PRX300_PON_MODE_GPON) ? 6430u : 3215u;
	int max_attempts = has_signal ? 5 : 1;
	u8 tx_en_mode = 3u, tx_pup_mode = 0u, gpio24_mode = 1u;
	const char *mod_name = "potron";

	prx300_detect_optic_modes(&tx_en_mode, &tx_pup_mode, &gpio24_mode, &mod_name);
	syslog(LOG_INFO, "[prx300] optic module=%s tx_en_mode=%u tx_pup_mode=%u gpio24_mode=%u",
	       mod_name, tx_en_mode, tx_pup_mode, gpio24_mode);

	for (int attempt = 0; attempt < max_attempts; attempt++) {
		u8 cfg[24];
		u32 r3f81 = 0u;
		bool rx_locked = false;
		int n;

		if (attempt > 0 || !already_reset) {
			if (prx300_mbox_reset(want_mode) == 0) {
				for (int i = 0; i < 200; i++) {
					usleep(20000);
					if (prx300_serdes_is_ready())
						break;
				}
			}
		}

		/* 1a. PONFW_GPIO_CFG_CMD_ID (0x001e, 4 B): gpio24_mode (0=hw, 1=hw+fw override) */
		{
			u8 gcfg[4] = { 0, 0, 0, (u8)(gpio24_mode ? 0x04u : 0x00u) };
			(void)prx300_mbox_send(0x001eu, PRX300_MBOX_D_WRITE, gcfg, sizeof gcfg, NULL, 0);
		}

		/* 1a2. PONFW_IOP_CFG_CMD_ID (0x2052, 4 B): stock PRX126 default iop_mask = 18 (0x12) */
		{
			u8 iop[4] = { 0, 0, 0, 0x12 };
			(void)prx300_mbox_send(0x2052u, PRX300_MBOX_D_WRITE, iop, sizeof iop, NULL, 0);
		}

		/* 1a3. PONFW_GTC_CFG_CMD_ID (0x2040, 12 B): sd_threshold=9, sf_threshold=5 */
		if (want_mode != PRX300_PON_MODE_GPON) {
			u8 gtc[12] = { 0x00, 0x01, 0x38, 0x80, 0x00, 0x0f, 0x30, 0x00, 0x00, 0x00, 0x00, 0x64 };
			(void)prx300_mbox_send(PRX300_GTC_CFG_CMD_ID, PRX300_MBOX_D_WRITE, gtc, sizeof gtc, NULL, 0);
		}

		/* 1b. PONFW_OPTIC_CFG_CMD_ID (0x000a, 24 B): configure timing & loop-timing before 0x001f */
		memset(cfg, 0, sizeof cfg);
		n = prx300_mbox_send(PRX300_OPTIC_CFG_CMD_ID, PRX300_MBOX_D_READ, NULL, 0, cfg, sizeof cfg);
		if (n == 24) {
			u32 serdes_hold = 3288945u / clk_ps;
			u32 bias_hold = 202545u / clk_ps;
			if (serdes_hold > 0x3ffu) serdes_hold = 0x3ffu;
			if (bias_hold > 0xffffu) bias_hold = 0xffffu;

			set_be32(cfg + 0, 0u);                                    /* laser setup/hold = 0 */
			set_be32(cfg + 4, serdes_hold & 0x3ffu);                  /* serdes hold = 3288945 ps */
			cfg[8] = (u8)((cfg[8] & 0x3fu) | (2u << 6));              /* rogue_auto_en = 2 */
			set_be32(cfg + 12, bias_hold & 0xffffu);                  /* bias hold = 202545 ps */
			set_be32(cfg + 16, 0x0000ffffu);                          /* burst_idle_pattern = 0xFFFF */
			cfg[22] = (u8)((cfg[22] & 0xc3u) | 0x08u);                /* loop_timing_power_save=0, bit 3=1 */
			cfg[23] = (u8)((cfg[23] & 0x82u) | ((tx_pup_mode & 3u) << 5) |
				       ((tx_en_mode & 3u) << 3));
			(void)prx300_mbox_send(PRX300_OPTIC_CFG_CMD_ID, PRX300_MBOX_D_WRITE,
					       cfg, sizeof cfg, NULL, 0);
		}

		/* Deassert tx-disable only after tx_en_mode/tx_pup_mode are programmed
		 * (prevents Potrontec inverted-BEN boot laser emission without tripping O7). */
		{
			int tfd = open("/sys/kernel/debug/pon_mbox/tx_disable", O_WRONLY);
			if (tfd >= 0) {
				ssize_t _wr = write(tfd, "0\n", 2u);
				(void)_wr;
				close(tfd);
			}
		}

		/* Allow PLL5 loop-timing switch to settle before SerDes RX adaptation */
		usleep(50000);

		/* 1c. PONFW_SERDES_CFG_CMD_ID (0x001f, 4 B): rx_adapt_en=1 (bit 29) */
		{
			u8 scfg[4] = { 0x20, 0x00, 0x00, 0x00 };
			(void)prx300_mbox_send(0x001fu, PRX300_MBOX_D_WRITE, scfg, sizeof scfg, NULL, 0);
		}

		/* 2. PONFW_OMCI_CFG_CMD_ID (0x204b, 24 B): configure 0x88b7 Ethernet OMCI framing */
		memset(cfg, 0, sizeof cfg);
		set_be16(cfg + 0, 0x88b7u);
		cfg[3] = PRX300_OMCI_PROTO[0];
		memcpy(cfg + 4, PRX300_OMCI_PROTO + 1, 4u);
		memcpy(cfg + 10, PRX300_OMCI_MAC_PON, 6u); /* mac_sa (PON IP -> CPU) */
		memcpy(cfg + 18, PRX300_OMCI_MAC_ONU, 6u); /* mac_da (PON IP -> CPU) */
		(void)prx300_mbox_send(PRX300_OMCI_CFG_CMD_ID, PRX300_MBOX_D_WRITE,
				       cfg, sizeof cfg, NULL, 0);

		/* 3. Activate PON FW state machine & push credentials (0x2003 / 0x200f) */
		(void)prx300_pon_activate();
		(void)prx300_cred_set(g_prx300_sn, g_prx300_reg, sizeof g_prx300_reg, g_prx300_mode);

		if (!has_signal)
			break;

		for (int w = 0; w < 60; w++) {
			u32 cur = 0u;
			usleep(25000);
			/* Require actual downstream frame sync (PLOAM >= O2), not just r3f81 bit 4:
			 * on BFW/WAS-110 optics r3f81=0x225110 sets bit 4 even while wedged in O1. */
			if (prx300_ploam_state_get(&cur, NULL, NULL) == 0 && cur >= 2u) {
				rx_locked = true;
				break;
			}
		}
		if (rx_locked)
			break;
		(void)prx300_reg_read(0x3f81u, &r3f81);
		syslog(LOG_INFO, "[prx300] bringup attempt %d/%d still O1 (r3f81=0x%x), retrying",
		       attempt + 1, max_attempts, r3f81);
	}
}

u32 prx300_lan_speed_mode(bool up, u32 mbps)
{
	if (up) {
		switch (mbps) {
		case 10u: return 1u;     /* LAN_MODE_SPEED_10 */
		case 100u: return 2u;    /* LAN_MODE_SPEED_100 */
		case 1000u: return 4u;   /* LAN_MODE_SPEED_1000 */
		case 2500u: return 5u;   /* LAN_MODE_SPEED_2500 */
		default: break;
		}
	}
	return PRX300_LAN_SPEED_10000;
}

bool prx300_lan_link_step(u64 now_ms, bool up, u32 mbps, u8 out[20])
{
	static bool have;
	static u32 last_state, last_speed;
	static u64 last_sent;
	u32 state = up ? 1u : 0u, speed = prx300_lan_speed_mode(up, mbps);

	if (!out)
		return false;
	if (have && state == last_state && speed == last_speed && now_ms - last_sent < 5000u)
		return false;
	memset(out, 0, 20u);
	set_be32(out + 0, 0u);                       /* port: the one LAN port (port map 0 -> 0) */
	set_be32(out + 4, have ? last_state : 0u);   /* old */
	set_be32(out + 8, state);                    /* new: != 0 = up */
	set_be32(out + 12, speed);                   /* enum lan_mode_speed (+ PRX300_LAN_SPEED_10000) */
	set_be32(out + 16, 1u);                      /* duplex: FULL (10GBASE-R, 2500BASE-X, 1000BASE-X) */
	have = true;
	last_state = state;
	last_speed = speed;
	last_sent = now_ms;
	return true;
}

bool prx300_lan_link_event(u64 now_ms, u8 out[20])
{
	static u64 last_poll;
	static bool polled;
	bool up = false;
	u32 mbps = 0u;

	if (!prx300_is_active())
		return false;
	if (polled && now_ms - last_poll < 1000u)
		return false;
	polled = true;
	last_poll = now_ms;
	(void)prx300_lan_status(&up, &mbps);
	return prx300_lan_link_step(now_ms, up, mbps, out);
}

void prx300_link_recovery_tick(u64 now_ms)
{
	if (saturn_is_active())
		return;
	static u64 last_poll_ms = 0;
	static u64 o1_light_since_ms = 0;
	static u64 last_recover_ms = 0;
	u32 cur = 0u, r3f81 = 0u;
	struct prx300_ddm ddm;

	if (!prx300_is_active() || !g_prx300_line_en) {
		o1_light_since_ms = 0;
		return;
	}
	if (last_poll_ms && now_ms - last_poll_ms < 2000u)
		return;
	last_poll_ms = now_ms;

	if (prx300_ploam_state_get(&cur, NULL, NULL) < 0)
		return;
	if (cur >= 2u) {
		o1_light_since_ms = 0;
		return;
	}
	if (prx300_ddm_read(&ddm) < 0 || ddm.rx_los) {
		o1_light_since_ms = 0;
		return;
	}
	if (!o1_light_since_ms) {
		o1_light_since_ms = now_ms;
		return;
	}
	if (now_ms - o1_light_since_ms < 6000u)
		return;
	if (last_recover_ms && now_ms - last_recover_ms < 10000u)
		return;

	(void)prx300_reg_read(0x3f81u, &r3f81);
	syslog(LOG_NOTICE,
	       "[prx300] stuck in O%u with RX signal (%u nW, r3f81=0x%x) for %us -> re-initializing PON SerDes/FW",
	       cur, ddm.rx_nw, r3f81, (unsigned)((now_ms - o1_light_since_ms) / 1000u));
	last_recover_ms = now_ms;
	o1_light_since_ms = 0;
	prx300_omci_ik_clear();
	prx300_pon_bringup(g_prx300_mode, false);
}

static bool g_prx300_tf_used[128];
static bool g_prx300_ev_valid[128];
static u16 g_prx300_ev_nrules[128];
static bool g_prx300_meter_used[128];

static void prx300_dataplane_reset(void);

static void prx300_pon_init(void)
{
	u8 want_mode = prx300_read_uci_pon_mode();

	g_prx300_mode = want_mode;
	prx300_omci_ik_clear();
	prx300_load_uci_creds();

	/* Clean up any stale dataplane interfaces from a previous omcid instance */
	prx300_dataplane_reset();

	/* Ensure tcont-omci, gem-omci (idx=0, MTU 2030, MAC 02:50:f1:00:00:01) and eth0_0 are UP before O5 */
	{
		bool omci_existed = (if_nametoindex("gem-omci") != 0u);
		u8 cur_mac[6];

		(void)prx300_tcont_netdev_add("tcont-omci", 0u, 0u);
		(void)prx300_gem_netdev_add_ext("gem-omci", 0u, 0u, if_nametoindex("tcont-omci"),
						3u, 0u, 1u, 0u);
		if (!prx300_if_get_mac("gem-omci", cur_mac) ||
		    memcmp(cur_mac, PRX300_OMCI_MAC_ONU, 6u) != 0) {
			if (omci_existed)
				(void)if_set_down("gem-omci");
			(void)if_set_mac("gem-omci", PRX300_OMCI_MAC_ONU);
			(void)if_set_mtu("gem-omci", 2030);
		} else if (omci_existed) {
			(void)if_set_mtu("gem-omci", 2030);
		}
	}
	if_disable_ipv6("gem-omci");
	(void)if_set_flags("gem-omci", IFF_UP | IFF_PROMISC);
	if_disable_ipv6("eth0_0");
	/* Align eth0_0 hardware MTU with ME 11 Max frame size (2000 - 18 = 1982,
	 * matching 8311 libponnet.so) so 1500B IPoE + VLAN/QinQ frames pass cleanly. */
	(void)if_set_mtu("eth0_0", 1982);
	(void)if_set_flags("eth0_0", IFF_UP | IFF_PROMISC);

	/* A fresh omcid starts with an empty MIB and no data GEMs, so always force a clean O1->O5 bringup. */
	prx300_pon_bringup(want_mode, false);
}

static bool prx300_omci_ik_refresh(void)
{
	u8 rep[24];
	int n;

	memset(rep, 0, sizeof rep);
	n = prx300_mbox_send(PRX300_OMCI_IK_CMD_ID, PRX300_MBOX_D_READ, NULL, 0, rep, sizeof rep);
	/* Reply layout: rep[0..3] = valid flag (1 in O5), rep[4..19] = 16-byte OMCI_IK */
	if (n >= 20 && get_be32(rep) != 0u) {
		memcpy(g_omci_ik_fw, rep + 4, 16u);
		g_omci_ik_fw_valid = true;
		return true;
	}
	return false;
}

int prx300_omci_sock_open(bool *is_packet_sock)
{
	if (saturn_is_active())
		return saturn_omci_sock_open(is_packet_sock);
	struct sockaddr_ll sll;
	unsigned int ifidx;
	int fd;

	if (is_packet_sock)
		*is_packet_sock = false;

	prx300_pon_init();
	ifidx = if_nametoindex("gem-omci");
	if (ifidx != 0) {
		fd = socket(AF_PACKET, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC,
			    htons(0x88b7u));
		if (fd >= 0) {
			memset(&sll, 0, sizeof sll);
			sll.sll_family = AF_PACKET;
			sll.sll_protocol = htons(0x88b7u);
			sll.sll_ifindex = (int)ifidx;
			if (bind(fd, (struct sockaddr *)&sll, sizeof sll) == 0) {
				g_omci_ifidx = ifidx;
				if (is_packet_sock)
					*is_packet_sock = true;
				return fd;
			}
			close(fd);
		}
	}

	/* Fallback sentinel fd so omcid's poll() loop sleeps cleanly */
	return eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

int prx300_omci_send(int fd, bool is_packet_sock, const u8 *msg, u32 len)
{
	if (saturn_is_active())
		return saturn_omci_send(fd, is_packet_sock, msg, len);
	u8 ethhdr[14];
	u8 omci_hdr[7];
	u8 mic[4] = { 0 };
	struct sockaddr_ll sll;
	struct iovec iov[4];
	struct msghdr mh;
	ssize_t n;

	if (fd < 0 || !msg || !len)
		return -EINVAL;
	if (!is_packet_sock)
		return 0;

	/* 14B Ethernet header: DA=PON IP, SA=gem-omci, EtherType=0x88b7 */
	memcpy(ethhdr + 0, PRX300_OMCI_MAC_PON, 6u);
	memcpy(ethhdr + 6, PRX300_OMCI_MAC_ONU, 6u);
	set_be16(ethhdr + 12, 0x88b7u);

	/* 7B IEEE OUI + length (includes 4B MIC/CRC32) */
	memcpy(omci_hdr, PRX300_OMCI_PROTO, 5u);
	set_be16(omci_hdr + 5, (u16)(len + 4u));

	/* 4B trailing MIC (XGPON/XGSPON: AES-128-CMAC with dir=0x02; GPON: CRC-32) */
	if (g_prx300_mode == PRX300_PON_MODE_GPON) {
		prx300_omci_crc32(msg, len, mic);
	} else if (g_omci_ik_use_msk && g_omci_ik_msk_valid) {
		prx300_omci_cmac_mic(g_omci_ik_msk, 0x02u, msg, len, mic);
	} else {
		if (!g_omci_ik_fw_valid)
			(void)prx300_omci_ik_refresh();
		if (g_omci_ik_fw_valid)
			prx300_omci_cmac_mic(g_omci_ik_fw, 0x02u, msg, len, mic);
	}

	memset(&sll, 0, sizeof sll);
	sll.sll_family = AF_PACKET;
	sll.sll_protocol = htons(0x88b7u);
	sll.sll_ifindex = (int)g_omci_ifidx;
	sll.sll_halen = 6u;
	memcpy(sll.sll_addr, PRX300_OMCI_MAC_PON, 6u);

	iov[0].iov_base = ethhdr;
	iov[0].iov_len = sizeof ethhdr;
	iov[1].iov_base = omci_hdr;
	iov[1].iov_len = sizeof omci_hdr;
	iov[2].iov_base = (void *)msg;
	iov[2].iov_len = len;
	iov[3].iov_base = mic;
	iov[3].iov_len = sizeof mic;

	memset(&mh, 0, sizeof mh);
	mh.msg_name = &sll;
	mh.msg_namelen = sizeof sll;
	mh.msg_iov = iov;
	mh.msg_iovlen = 4u;

	n = sendmsg(fd, &mh, MSG_DONTWAIT);
	return n < 0 ? -errno : 0;
}

int prx300_omci_recv(int fd, bool is_packet_sock, u8 *out, u32 cap, u32 *out_len)
{
	if (saturn_is_active())
		return saturn_omci_recv(fd, is_packet_sock, out, cap, out_len);
	u8 ethhdr[14];
	u8 omci_hdr[7];
	struct iovec iov[3];
	struct msghdr mh;
	ssize_t n;
	u32 payload_len;

	if (out_len)
		*out_len = 0u;
	if (fd < 0 || !is_packet_sock)
		return 0;

	iov[0].iov_base = ethhdr;
	iov[0].iov_len = sizeof ethhdr;
	iov[1].iov_base = omci_hdr;
	iov[1].iov_len = sizeof omci_hdr;
	iov[2].iov_base = out;
	iov[2].iov_len = cap;

	memset(&mh, 0, sizeof mh);
	mh.msg_iov = iov;
	mh.msg_iovlen = 3u;

	n = recvmsg(fd, &mh, MSG_DONTWAIT);
	if (n < 0)
		return (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -errno;
	if (n < (ssize_t)(14 + 7 + 14))
		return 0;
	if (get_be16(ethhdr + 12) != 0x88b7u)
		return 0;
	if (memcmp(omci_hdr, PRX300_OMCI_PROTO, 5u) != 0)
		return 0;

	payload_len = (u32)(n - 21);
	{
		u16 hdr_len = get_be16(omci_hdr + 5);
		if (hdr_len >= 14u && (u32)hdr_len <= payload_len)
			payload_len = hdr_len;
	}
	/* Verify downstream OMCI MIC and track fw-default vs ME 332 MSK-derived OMCI_IK */
	if (g_prx300_mode != PRX300_PON_MODE_GPON && payload_len > 4u && payload_len <= cap) {
		const u8 *rx_mic = out + payload_len - 4u;
		u32 body_len = payload_len - 4u;
		u8 exp_mic[4];

		if (g_omci_ik_use_msk && g_omci_ik_msk_valid) {
			prx300_omci_cmac_mic(g_omci_ik_msk, 0x01u, out, body_len, exp_mic);
			if (memcmp(exp_mic, rx_mic, 4u) == 0) {
				if (!g_omci_ik_msk_verified) {
					g_omci_ik_msk_verified = true;
					syslog(LOG_NOTICE,
					       "[prx300] omci_ik: DS MIC verified with me332-msk key");
				}
			} else {
				bool matched_fw = false;
				if (!g_omci_ik_fw_valid)
					(void)prx300_omci_ik_refresh();
				if (g_omci_ik_fw_valid) {
					prx300_omci_cmac_mic(g_omci_ik_fw, 0x01u, out, body_len, exp_mic);
					if (memcmp(exp_mic, rx_mic, 4u) == 0)
						matched_fw = true;
				}
				if (!matched_fw && prx300_omci_ik_refresh()) {
					prx300_omci_cmac_mic(g_omci_ik_fw, 0x01u, out, body_len, exp_mic);
					if (memcmp(exp_mic, rx_mic, 4u) == 0)
						matched_fw = true;
				}
				if (matched_fw) {
					g_omci_ik_use_msk = false;
					g_omci_ik_msk_valid = false;
					g_omci_ik_msk_verified = false;
					syslog(LOG_NOTICE,
					       "[prx300] omci_ik: DS MIC matched fw-default key; reverted TX to fw-default");
				} else if (g_omci_ik_mismatch_logged < 3u) {
					g_omci_ik_mismatch_logged++;
					syslog(LOG_WARNING,
					       "[prx300] omci_ik: DS MIC mismatch (active=me332-msk; neither msk nor fw matched)");
				}
			}
		} else {
			if (!g_omci_ik_fw_valid) {
				(void)prx300_omci_ik_refresh();
			} else {
				prx300_omci_cmac_mic(g_omci_ik_fw, 0x01u, out, body_len, exp_mic);
				if (memcmp(exp_mic, rx_mic, 4u) != 0)
					(void)prx300_omci_ik_refresh();
			}
		}
	}
	/* Strip trailing 4-byte MIC/CRC32 before handing bare OMCI frame to omcid */
	if (payload_len > 4u)
		payload_len -= 4u;
	if (payload_len > cap)
		payload_len = cap;
	if (out_len)
		*out_len = payload_len;
	return 1;
}

/* ---- PRX300 T-CONT & GEM state table for omcid dataplane translation ---- */

struct prx300_tcont_ent {
	bool used;
	u32 alloc_id;
	u32 reg_ep;
	u32 pre_ep;
	char ifname[16];
};

struct prx300_gem_ent {
	bool used;
	u32 gem_id;
	u32 is_omci;
	u32 is_mc;
	u32 dir;
	u32 enable;
	u32 enc;
	int tcont_idx;
	u32 tcont_ifidx;
	char ifname[16];
};

static struct prx300_tcont_ent g_tconts[32];
static struct prx300_gem_ent g_gems[256];
static u16 g_gem_tcont_hint_gid;
static int g_gem_tcont_hint_idx = -1;

static void prx300_dataplane_reset(void)
{
	prx300_svc_teardown();
	prx300_mgmt_del_locked();
	g_mgmt_gem_id = 0u;
	g_mgmt_vid = 0;
	g_mgmt_rvid = 0;
	g_svc_nrules = 0u;
	g_svc_applied = false;
	g_svc_claims = 0u;
	prx300_netdev_del_matching(prx300_is_data_gem_name, true);
	prx300_netdev_del_matching(prx300_is_data_tcont_name, false);
	memset(g_gems, 0, sizeof g_gems);
	for (int i = 0; i < 256; i++)
		g_gems[i].tcont_idx = -1;
	g_gem_tcont_hint_gid = 0u;
	g_gem_tcont_hint_idx = -1;
	memset(g_tconts, 0, sizeof g_tconts);
	for (int i = 0; i < 32; i++)
		g_tconts[i].alloc_id = 0xffu;
	memset(g_prx300_tf_used, 0, sizeof g_prx300_tf_used);
	memset(g_prx300_ev_valid, 0, sizeof g_prx300_ev_valid);
	memset(g_prx300_ev_nrules, 0, sizeof g_prx300_ev_nrules);
	memset(g_prx300_meter_used, 0, sizeof g_prx300_meter_used);
}

static int prx300_gem_find_by_id(u32 gem_id)
{
	for (int i = 1; i < 256; i++) {
		if (g_gems[i].used && g_gems[i].gem_id == gem_id)
			return i;
	}
	return -1;
}

static int prx300_gem_alloc_slot(u32 gem_id)
{
	int existing = prx300_gem_find_by_id(gem_id);
	if (existing > 0)
		return existing;
	for (int i = 1; i < 256; i++) {
		if (!g_gems[i].used)
			return i;
	}
	return -1;
}

static u32 prx300_first_active_tcont_ifidx(void)
{
	for (int i = 0; i < 32; i++) {
		if (g_tconts[i].used && g_tconts[i].alloc_id > 0u &&
		    g_tconts[i].alloc_id != 0xffu && g_tconts[i].alloc_id < 0xffffu &&
		    g_tconts[i].ifname[0]) {
			u32 idx = if_nametoindex(g_tconts[i].ifname);
			if (idx != 0u)
				return idx;
		}
	}
	return 0u;
}

static u32 prx300_tcont_ifidx_for(int tcont_idx)
{
	if (tcont_idx >= 0 && tcont_idx < 32) {
		if (g_tconts[tcont_idx].used && g_tconts[tcont_idx].alloc_id > 0u &&
		    g_tconts[tcont_idx].alloc_id != 0xffu && g_tconts[tcont_idx].alloc_id < 0xffffu &&
		    g_tconts[tcont_idx].ifname[0])
			return if_nametoindex(g_tconts[tcont_idx].ifname);
		return 0u;
	}
	return prx300_first_active_tcont_ifidx();
}

static u16 g_gem_enc_hint_gid = 0u;
static int g_gem_enc_hint_ring = -1;

void prx300_gem_tcont_hint(u16 gem_port_id, int tcont_idx)
{
	if (!prx300_is_active() || gem_port_id == 0u || tcont_idx < 0 || tcont_idx >= 32)
		return;
	g_gem_tcont_hint_gid = gem_port_id;
	g_gem_tcont_hint_idx = tcont_idx;
	int slot = prx300_gem_find_by_id(gem_port_id);
	if (slot > 0)
		g_gems[slot].tcont_idx = tcont_idx;
}

void prx300_gem_enc_hint(u16 gem_port_id, u8 enc_ring)
{
	if (!prx300_is_active() || gem_port_id == 0u)
		return;
	g_gem_enc_hint_gid = gem_port_id;
	g_gem_enc_hint_ring = (int)(enc_ring & 0x3u);
}

/* ---- PRX300 omcid Falcon-ioctl translator ---- */

/* ============================================================================================================ PM counters
 * OMCI performance monitoring on the PRX126. Falcon's mod_onu kept every PM counter itself — per counter the current 15-min
 * interval and the previous one, swapped at its interval end, the interval restarted by FIO_ONU_SYNC_TIME_SET — and omcid reads
 * them with the PM ioctls of omcid_pm.h. Until now this layer answered those with the default no-op, so the OLT read 0 from
 * every FEC, GEM port and Ethernet PM ME (the bytes and frames included). The PRX126 has running totals instead: GSWIP RMON per
 * CTP (32-bit frame counts, 64-bit byte counts; the UNI is logical port 4 sub-interface group 0, a GEM port logical port 2
 * sub-interface group <its slot> — the gem netdev's IFLA_PON_GEM_IDX; on the PON side RMON rx is downstream, from the OLT: the
 * GEM ports' rx bytes add up to the UNI's tx bytes) and the PON firmware's FEC counters (0x2081). So this layer keeps, per
 * counter, a 64-bit running total (a 32- or 40-bit hardware count extended across its wrap), the total when the current
 * interval began and the previous interval's count: sampled each second from omcid's PM tick (prx300_pm_tick) and on every
 * read. Nothing on the PRX126 raises Falcon's ONU_EVENT_15MIN_INTERVAL_END, so omcid's own PM tick ends the interval (the
 * interval end time the OLT reads): it calls prx300_pm_interval_end, and omcid_pm_interval_end for the counters it keeps
 * itself (334/425), on the same tick. Synchronize time (FIO_ONU_SYNC_TIME_SET) starts a new interval. */
#define PM_IOC_GTC_COUNTER_GET    0xc0b0030eu   /* omcid_pm.h: 176 B {reset_mask, curr, gtc_cnt_value (21 u64)} */
#define PM_IOC_GTC_COUNTER_RESET  0x80080312u   /* 8 B {reset_mask, curr} */
#define PM_IOC_GEM_COUNTER_GET    0xc02c042fu   /* 44 B {gpix, reset_mask, curr, rx {frames, bytes}, tx {frames, bytes}} */
#define PM_IOC_GEM_COUNTER_RESET  0x800c0433u   /* 12 B {gpix, reset_mask, curr} */
#define PM_IOC_GEM_TOTAL_GET      0xc024046du   /* 36 B {gpix, rx {frames, bytes}, tx {frames, bytes}} since the start */
#define PM_IOC_LAN_COUNTER_GET    0xc180070au   /* 384 B {index, reset_mask u64, curr, lan_cnt_val (46 u64) @16} */
#define PM_IOC_LAN_COUNTER_RESET  0x8010070bu   /* 16 B {index, reset_mask u64, curr} */
#define PM_IOC_LAN_TOTAL_GET      0xc1740724u   /* 372 B {index, lan_cnt_val @4} since the start */
#define PM_IOC_SCE_COUNTER_GET    0xc00c046au   /* 12 B {type, index, counter} */
#define PM_IOC_ONU_SYNC_TIME_SET  0x80080109u   /* 8 B: the Synchronize time action */

struct pm_ctr {
	u64 total;   /* since the hardware counter started */
	u64 base;    /* the total when the current interval began */
	u64 prev;    /* the previous interval's count */
	u64 raw;     /* the hardware count at the last sample */
};
/* the FEC set — Falcon's gtc_cnt_value fields 5..9 (GTC_FEC_ERROR_CORR @0x28 .. GTC_FEC_SECONDS @0x48) */
enum { PM_FEC_BYTES, PM_FEC_WCORR, PM_FEC_WUNCORR, PM_FEC_WORDS, PM_FEC_SECS, PM_FEC__N };
#define PM_GTC_FEC_FIELD0 5u
/* a GEM port's set — Falcon's gpe_cnt_gem_val */
enum { PM_GEM_RXF, PM_GEM_RXB, PM_GEM_TXF, PM_GEM_TXB, PM_GEM__N };
/* Falcon's lan_cnt_val field (u64 index: omcid_pm.h byte offset / 8) <- an RMON count; a field not listed reads 0 (37, a word
 * Falcon's driver leaves unnamed, carries the undersized frames sent: omcid_pm.h LAN_TX_UNDERSIZED_PRX). The switch
 * counts a good frame over 1518 octets as oversize and in no size bucket (its 1024..max bucket ends at 1518): rx_oversized (3)
 * and tx1519 (29) carry them — a VLAN-tagged full-size frame, 1522 octets, is one. Its good frames (0, 21) hold them too */
static const struct { u8 field, ctr; } g_pm_lan_map[] = {
	{ 0, PRX300_RMON_RX_PKTS }, { 1, PRX300_RMON_RX_BYTES }, { 2, PRX300_RMON_RX_UNDER }, { 3, PRX300_RMON_RX_OVER },
	{ 4, PRX300_RMON_RX64 }, { 5, PRX300_RMON_RX127 }, { 6, PRX300_RMON_RX255 }, { 7, PRX300_RMON_RX511 },
	{ 8, PRX300_RMON_RX1023 }, { 9, PRX300_RMON_RXMAX }, { 11, PRX300_RMON_RX_DROP }, { 14, PRX300_RMON_RX_BC },
	{ 15, PRX300_RMON_RX_MC }, { 18, PRX300_RMON_TX_MC }, { 19, PRX300_RMON_TX_BC }, { 21, PRX300_RMON_TX_PKTS },
	{ 22, PRX300_RMON_TX_BYTES }, { 23, PRX300_RMON_TX64 }, { 24, PRX300_RMON_TX127 }, { 25, PRX300_RMON_TX255 },
	{ 26, PRX300_RMON_TX511 }, { 27, PRX300_RMON_TX1023 }, { 28, PRX300_RMON_TXMAX }, { 29, PRX300_RMON_TX_OVER },
	{ 30, PRX300_RMON_RX_FCS },
	{ 31, PRX300_RMON_RX_ALIGN }, { 32, PRX300_RMON_RX_FRAG }, { 37, PRX300_RMON_TX_UNDER }, { 38, PRX300_RMON_TX_EXC_COL },
	{ 39, PRX300_RMON_TX_LATE_COL }, { 40, PRX300_RMON_TX_SGL_COL }, { 41, PRX300_RMON_TX_MUL_COL },
	{ 45, PRX300_RMON_TX_DROP },
};
#define PM_LAN_FIELDS 46u   /* lan_cnt_val: 368 B */

static struct {
	bool fec_on, lan_on;
	struct pm_ctr fec[PM_FEC__N];
	struct pm_ctr lan[PRX300_RMON__N];
	struct { bool on; u16 gem_id; struct pm_ctr c[PM_GEM__N]; } gem[256];
} g_pm;
static struct prx300_pm_src g_pm_src;
static bool g_pm_src_set;

static int pm_fec_hw(struct prx300_fec_counters *fc) { return prx300_fec_counters_get(fc); }

void prx300_pm_set_src(const struct prx300_pm_src *src)
{
	memset(&g_pm, 0, sizeof g_pm);
	memset(&g_pm_src, 0, sizeof g_pm_src);
	if (src)
		g_pm_src = *src;
	if (!g_pm_src.fec)
		g_pm_src.fec = pm_fec_hw;
	if (!g_pm_src.rmon)
		g_pm_src.rmon = prx300_rmon_read_hw;
	if (!g_pm_src.gtc)
		g_pm_src.gtc = prx300_gtc_status_get;
	g_pm_src_set = true;
}

static void pm_src_init(void)
{
	if (!g_pm_src_set)
		prx300_pm_set_src(NULL);
}

/* one hardware count into its counter: the first sample starts the total there (the count since the hardware started) and an
 * interval there. A count below its last value is a wrap when the last value was in the top 1/16 of the counter's range (a
 * 32-bit count at 10G line rate needs 18 s of minimum-size frames to cross that), else a counter that restarted (a port
 * recreated): it counts from 0 */
static void pm_ctr_sample(struct pm_ctr *c, u64 raw, u8 bits, u32 scale, bool first)
{
	u64 d;
	if (first) {
		c->raw = raw;
		c->total = raw * scale;
		c->base = c->total;
		c->prev = 0;
		return;
	}
	if (raw >= c->raw)
		d = raw - c->raw;
	else if (bits < 64u && c->raw >= (1ull << bits) - (1ull << (bits - 4u)))
		d = raw + (1ull << bits) - c->raw;
	else
		d = raw;
	c->raw = raw;
	c->total += d * scale;
}

static u64 pm_val(const struct pm_ctr *c, bool curr)
{
	return curr ? c->total - c->base : c->prev;
}

/* a reset (Falcon's reset_mask: bit i = the set's field i + bit0) clears both intervals of each field it names */
static void pm_reset_mask(struct pm_ctr *c, u32 n, u64 mask, u32 bit0)
{
	for (u32 i = 0; i < n; i++)
		if (bit0 + i < 64u && (mask & (1ull << (bit0 + i)))) {
			c[i].base = c[i].total;
			c[i].prev = 0;
		}
}

static void pm_swap(struct pm_ctr *c, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		c[i].prev = c[i].total - c[i].base;
		c[i].base = c[i].total;
	}
}

static void pm_restart(struct pm_ctr *c, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		c[i].base = c[i].total;
		c[i].prev = 0;
	}
}

static void pm_each(void (*fn)(struct pm_ctr *, u32))
{
	if (g_pm.fec_on)
		fn(g_pm.fec, PM_FEC__N);
	if (g_pm.lan_on)
		fn(g_pm.lan, PRX300_RMON__N);
	for (u32 s = 1; s < 256u; s++)
		if (g_pm.gem[s].on)
			fn(g_pm.gem[s].c, PM_GEM__N);
}

static void pm_fec_sample(void)
{
	struct prx300_fec_counters fc;
	bool first = !g_pm.fec_on;
	memset(&fc, 0, sizeof fc);
	if (g_pm_src.fec(&fc) != 0)
		return;   /* a failed read: the last sample stands */
	pm_ctr_sample(&g_pm.fec[PM_FEC_BYTES], fc.bytes_corr, 40u, 1u, first);
	pm_ctr_sample(&g_pm.fec[PM_FEC_WCORR], fc.words_corr, 40u, 1u, first);
	pm_ctr_sample(&g_pm.fec[PM_FEC_WUNCORR], fc.words_uncorr, 40u, 1u, first);
	pm_ctr_sample(&g_pm.fec[PM_FEC_WORDS], fc.frames, 40u, PRX300_FEC_WORDS_PER_FRAME, first);
	pm_ctr_sample(&g_pm.fec[PM_FEC_SECS], fc.fec_sec, 32u, 1u, first);
	g_pm.fec_on = true;
}

static void pm_lan_sample(void)
{
	struct prx300_rmon r;
	bool first = !g_pm.lan_on;
	if (g_pm_src.rmon(PRX300_LAN_LPORT, 0u, &r) != 0)
		return;
	for (u32 i = 0; i < PRX300_RMON__N; i++)
		pm_ctr_sample(&g_pm.lan[i], r.v[i], (i == PRX300_RMON_RX_BYTES || i == PRX300_RMON_TX_BYTES) ? 64u : 32u,
			      1u, first);
	g_pm.lan_on = true;
}

/* a GEM port's set follows its slot: a slot freed stops it, a slot another GEM port took starts it anew */
static void pm_gem_sample(u32 slot)
{
	struct prx300_rmon r;
	if (slot == 0u || slot >= 256u)
		return;
	if (!g_gems[slot].used || g_gems[slot].is_omci) {
		g_pm.gem[slot].on = false;
		return;
	}
	if (g_pm_src.rmon(PRX300_GEM_LPORT, slot, &r) != 0)
		return;
	bool first = !g_pm.gem[slot].on || g_pm.gem[slot].gem_id != (u16)g_gems[slot].gem_id;
	struct pm_ctr *c = g_pm.gem[slot].c;
	pm_ctr_sample(&c[PM_GEM_RXF], r.v[PRX300_RMON_RX_PKTS], 32u, 1u, first);
	pm_ctr_sample(&c[PM_GEM_RXB], r.v[PRX300_RMON_RX_BYTES], 64u, 1u, first);
	pm_ctr_sample(&c[PM_GEM_TXF], r.v[PRX300_RMON_TX_PKTS], 32u, 1u, first);
	pm_ctr_sample(&c[PM_GEM_TXB], r.v[PRX300_RMON_TX_BYTES], 64u, 1u, first);
	g_pm.gem[slot].on = true;
	g_pm.gem[slot].gem_id = (u16)g_gems[slot].gem_id;
}

void prx300_pm_step(void)
{
	pm_src_init();
	pm_fec_sample();
	pm_lan_sample();
	for (u32 s = 1; s < 256u; s++)
		if (g_gems[s].used || g_pm.gem[s].on)
			pm_gem_sample(s);
}

void prx300_iphost_mac_from_serial(const u8 *serial, u32 n, u8 mac[6])
{
	char s[16];
	u32 len = 0;
	u64 suffix = 0, v;
	bool hex;
	for (u32 i = 0; i < n && len < 12u; i++)
		if (serial[i] != 0u)
			s[len++] = (char)serial[i];
	while (len > 0u && s[len - 1u] == '\n')
		len--;
	/* filterhex drops whitespace and keeps only whole hex pairs: from a six-character tail that is three pairs exactly when
	 * all six are hex digits (fewer pairs make 8311 a malformed address: the fallback here) */
	hex = len >= 6u;
	for (u32 i = len >= 6u ? len - 6u : 0u; hex && i < len; i++)
		hex = (s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f') || (s[i] >= 'A' && s[i] <= 'F');
	if (hex) {
		for (u32 i = len - 6u; i < len; i++)
			suffix = suffix << 4 | (u64)(s[i] <= '9' ? s[i] - '0' : (s[i] | 0x20) - 'a' + 10);
	} else {
		struct sha256 c;
		u8 d[SHA256_LEN];
		sha256_init(&c);
		sha256_update(&c, s, len);
		sha256_final(&c, d);
		suffix = ((u64)d[0] << 16) | ((u64)d[1] << 8) | d[2];   /* the first six hex digits */
	}
	v = ((0x10b36full << 24) | suffix) + 1u;
	for (int i = 5; i >= 0; i--) {
		mac[i] = (u8)v;
		v >>= 8;
	}
}

int prx300_iphost_mac(u8 mac[6])
{
	prx300_mgmt_mac(mac);
	return 0;
}

void prx300_pm_tick(void)
{
	if (!prx300_is_active())
		return;
	prx300_pm_step();
}

/* the interval end: every counter sampled now, the interval up to here becomes the previous one */
void prx300_pm_interval_end(void)
{
	prx300_pm_step();
	pm_each(pm_swap);
}

static void pm_put64(u8 *p, u64 v)
{
	set_be32(p, (u32)(v >> 32));
	set_be32(p + 4, (u32)v);
}

/* the UNI's lan_cnt_val at p (PM_LAN_FIELDS u64): the totals (total) or an interval (curr / previous) */
static void pm_lan_fill(u8 *p, bool total, bool curr)
{
	memset(p, 0, PM_LAN_FIELDS * 8u);
	if (!g_pm.lan_on)
		return;
	for (u32 i = 0; i < sizeof g_pm_lan_map / sizeof g_pm_lan_map[0]; i++) {
		const struct pm_ctr *c = &g_pm.lan[g_pm_lan_map[i].ctr];
		pm_put64(p + 8u * g_pm_lan_map[i].field, total ? c->total : pm_val(c, curr));
	}
}

static void pm_lan_reset(u64 mask)
{
	for (u32 i = 0; i < sizeof g_pm_lan_map / sizeof g_pm_lan_map[0]; i++)
		if (mask & (1ull << g_pm_lan_map[i].field))
			pm_reset_mask(&g_pm.lan[g_pm_lan_map[i].ctr], 1u, 1u, 0u);
}

/* omcid's PM ioctls (the cases of prx300_omcid_ioctl): 1 = answered, 0 = not a PM ioctl */
static int prx300_pm_ioctl(u32 cmd, u8 *b, u32 size, int *rc)
{
	*rc = 0;
	switch (cmd) {
	case PM_IOC_GTC_COUNTER_GET:
		if (b && size >= 176u) {
			u32 mask = get_be32(b + 0);
			bool curr = get_be32(b + 4) != 0u;
			pm_src_init();
			pm_fec_sample();
			memset(b + 8, 0, size - 8u);
			if (g_pm.fec_on)
				for (u32 i = 0; i < PM_FEC__N; i++)
					pm_put64(b + 8u + 8u * (PM_GTC_FEC_FIELD0 + i), pm_val(&g_pm.fec[i], curr));
			pm_reset_mask(g_pm.fec, PM_FEC__N, mask, PM_GTC_FEC_FIELD0);
		}
		return 1;
	case PM_IOC_GTC_COUNTER_RESET:
		if (b && size >= 4u) {
			pm_src_init();
			pm_fec_sample();
			pm_reset_mask(g_pm.fec, PM_FEC__N, get_be32(b + 0), PM_GTC_FEC_FIELD0);
		}
		return 1;
	case PM_IOC_GEM_COUNTER_GET:
		if (b && size >= 44u) {
			u32 slot = get_be32(b + 0), mask = get_be32(b + 4);
			bool curr = get_be32(b + 8) != 0u;
			memset(b + 12, 0, size - 12u);
			if (slot > 0u && slot < 256u) {
				pm_src_init();
				pm_gem_sample(slot);
				if (g_pm.gem[slot].on) {
					for (u32 i = 0; i < PM_GEM__N; i++)
						pm_put64(b + 12u + 8u * i, pm_val(&g_pm.gem[slot].c[i], curr));
					pm_reset_mask(g_pm.gem[slot].c, PM_GEM__N, mask, 0u);
				}
			}
		}
		return 1;
	case PM_IOC_GEM_COUNTER_RESET:
		if (b && size >= 8u) {
			u32 slot = get_be32(b + 0);
			if (slot > 0u && slot < 256u) {
				pm_src_init();
				pm_gem_sample(slot);
				if (g_pm.gem[slot].on)
					pm_reset_mask(g_pm.gem[slot].c, PM_GEM__N, get_be32(b + 4), 0u);
			}
		}
		return 1;
	case PM_IOC_GEM_TOTAL_GET:
		if (b && size >= 36u) {
			u32 slot = get_be32(b + 0);
			memset(b + 4, 0, size - 4u);
			if (slot > 0u && slot < 256u) {
				pm_src_init();
				pm_gem_sample(slot);
				if (g_pm.gem[slot].on)
					for (u32 i = 0; i < PM_GEM__N; i++)
						pm_put64(b + 4u + 8u * i, g_pm.gem[slot].c[i].total);
			}
		}
		return 1;
	case PM_IOC_LAN_TOTAL_GET:
		if (b && size >= 4u + PM_LAN_FIELDS * 8u) {
			bool uni = get_be32(b + 0) == 0u;   /* the PRX126's one UNI */
			pm_src_init();
			if (uni)
				pm_lan_sample();
			pm_lan_fill(b + 4, true, false);
			if (!uni)
				memset(b + 4, 0, PM_LAN_FIELDS * 8u);
		}
		return 1;
	case PM_IOC_LAN_COUNTER_GET:
		if (b && size >= 16u + PM_LAN_FIELDS * 8u) {
			bool uni = get_be32(b + 0) == 0u;
			u64 mask = ((u64)get_be32(b + 4) << 32) | get_be32(b + 8);
			bool curr = get_be32(b + 12) != 0u;
			pm_src_init();
			if (uni)
				pm_lan_sample();
			pm_lan_fill(b + 16, false, curr);
			if (!uni)
				memset(b + 16, 0, PM_LAN_FIELDS * 8u);
			else
				pm_lan_reset(mask);
		}
		return 1;
	case PM_IOC_LAN_COUNTER_RESET:
		if (b && size >= 12u && get_be32(b + 0) == 0u) {
			pm_src_init();
			pm_lan_sample();
			pm_lan_reset(((u64)get_be32(b + 4) << 32) | get_be32(b + 8));
		}
		return 1;
	case PM_IOC_SCE_COUNTER_GET:
		/* type 6 is a bridge port's egress frames (omcid_api_pm.c ext_bridge_port: the frames of the Ethernet extended PM
		 * 334/425 downstream on a UNI-side port, beside the UNI's tx bytes). The PRX126 has one UNI and its GPE tables read
		 * as zero, so every bridge port reads as the UNI's: its tx frames. Every other SCE count stays 0 */
		if (b && size >= 12u) {
			u32 type = get_be32(b + 0), v = 0;
			if (type == 6u) {
				pm_src_init();
				pm_lan_sample();
				if (g_pm.lan_on)
					v = (u32)g_pm.lan[PRX300_RMON_TX_PKTS].total;
			}
			set_be32(b + 8, v);
		}
		return 1;
	case PM_IOC_ONU_SYNC_TIME_SET:
		/* Falcon restarts its interval here: the counters up to now, then a new current interval, no previous one */
		prx300_pm_step();
		pm_each(pm_restart);
		return 1;
	default:
		return 0;
	}
}

int prx300_omcid_ioctl(bool is_optic, u32 cmd, void *data, u32 size)
{
	if (saturn_is_active())
		return saturn_omcid_ioctl(is_optic, cmd, data, size);
	u8 *b = (u8 *)data;
	int rc;

	/* First try the shared typed getters (DDM RX/TX/LT/DT/VCC, PLOAM, PSM, VERSION) */
	rc = prx300_typed_ioctl(is_optic, cmd, data, size);
	if (rc != -ENOTTY)
		return rc;

	if (is_optic)
		return 0;
	if (prx300_pm_ioctl(cmd, b, size, &rc))
		return rc;

	switch (cmd) {
	case 0x400c0111u: /* OMCID_IOC_ONU_PORTMAP_GET (12 B): cnt_lport @0, map[11] @1 */
		if (b && size >= 2u) {
			memset(b, 0, size);
			b[0] = 1u; /* 1 physical LAN UNI port (eth0_0 10GBASE-R) */
			b[1] = 0u;
		}
		return 0;
	case 0x401c0461u: /* OMCID_IOC_GPE_CAPABILITY_GET (28 B) */
		if (b && size >= 28u) {
			memset(b, 0, size);
			set_be32(b + 0, 256u);  /* max_gem_port */
			set_be32(b + 4, 32u);   /* max_tcont */
			set_be32(b + 8, 1u);    /* max_eth_uni */
			set_be32(b + 12, 0u);
			set_be32(b + 16, 88u);  /* max_queue */
			set_be32(b + 20, 2594u);
			set_be32(b + 24, 4u);
		}
		return 0;
	case 0x40080314u: /* OMCID_IOC_GTC_SERIAL_NUMBER_GET (8 B) */
		if (b && size >= 8u)
			prx300_cred_get(b, NULL);
		return 0;
	case 0x400a0316u: /* OMCID_IOC_GTC_PW_GET (10 B) */
	case 0x40240316u: /* OMCID_IOC_GTC_PW_GET (36 B) */
		if (b && size >= 10u)
			memcpy(b, g_prx300_reg, size >= sizeof g_prx300_reg ? sizeof g_prx300_reg : 10u);
		return 0;
	case 0x40040108u: /* OMCID_IOC_ONU_LINE_ENABLE_GET (4 B) */
		if (b && size >= 4u)
			set_be32(b, g_prx300_line_en ? 1u : 0u);
		return 0;
	case 0x80040107u: /* OMCID_IOC_ONU_LINE_ENABLE_SET (4 B) */
		if (b && size >= 4u) {
			bool want_on = (get_be32(b) != 0u);
			if (!want_on && g_prx300_line_en) {
				prx300_dataplane_reset();
				if (prx300_mbox_reset(g_prx300_mode) == 0) {
					for (int i = 0; i < 40; i++) {
						usleep(100000);
						if (prx300_serdes_is_ready())
							break;
					}
				}
				g_prx300_line_en = false;
				prx300_omci_ik_clear();
			} else if (want_on && !g_prx300_line_en) {
				prx300_pon_bringup(g_prx300_mode, true);
			}
		}
		return 0;
	case 0x80080313u: /* FIO_GTC_SERIAL_NUMBER_SET (8 B) */
		if (b && size >= 8u) {
			if (g_prx300_line_en)
				(void)prx300_cred_set(b, NULL, 0u, PRX300_PON_MODE_UNKNOWN);
			else
				memcpy(g_prx300_sn, b, 8u);
		}
		return 0;
	case 0x800a0315u: /* FIO_GTC_PASSWORD_SET (10 B) */
	case 0x80240315u: /* FIO_GTC_PASSWORD_SET (36 B) */
		if (b && size >= 10u) {
			if (g_prx300_line_en) {
				(void)prx300_cred_set(NULL, b, size, PRX300_PON_MODE_UNKNOWN);
			} else {
				u32 copy = size < sizeof g_prx300_reg ? size : (u32)sizeof g_prx300_reg;
				memcpy(g_prx300_reg, b, copy);
				if (copy < sizeof g_prx300_reg)
					memset(g_prx300_reg + copy, 0, sizeof g_prx300_reg - copy);
			}
		}
		return 0;
	case 0x402c0304u: { /* OMCID_IOC_GTC_STATUS_GET (44 B) */
		u32 cur = 1u;
		if (b && size >= 4u) {
			struct prx300_gtc_status gs;
			memset(b, 0, size);
			(void)prx300_ploam_state_get(&cur, NULL, NULL);
			set_be32(b + 0, cur);
			/* @0x24 the ONU response time in ns, ANI-G attribute 13 (omci_api_ani_g_response_time_get): the PON FW's own
			 * (0x2023 word 2: 34999 on a PRX126, where the operator's XSR151DK uploads 35000); a failed read leaves 0 */
			pm_src_init();
			if (size >= 0x28u && g_pm_src.gtc(&gs) == 0)
				set_be32(b + 0x24, gs.response_time);
		}
		return 0;
	}
	case 0xc0340704u: { /* OMCID_IOC_LAN_PORT_CFG_GET (52 B): struct lan_port_cfg_751 (src/omcid/omcid_uni.h) */
		/* The single LAN port (eth0_0, 10GBASE-R to the host) is always configured. Answer the config read in
		 * lan_port_cfg_751's own layout, as Falcon's driver reports the SFP host lane (src/common/omng_host_lane.h).
		 * omcid treats mode == OFF (0) as "LAN not available": it then hides ME 11 from the MIB upload, reports
		 * its operational state disabled and skips its configuration. The caller's index is kept. */
		if (b && size >= 52u) {
			u32 index = get_be32(b + 0);
			bool up = false;
			u32 sp = 0u;
			(void)prx300_lan_status(&up, &sp);
			memset(b, 0, size);
			set_be32(b + 0, index);
			set_be32(b + 4, 1u);           /* uni_port_en */
			set_be32(b + 8, 0xffffffffu);  /* mdio_dev_addr:     -1, no PHY (a SerDes host lane) */
			set_be32(b + 12, 4u);          /* gmux_mode:         OMNG_HOST_LANE_GMUX */
			set_be32(b + 16, 15u);         /* mode:              OMNG_HOST_LANE_MODE (TBI_PHY, not OFF) */
			set_be32(b + 20, 1u);          /* duplex_mode:       OMNG_HOST_LANE_DUPLEX (FULL) */
			set_be32(b + 24, 4u);          /* flow_control_mode: OMNG_HOST_LANE_FLOW */
			/* speed_mode: the host link's rate (10G = PRX300_LAN_SPEED_10000: ME 11 sensed type 49) */
			set_be32(b + 28, prx300_lan_speed_mode(up, sp));
			set_be32(b + 40, 3u);          /* autoneg_mode:      OMNG_HOST_LANE_ANEG */
		}
		return 0;
	}
	case 0xc010070au: { /* FIO_LAN_PORT_STATUS_GET (16 B) */
		bool up = false;
		u32 sp = 0u;
		(void)prx300_lan_status(&up, &sp);
		if (b && size >= 16u) {
			memset(b, 0, size);
			set_be32(b + 4, 1u);
			set_be32(b + 8, up ? 1u : 0u);
			set_be32(b + 12, sp);
		}
		return 0;
	}
	case 0x8008041bu: { /* OMCID_IOC_GPE_TCONT_CREATE (8 B): epn @0, policy @4 */
		if (b && size >= 8u) {
			u32 idx = get_be32(b + 0);
			if (idx < 32u) {
				g_tconts[idx].used = true;
				if (g_tconts[idx].alloc_id == 0u)
					g_tconts[idx].alloc_id = 0xffu;
				g_tconts[idx].reg_ep = idx;
				g_tconts[idx].pre_ep = 127u;
				snprintf(g_tconts[idx].ifname, sizeof g_tconts[idx].ifname,
					 "tcont%u", idx);
			}
		}
		return 0;
	}
	case 0x8010041cu: { /* OMCID_IOC_GPE_TCONT_SET (16 B): idx @0, alloc_id @4, reg_ep @8, pre_ep @12 */
		if (b && size >= 16u) {
			u32 idx = get_be32(b + 0);
			u32 aid = get_be32(b + 4);
			if (idx < 32u) {
				bool changed = g_tconts[idx].used && g_tconts[idx].alloc_id != aid;
				g_tconts[idx].used = true;
				g_tconts[idx].alloc_id = aid;
				g_tconts[idx].reg_ep = get_be32(b + 8);
				g_tconts[idx].pre_ep = get_be32(b + 12);
				snprintf(g_tconts[idx].ifname, sizeof g_tconts[idx].ifname,
					 "tcont%u", idx);
				if (changed)
					(void)prx300_gem_netdev_del(g_tconts[idx].ifname);
				if (aid > 0u && aid != 0xffu && aid < 0xffffu) {
					u32 tc_ifidx;
					(void)prx300_tcont_netdev_add(g_tconts[idx].ifname,
								      (u16)(idx + 1u), (u16)aid);
					tc_ifidx = if_nametoindex(g_tconts[idx].ifname);
					/* Re-bind any unicast/US data GEM created before T-CONT Alloc-ID was set */
					if (tc_ifidx != 0u) {
						bool rebuilt_gem = false;
						for (int i = 1; i < 256; i++) {
							struct prx300_gem_ent *g = &g_gems[i];
							bool match_tcont = (g->tcont_idx == (int)idx && g->tcont_ifidx != tc_ifidx) ||
									   (g->tcont_idx < 0 && g->tcont_ifidx == 0u);
							if (!g->used || g->is_mc || g->dir == 2u || !match_tcont)
								continue;
							if (g->gem_id == g_mgmt_gem_id)
								prx300_mgmt_del_locked();
							prx300_del_vlan_children_of(g->ifname);
							(void)prx300_gem_netdev_del(g->ifname);
							(void)prx300_gem_netdev_add_ext(
								g->ifname, (u8)i, (u16)g->gem_id,
								tc_ifidx, (u8)g->dir,
								(u8)(g->enc & 0x3u), 0u, 0u);
							if_disable_ipv6(g->ifname);
							(void)if_set_flags(g->ifname, IFF_UP | IFF_PROMISC);
							g->tcont_ifidx = tc_ifidx;
							rebuilt_gem = true;
						}
						if (rebuilt_gem) {
							if (g_svc_nrules > 0u) {
								g_svc_applied = false;
								prx300_svc_apply_locked();
							}
							if (g_mgmt_gem_id != 0u)
								prx300_mgmt_apply_locked();
						}
					}
				}
			}
		}
		return 0;
	}
	case 0xc010041du: { /* OMCID_IOC_GPE_TCONT_GET (16 B): idx @0 */
		if (b && size >= 16u) {
			u32 idx = get_be32(b + 0);
			if (idx < 32u) {
				if (g_tconts[idx].used) {
					set_be32(b + 4, g_tconts[idx].alloc_id ?
							g_tconts[idx].alloc_id : 0xffu);
					set_be32(b + 8, g_tconts[idx].reg_ep);
					set_be32(b + 12, g_tconts[idx].pre_ep);
				} else {
					set_be32(b + 4, 0xffu);
					set_be32(b + 8, idx);
					set_be32(b + 12, 127u);
				}
				return 0;
			}
		}
		return -EINVAL;
	}
	case 0x8004041eu: { /* OMCID_IOC_GPE_TCONT_DELETE (4 B): idx @0 */
		if (b && size >= 4u) {
			u32 idx = get_be32(b + 0);
			if (idx < 32u && g_tconts[idx].used) {
				(void)prx300_gem_netdev_del(g_tconts[idx].ifname);
				memset(&g_tconts[idx], 0, sizeof g_tconts[idx]);
				g_tconts[idx].alloc_id = 0xffu;
			}
		}
		return 0;
	}
	case 0xc01c0404u: /* OMCID_IOC_GPE_GEM_PORT_ADD (28 B): gem_id @0, gem_idx @4, is_omci @8, is_mc @12, dir @16, en @20, enc @24 */
	case 0x801c045cu: { /* OMCID_IOC_GPE_GEM_PORT_SET (28 B) */
		if (b && size >= 28u) {
			u32 gid = get_be32(b + 0);
			u32 is_omci = get_be32(b + 8);
			u32 is_mc = get_be32(b + 12);
			u32 dir = get_be32(b + 16);
			u32 en = get_be32(b + 20);
			u32 enc = get_be32(b + 24);
			if (is_omci || gid == 0u) {
				set_be32(b + 4, 0u);
				return 0;
			}
			int slot = prx300_gem_alloc_slot(gid);
			if (slot > 0) {
				struct prx300_gem_ent *g = &g_gems[slot];
				bool was_used = g->used;
				u32 old_tc = g->tcont_ifidx;
				u32 old_enc = g->enc;
				u32 eff_dir = dir ? dir : 3u;
				if (!was_used)
					g->tcont_idx = -1;
				if (g_gem_tcont_hint_gid == (u16)gid && g_gem_tcont_hint_idx >= 0) {
					g->tcont_idx = g_gem_tcont_hint_idx;
					g_gem_tcont_hint_gid = 0u;
					g_gem_tcont_hint_idx = -1;
				}
				if (g_gem_enc_hint_gid == (u16)gid && g_gem_enc_hint_ring >= 0) {
					enc = (u32)(g_gem_enc_hint_ring & 0x3);
					g_gem_enc_hint_gid = 0u;
					g_gem_enc_hint_ring = -1;
				} else if (was_used && enc == 0u && old_enc != 0u) {
					enc = old_enc;
				}
				u32 tc_ifidx = (is_mc || eff_dir == 2u) ?
					       0u : prx300_tcont_ifidx_for(g->tcont_idx);
				if (was_used && old_tc != tc_ifidx) {
					if (g->gem_id == g_mgmt_gem_id)
						prx300_mgmt_del_locked();
					prx300_del_vlan_children_of(g->ifname);
					(void)prx300_gem_netdev_del(g->ifname);
				}
				g->used = true;
				g->gem_id = gid;
				g->is_omci = is_omci;
				g->is_mc = is_mc;
				g->dir = eff_dir;
				g->enable = en;
				g->enc = enc & 0x3u;
				g->tcont_ifidx = tc_ifidx;
				snprintf(g->ifname, sizeof g->ifname, "gem%u", gid);
				set_be32(b + 4, (u32)slot);
				(void)prx300_gem_netdev_add_ext(
					g->ifname, (u8)slot, (u16)gid,
					tc_ifidx,
					(u8)(is_mc ? 2u : g->dir),
					(u8)(g->enc & 0x3u), 0u, (u8)(is_mc ? 1u : 0u));
				if (was_used && old_tc == tc_ifidx && old_enc != g->enc)
					(void)prx300_gem_netdev_change_enc(g->ifname, (u8)(g->enc & 0x3u));
				if_disable_ipv6(g->ifname);
				(void)if_set_flags(g->ifname, IFF_UP | IFF_PROMISC);
				if (was_used && old_tc != tc_ifidx) {
					if (g_svc_nrules > 0u) {
						g_svc_applied = false;
						prx300_svc_apply_locked();
					}
					if (g_mgmt_gem_id != 0u)
						prx300_mgmt_apply_locked();
				}
			}
		}
		return 0;
	}
	case 0xc01c0406u: { /* OMCID_IOC_GPE_GEM_PORT_GET (28 B): gem_id @0 */
		if (b && size >= 28u) {
			u32 gid = get_be32(b + 0);
			int slot = prx300_gem_find_by_id(gid);
			if (slot > 0) {
				struct prx300_gem_ent *g = &g_gems[slot];
				set_be32(b + 4, (u32)slot);
				set_be32(b + 8, g->is_omci);
				set_be32(b + 12, g->is_mc);
				set_be32(b + 16, g->dir);
				set_be32(b + 20, g->enable);
				set_be32(b + 24, g->enc);
				return 0;
			}
		}
		return -ENOENT;
	}
	case 0x80040405u: { /* OMCID_IOC_GPE_GEM_PORT_DELETE (4 B): gem_port_id @0 */
		if (b && size >= 4u) {
			u32 gid = get_be32(b + 0);
			int slot = prx300_gem_find_by_id(gid);
			if (slot > 0) {
				if (gid == g_mgmt_gem_id)
					prx300_mgmt_del_locked();
				prx300_del_vlan_children_of(g_gems[slot].ifname);
				(void)prx300_gem_netdev_del(g_gems[slot].ifname);
				memset(&g_gems[slot], 0, sizeof g_gems[slot]);
				g_svc_applied = false;
			}
		}
		return 0;
	}
	case 0xc118055bu: { /* OMCID_IOC_GPE_TAGGING_FILTER_CREATE (280 B): index @0 */
		if (b && size >= 4u) {
			u32 slot = 128u;
			for (u32 k = 0u; k < 128u; k++) {
				if (!g_prx300_tf_used[k]) {
					slot = k;
					break;
				}
			}
			if (slot >= 128u)
				return -ENOSPC;
			g_prx300_tf_used[slot] = true;
			set_be32(b + 0, slot);
		}
		return 0;
	}
	case 0x8004055cu: { /* OMCID_IOC_GPE_TAGGING_FILTER_DELETE (4 B): index @0 */
		if (b && size >= 4u) {
			u32 idx = get_be32(b + 0);
			if (idx < 128u)
				g_prx300_tf_used[idx] = false;
		}
		return 0;
	}
	case 0xc4140508u: { /* OMCID_IOC_GPE_EXT_VLAN_GET (1044 B): index @0, evt[1] @12, num_valid_rules @1040 */
		if (b && size >= 16u) {
			u32 idx = get_be32(b + 0);
			memset(b, 0, size);
			set_be32(b + 0, idx);
			if (idx < 128u && g_prx300_ev_valid[idx]) {
				set_be32(b + 12, 0x80000000u | (((idx << 6) & 0x3fffu) << 16));
				if (size >= 1042u)
					set_be16(b + 1040, g_prx300_ev_nrules[idx]);
			}
		}
		return 0;
	}
	case 0x84120509u: { /* OMCID_IOC_GPE_EXT_VLAN_SET (1042/1044 B) */
		if (b && size >= 16u) {
			u32 idx = get_be32(b + 0);
			if (idx < 128u) {
				bool valid = ((get_be32(b + 12) & 0x80000000u) != 0u);
				g_prx300_ev_valid[idx] = valid;
				g_prx300_ev_nrules[idx] = (valid && size >= 1042u) ? get_be16(b + 1040) : 0u;
			}
		}
		return 0;
	}
	case 0x40040410u: { /* OMCID_IOC_GPE_METER_CREATE (4 B): index @0 */
		if (b && size >= 4u) {
			u32 slot = 128u;
			for (u32 k = 0u; k < 128u; k++) {
				if (!g_prx300_meter_used[k]) {
					slot = k;
					break;
				}
			}
			if (slot >= 128u)
				return -ENOSPC;
			g_prx300_meter_used[slot] = true;
			set_be32(b + 0, slot);
		}
		return 0;
	}
	case 0x80040411u: { /* OMCID_IOC_GPE_METER_DELETE (4 B): index @0 */
		if (b && size >= 4u) {
			u32 idx = get_be32(b + 0);
			if (idx < 128u)
				g_prx300_meter_used[idx] = false;
		}
		return 0;
	}
	default:
		/* Falcon-only GPE/SCE internal table ioctls succeed as no-ops on PRX300 */
		if (b && size && ((cmd >> 29) == 2u))
			memset(b, 0, size);
		return 0;
	}
}
