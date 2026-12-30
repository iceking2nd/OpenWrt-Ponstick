/* SPDX-License-Identifier: GPL-2.0-only */
/* backend_saturn.c — Cortina Access Saturn (CA8271S) PON HAL backend.
 *
 * Uses libca-sdk.so (ca_special_packet_set, ca_rx_register, ca_tx with CA_TX_BYPASS_FWD_ENGINE,
 * ca_generate_omci_mic, ca_gpon_port_*, ca_eth_port_*, ca_l2_vlan_*) and /dev/i2c-0 SFF-8472 DDM.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "gpon/pon_hal.h"
#include "gpon/gpon.h"
#include "crc32/crc32.h"

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CA_PORT_CPU_0    0x00040010u
#define CA_PORT_OMCI_SRC 0x00030004u
#define CA_PORT_PON_7    0x00030007u
#define CA_PORT_GPON_7   0x00020007u
#define CA_PORT_ETH_6    0x00030006u
#define CA_PKT_TYPE_OMCI 5u
#define CA_TX_BYPASS_FWD 0x40u

struct sat_pkt_block {
	void *next;
	uint8_t *data;
	uint32_t len;
	uint32_t rsvd[2];
};

typedef uint32_t (*sat_rx_cb_t)(uint32_t dev, void *pkt, void *cookie);
typedef uint32_t (*sat_sp_set_fn)(uint32_t dev, uint32_t src_port, uint32_t pkt_type,
				  uint8_t fwd_cpu, uint32_t cpu_port, uint8_t prio, void *opt);
typedef uint32_t (*sat_rx_reg_fn)(uint32_t dev, uint32_t type, sat_rx_cb_t fn,
				  uint8_t prio, void *cookie, uint32_t flags);
typedef uint32_t (*sat_tx_fn)(uint32_t dev, void *pkt);
typedef uint32_t (*sat_u32_get_fn)(uint32_t dev, uint32_t port, uint32_t *val);
typedef uint32_t (*sat_u8_set_fn)(uint32_t dev, uint32_t port, uint8_t val);
typedef uint32_t (*sat_u32_set_fn)(uint32_t dev, uint32_t port, uint32_t val);
typedef uint32_t (*sat_tx_en_fn)(uint32_t dev, uint8_t en);
typedef uint32_t (*sat_omci_mic_fn)(uint32_t dev, uint8_t dir, const uint8_t *msg,
				    uint32_t msg_len, uint8_t mic_len, uint8_t *mic);
typedef uint32_t (*sat_tcont_set_fn)(uint16_t dev, uint32_t port, uint32_t alloc_id,
				     uint32_t tcont_id, uint8_t enable, void *sched);
typedef uint32_t (*sat_us_q_set_fn)(uint16_t dev, uint32_t port, uint32_t queue_id,
				    uint8_t enable, uint32_t tcont_id, uint16_t sched_id,
				    uint32_t weight, uint8_t prio);
typedef uint32_t (*sat_gem_add_fn)(uint16_t dev, uint32_t port, void *gem);
typedef uint32_t (*sat_gem_del_fn)(uint16_t dev, uint32_t port, uint16_t gem_index);
typedef uint32_t (*sat_vlan_fn)(uint16_t dev, uint32_t vid);
typedef uint32_t (*sat_vlan_port_set_fn)(uint16_t dev, uint32_t vid, uint8_t mem_cnt,
					 uint32_t *mem_ports, uint8_t untag_cnt,
					 uint32_t *untag_ports);
typedef uint32_t (*sat_cls_add_fn)(uint16_t dev, uint32_t prio, void *key,
				   void *mask, void *action, uint32_t *index);
typedef uint32_t (*sat_cls_del_fn)(uint16_t dev, uint32_t index);
typedef uint32_t (*sat_cls_del_all_fn)(uint16_t dev);
typedef uint32_t (*sat_port_policer_set_fn)(uint16_t dev, uint32_t port, void *policer);
typedef uint32_t (*sat_l2_flood_rate_set_fn)(uint16_t dev, uint32_t port, uint32_t ptype,
					     uint8_t pps, uint32_t rate);

struct sat_tcont_ent {
	bool used;
	bool hw_set;
	u32 alloc_id;
	u32 reg_ep;
	u32 pre_ep;
};

struct sat_gem_ent {
	bool used;
	bool hw_added;
	u16 hw_gem_index;
	u32 gem_id;
	u32 tcont_id;
	u32 is_omci;
	u32 is_mc;
	u32 dir;
	u32 enable;
	u32 enc;
};

static int g_sat_checked = -1;
static int g_sat_native = 0;
static int g_native_gem_slots = 128;
static int g_sat_rx_wr = -1;
static int g_sat_pon_mode = 4;
static u8  g_sat_sn[8] = { 'Z', 'T', 'E', 'G', 0x23, 0x30, 0x00, 0x03 };
static u8  g_sat_pw[36];
static bool g_sat_line_en = true;

static struct sat_tcont_ent g_sat_tconts[32];
static struct sat_gem_ent   g_sat_gems[256];
static bool g_sat_tf_used[128];
static bool g_sat_ev_valid[128];
static u16  g_sat_ev_nrules[128];
static bool g_sat_meter_used[128];

static void *g_sdk_h;
static sat_sp_set_fn    g_sp_set;
static sat_rx_reg_fn    g_rx_reg;
static sat_tx_fn        g_ca_tx;
static sat_omci_mic_fn  g_omci_mic;
static sat_u32_get_fn   g_onu_state_get;
static sat_u32_get_fn   g_onu_id_get;
static sat_u32_get_fn   g_onu_eqd_get;
static sat_u32_get_fn   g_omci_pid_get;
static sat_u32_get_fn   g_eth_link_get;
static sat_u32_get_fn   g_eth_speed_get;
static sat_u8_set_fn    g_port_en_set;
static sat_u32_set_fn   g_laser_mode_set;
static sat_tx_en_fn     g_laser_tx_set;
static sat_tcont_set_fn     g_tcont_set;
static sat_us_q_set_fn      g_us_q_set;
static sat_gem_add_fn       g_gem_add;
static sat_gem_del_fn       g_gem_del;
static sat_vlan_fn          g_vlan_create;
static sat_vlan_port_set_fn g_vlan_port_set;
static sat_cls_add_fn       g_cls_add;
static sat_cls_del_fn       g_cls_del;
static sat_cls_del_all_fn   g_cls_del_all;
static sat_port_policer_set_fn g_port_policer_set;
static sat_l2_flood_rate_set_fn g_l2_flood_rate_set;

static uint32_t g_sat_cls_ids[64];
static uint32_t g_sat_cls_cnt;

static void sat_dp_log(const char *fmt, ...)
{
	if (!getenv("SATURN_DP_DEBUG") && access("/tmp/saturn_dp.debug", F_OK) != 0)
		return;
	FILE *f = fopen("/tmp/saturn_dp.log", "a");
	if (!f)
		return;
	va_list ap;
	va_start(ap, fmt);
	vfprintf(f, fmt, ap);
	fputc('\n', f);
	va_end(ap);
	fclose(f);
}

#define SATURN_PON_SYS  "/sys/class/saturn-pon/pon0"
#define SATURN_OMCI_DEV "/dev/saturn_omci"

static int sat_read_sysfs(const char *path, char *buf, size_t bufsz)
{
	FILE *f = fopen(path, "r");
	if (!f)
		return -1;
	size_t n = fread(buf, 1, bufsz - 1, f);
	fclose(f);
	buf[n] = '\0';
	while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
		buf[--n] = '\0';
	return 0;
}

static int sat_write_sysfs(const char *path, const char *val)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	size_t len = strlen(val);
	ssize_t n = write(fd, val, len);
	int err = (n == (ssize_t)len) ? 0 : (n < 0 ? -errno : -EIO);
	close(fd);
	return err;
}

static bool saturn_is_active(void)
{
	if (g_sat_checked < 0) {
		struct stat st;
		if (stat(SATURN_OMCI_DEV, &st) == 0 && stat(SATURN_PON_SYS, &st) == 0) {
			g_sat_native = 1;
			g_sat_checked = 1;
		} else if (stat("/dev/ca-sdk-dev", &st) == 0) {
			g_sat_native = 0;
			g_sat_checked = 1;
		} else {
			g_sat_native = 0;
			g_sat_checked = 0;
		}
	}
	return g_sat_checked != 0;
}

static void saturn_parse_scfg(void)
{
	FILE *f = fopen("/config/scfg.txt", "r");
	if (!f)
		return;
	char line[256];
	while (fgets(line, sizeof line, f)) {
		char *eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq = '\0';
		char *val = eq + 1;
		char *semi = strchr(val, ';');
		if (semi)
			*semi = '\0';
		while (*val == ' ' || *val == '\t')
			val++;
		if (strstr(line, "CFG_ID_PON_MAC_MODE")) {
			g_sat_pon_mode = (int)strtol(val, NULL, 0);
		} else if (strstr(line, "CFG_ID_PON_VENDOR_ID")) {
			for (int i = 0; i < 4 && val[i]; i++)
				g_sat_sn[i] = (u8)val[i];
		} else if (strstr(line, "CFG_ID_PON_VSSN")) {
			u32 v = (u32)strtoul(val, NULL, 0);
			set_be32(g_sat_sn + 4, v);
		}
	}
	fclose(f);
}

static bool saturn_sdk_init(void)
{
	(void)saturn_is_active();
	if (g_sat_native) {
		static bool native_inited;
		if (!native_inited) {
			char sn[32], mode[32];
			unsigned int vssn;
			if (!sat_read_sysfs(SATURN_PON_SYS "/mode", mode, sizeof mode) &&
			    !strncmp(mode, "gpon ", 5))
				g_native_gem_slots = 64;
			if (!sat_read_sysfs(SATURN_PON_SYS "/serial", sn, sizeof sn) &&
			    strlen(sn) == 12 && sscanf(sn + 4, "%8x", &vssn) == 1) {
				memcpy(g_sat_sn, sn, 4);
				set_be32(g_sat_sn + 4, vssn);
			}
			native_inited = true;
		}
		return true;
	}
	if (g_sdk_h)
		return true;
	saturn_parse_scfg();
	(void)dlopen("/usr/lib/libnl-3.so.200", RTLD_NOW | RTLD_GLOBAL);
	(void)dlopen("/lib/libca-plat-user.so", RTLD_NOW | RTLD_GLOBAL);
	g_sdk_h = dlopen("/lib/libca-sdk.so", RTLD_NOW);
	if (!g_sdk_h)
		return false;

	g_sp_set         = (sat_sp_set_fn)dlsym(g_sdk_h, "ca_special_packet_set");
	g_rx_reg         = (sat_rx_reg_fn)dlsym(g_sdk_h, "ca_rx_register");
	g_ca_tx          = (sat_tx_fn)dlsym(g_sdk_h, "ca_tx");
	g_omci_mic       = (sat_omci_mic_fn)dlsym(g_sdk_h, "ca_generate_omci_mic");
	g_onu_state_get  = (sat_u32_get_fn)dlsym(g_sdk_h, "ca_gpon_port_onu_state_get");
	g_onu_id_get     = (sat_u32_get_fn)dlsym(g_sdk_h, "ca_gpon_port_onu_id_get");
	g_onu_eqd_get    = (sat_u32_get_fn)dlsym(g_sdk_h, "ca_gpon_port_onu_eqd_get");
	g_omci_pid_get   = (sat_u32_get_fn)dlsym(g_sdk_h, "ca_gpon_port_omci_port_id_get");
	g_eth_link_get   = (sat_u32_get_fn)dlsym(g_sdk_h, "ca_eth_port_link_status_get");
	g_eth_speed_get  = (sat_u32_get_fn)dlsym(g_sdk_h, "ca_eth_port_speed_get");
	g_port_en_set    = (sat_u8_set_fn)dlsym(g_sdk_h, "ca_port_enable_set");
	g_laser_mode_set = (sat_u32_set_fn)dlsym(g_sdk_h, "ca_gpon_port_laser_mode_set");
	g_laser_tx_set   = (sat_tx_en_fn)dlsym(g_sdk_h, "ca_pon_laser_tx_set");
	g_tcont_set      = (sat_tcont_set_fn)dlsym(g_sdk_h, "ca_gpon_port_tcont_set");
	g_us_q_set       = (sat_us_q_set_fn)dlsym(g_sdk_h, "ca_gpon_port_upstream_queue_set");
	g_gem_add        = (sat_gem_add_fn)dlsym(g_sdk_h, "ca_gpon_port_gem_port_add");
	g_gem_del        = (sat_gem_del_fn)dlsym(g_sdk_h, "ca_gpon_port_gem_port_delete");
	g_vlan_create    = (sat_vlan_fn)dlsym(g_sdk_h, "ca_l2_vlan_create");
	g_vlan_port_set  = (sat_vlan_port_set_fn)dlsym(g_sdk_h, "ca_l2_vlan_port_set");
	g_cls_add        = (sat_cls_add_fn)dlsym(g_sdk_h, "ca_classifier_rule_add");
	g_cls_del        = (sat_cls_del_fn)dlsym(g_sdk_h, "ca_classifier_rule_delete");
	g_cls_del_all    = (sat_cls_del_all_fn)dlsym(g_sdk_h, "ca_classifier_rule_delete_all");
	g_port_policer_set = (sat_port_policer_set_fn)dlsym(g_sdk_h, "ca_port_policer_set");
	g_l2_flood_rate_set = (sat_l2_flood_rate_set_fn)dlsym(g_sdk_h, "ca_l2_flooding_rate_set");
	if (g_cls_del_all)
		g_cls_del_all(0);
	/* Disable ca-ne.ko boot-default Port 6 policer (mode=1, cir=10000, cbs=0)
	 * which drops back-to-back microbursts (e.g. IPCP+IP6CP) and caps US at 10Mbps. */
	if (g_port_policer_set) {
		uint32_t pol[6];
		memset(pol, 0, sizeof pol);
		g_port_policer_set(0, CA_PORT_ETH_6, pol);
	}
	if (g_l2_flood_rate_set) {
		for (uint32_t t = 0; t < 3u; t++)
			g_l2_flood_rate_set(0, CA_PORT_ETH_6, t, 0, 0xffffffffu);
	}
	return true;
}

static uint32_t saturn_rx_cb(uint32_t dev, void *pkt_ptr, void *cookie)
{
	(void)dev;
	(void)cookie;
	if (!pkt_ptr || g_sat_rx_wr < 0)
		return 0;

	uint8_t *pkt = (uint8_t *)pkt_ptr;
	struct sat_pkt_block *blk = *(struct sat_pkt_block **)(pkt + 0);
	if (!blk || !blk->data || blk->len < 8u || blk->len > 1984u)
		return 0;

	(void)send(g_sat_rx_wr, blk->data, blk->len, MSG_DONTWAIT);
	return 0;
}

int pon_hal_omci_sock_open(bool *is_packet_sock)
{
	int sv[2];
	if (is_packet_sock)
		*is_packet_sock = false;
	if (!saturn_sdk_init())
		return -ENODEV;
	if (g_sat_native) {
		int fd = open(SATURN_OMCI_DEV, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			return -errno;
		(void)sat_write_sysfs(SATURN_PON_SYS "/laser_enable", "1");
		return fd;
	}
	if (socketpair(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sv) < 0)
		return -errno;
	g_sat_rx_wr = sv[1];

	uint8_t opt[32];
	memset(opt, 0, sizeof opt);
	if (g_sp_set) {
		g_sp_set(0, CA_PORT_OMCI_SRC, CA_PKT_TYPE_OMCI, 1, CA_PORT_CPU_0, 7, opt);
		g_sp_set(0, CA_PORT_PON_7, CA_PKT_TYPE_OMCI, 1, CA_PORT_CPU_0, 7, opt);
	}
	if (g_rx_reg)
		g_rx_reg(0, CA_PKT_TYPE_OMCI, saturn_rx_cb, 0, NULL, 0);
	if (g_port_en_set)
		g_port_en_set(0, CA_PORT_GPON_7, 1);
	if (g_laser_mode_set)
		g_laser_mode_set(0, 7, 0);
	if (g_laser_tx_set)
		g_laser_tx_set(0, 1);

	return sv[0];
}

int pon_hal_omci_recv(int fd, bool is_packet_sock, u8 *out, u32 cap, u32 *out_len)
{
	(void)is_packet_sock;
	ssize_t n = g_sat_native ? read(fd, out, cap) : recv(fd, out, cap, MSG_DONTWAIT);
	if (n < 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			return 0;
		return -errno;
	}
	if (n < 8)
		return 0;
	/* omcid expects baseline without 4B trailer (44B) or full frame; keep wire length */
	*out_len = (u32)n;
	return 1;
}

int pon_hal_omci_ik_set_msk(const u8 msk[16])
{
	static const char hex[] = "0123456789abcdef";
	char buf[33];
	int rc;

	if (!saturn_is_active())
		return -ENODEV;
	if (!g_sat_native || g_sat_pon_mode < 4)
		return 0;

	if (msk) {
		for (u32 i = 0; i < 16u; i++) {
			buf[i * 2u] = hex[msk[i] >> 4];
			buf[i * 2u + 1u] = hex[msk[i] & 0x0fu];
		}
		buf[32] = '\0';
		rc = sat_write_sysfs(SATURN_PON_SYS "/omci_msk", buf);
		memset(buf, 0, sizeof buf);
	} else {
		rc = sat_write_sysfs(SATURN_PON_SYS "/omci_msk", "clear");
	}
	return rc;
}

int pon_hal_omci_send(int fd, bool is_packet_sock, const u8 *msg, u32 len)
{
	(void)is_packet_sock;
	if (!msg || len < 8u || len > 1980u)
		return -EINVAL;
	if (!g_sat_native && !g_ca_tx)
		return -EINVAL;

	u8 wire[1984];
	u32 wire_len = len;
	memset(wire, 0, sizeof wire);
	memcpy(wire, msg, len);

	/* Ensure baseline trailer (0x0028 at +42) and MIC/CRC at end */
	if (wire[3] == 0x0au) {
		wire_len = 48u;
		set_be16(wire + 40, 0x0000u);
		set_be16(wire + 42, 0x0028u);
		if (!g_sat_native && g_sat_pon_mode >= 4 && g_omci_mic &&
		    g_omci_mic(0, 2, wire, 44u, 4, wire + 44u) == 0) {
			/* hardware AES-CMAC MIC written */
		} else {
			set_be32(wire + 44u, crc32_ieee(0u, wire, 44u));
		}
	} else if (wire[3] == 0x0bu) {
		u32 clen = get_be16(wire + 8);
		u32 body_end = 10u + clen;
		if (body_end + 4u <= sizeof wire) {
			wire_len = body_end + 4u;
			if (!g_sat_native && g_sat_pon_mode >= 4 && g_omci_mic &&
			    g_omci_mic(0, 2, wire, body_end, 4, wire + body_end) == 0) {
				/* hardware AES-CMAC MIC written */
			} else {
				set_be32(wire + body_end, crc32_ieee(0u, wire, body_end));
			}
		}
	}

	if (g_sat_native) {
		if (fd < 0)
			return -EBADF;
		ssize_t n = write(fd, wire, wire_len);
		return (n == (ssize_t)wire_len) ? 0 : -EIO;
	}

	uint32_t omci_pid = 0;
	if (g_omci_pid_get)
		g_omci_pid_get(0, 7, &omci_pid);

	struct sat_pkt_block blk;
	memset(&blk, 0, sizeof blk);
	blk.data = wire;
	blk.len = wire_len;

	uint8_t pkt[136];
	memset(pkt, 0, sizeof pkt);
	*(void **)(pkt + 0)     = &blk;
	*(uint32_t *)(pkt + 4)  = 1;
	*(uint16_t *)(pkt + 8)  = 0;
	*(uint32_t *)(pkt + 12) = CA_PORT_CPU_0;
	*(uint32_t *)(pkt + 20) = CA_PORT_PON_7;
	*(uint32_t *)(pkt + 24) = omci_pid;
	*(uint16_t *)(pkt + 28) = (uint16_t)wire_len;
	*(uint8_t  *)(pkt + 30) = 7;
	*(uint32_t *)(pkt + 68) = CA_PKT_TYPE_OMCI;
	*(uint32_t *)(pkt + 72) = CA_TX_BYPASS_FWD;

	uint32_t rc = g_ca_tx(0, pkt);
	return (rc == 0) ? 0 : -EIO;
}

static inline u32 sat_get_u32(const u8 *p)
{
	u32 v;
	memcpy(&v, p, sizeof v);
	return v;
}

static inline void sat_set_u32(u8 *p, u32 v)
{
	memcpy(p, &v, sizeof v);
}

static inline u16 sat_get_u16(const u8 *p)
{
	u16 v;
	memcpy(&v, p, sizeof v);
	return v;
}

static inline void sat_set_u16(u8 *p, u16 v)
{
	memcpy(p, &v, sizeof v);
}

static int saturn_i2c_read_a2(uint8_t a2[16])
{
	static uint8_t cached_a2[16];
	static struct timespec cached_ts;
	static bool have_cache;
	struct timespec now;

	if (have_cache && clock_gettime(CLOCK_MONOTONIC, &now) == 0) {
		long long dt_ms = (long long)(now.tv_sec - cached_ts.tv_sec) * 1000LL +
				  (long long)(now.tv_nsec - cached_ts.tv_nsec) / 1000000LL;
		if (dt_ms >= 0 && dt_ms < 250) {
			memcpy(a2, cached_a2, 16);
			return 0;
		}
	}

	int fd = open("/dev/i2c-0", O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	/* Other readers also access A2. Never split the offset and read. */
	uint8_t reg = 0x60;
	int rc = -EIO;
	for (int attempt = 0; attempt < 3; attempt++) {
		struct i2c_msg msgs[] = {
			{ .addr = 0x51, .len = 1, .buf = &reg },
			{ .addr = 0x51, .flags = I2C_M_RD, .len = 16, .buf = a2 },
		};
		struct i2c_rdwr_ioctl_data xfer = { .msgs = msgs, .nmsgs = 2 };
		int r = ioctl(fd, I2C_RDWR, &xfer);
		if (r == 2) {
			rc = 0;
			break;
		}
		rc = r < 0 ? -errno : -EIO;
		usleep(5000);
	}
	close(fd);
	if (rc != 0)
		return rc;
	memcpy(cached_a2, a2, 16);
	(void)clock_gettime(CLOCK_MONOTONIC, &cached_ts);
	have_cache = true;
	return 0;
}

int pon_hal_sfp_eeprom_read(int minor, u32 off, u8 *buf, u32 len)
{
	if (!buf || (minor != 0 && minor != 1))
		return -EINVAL;
	if (len == 0u)
		return 0;
	if (off >= 256u) {
		memset(buf, 0, len);
		return 0;
	}

	uint16_t addr = (minor == 0) ? 0x50u : 0x51u;
	u32 rlen = (off + len > 256u) ? (256u - off) : len;
	int fd = open("/dev/i2c-0", O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;

	u32 pos = 0;
	while (pos < rlen) {
		u32 chunk = rlen - pos;
		if (chunk > 32u)
			chunk = 32u;
		uint8_t reg = (uint8_t)(off + pos);
		int rc = -EIO;
		for (int attempt = 0; attempt < 3; attempt++) {
			struct i2c_msg msgs[] = {
				{ .addr = addr, .len = 1, .buf = &reg },
				{ .addr = addr, .flags = I2C_M_RD, .len = (uint16_t)chunk, .buf = buf + pos },
			};
			struct i2c_rdwr_ioctl_data xfer = { .msgs = msgs, .nmsgs = 2 };
			int r = ioctl(fd, I2C_RDWR, &xfer);
			if (r == 2) {
				rc = 0;
				break;
			}
			rc = (r < 0) ? -errno : -EIO;
			usleep(10000);
		}
		if (rc != 0) {
			close(fd);
			return rc;
		}
		pos += chunk;
	}

	close(fd);
	if (rlen < len)
		memset(buf + rlen, 0, len - rlen);
	return 0;
}

int pon_hal_sfp_a0_write(const u8 *want, const u8 *cur, u32 len)
{
	if (!want || len == 0u || len > 96u)
		return -EINVAL;

	int fd = open("/dev/i2c-0", O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;

	int written = 0;
	for (u32 i = 0; i < len; i++) {
		if (cur && want[i] == cur[i])
			continue;
		uint8_t pair[2] = { (uint8_t)i, want[i] };
		int rc = -EIO;
		for (int attempt = 0; attempt < 3; attempt++) {
			struct i2c_msg msg = {
				.addr = 0x50u,
				.flags = 0,
				.len = 2,
				.buf = pair,
			};
			struct i2c_rdwr_ioctl_data xfer = { .msgs = &msg, .nmsgs = 1 };
			int r = ioctl(fd, I2C_RDWR, &xfer);
			if (r == 1) {
				rc = 0;
				break;
			}
			rc = (r < 0) ? -errno : -EIO;
			usleep(10000);
		}
		if (rc != 0) {
			close(fd);
			return rc;
		}
		/* MACOM M02180 internal EEPROM byte write cycle (~4 ms in stock Bosacali). */
		usleep(5000);
		written++;
	}
	close(fd);

	if (written > 0) {
		u8 verify[96];
		usleep(5000);
		int vr = pon_hal_sfp_eeprom_read(0, 0, verify, len);
		if (vr != 0)
			return vr;
		if (memcmp(verify, want, len) != 0)
			return -EIO;
	}
	return written;
}

static u32 saturn_ploam_state(void)
{
	(void)saturn_is_active();
	if (g_sat_native) {
		char buf[256];
		if (sat_read_sysfs(SATURN_PON_SYS "/onu_state", buf, sizeof buf) == 0) {
			char *lp = strchr(buf, '(');
			unsigned int st = 0;
			if (lp && sscanf(lp + 1, "%u", &st) == 1) {
				if (st == 4u || st == 5u)
					return 5u; /* O5 Operation */
				if (st == 3u)
					return 4u; /* O4 Ranging */
				if (st == 2u)
					return 3u; /* O3 Serial Number */
				if (st == 6u)
					return 6u;
				if (st == 7u)
					return 7u;
			}
		}
		return 1u;
	}
	uint32_t st = 0;
	if (g_onu_state_get && g_onu_state_get(0, 7, &st) == 0) {
		if (st == 4u || st == 5u)
			return 5u; /* O5 Operation */
		if (st == 3u)
			return 4u; /* O4 Ranging */
		if (st == 2u)
			return 3u; /* O3 Serial Number */
		if (st == 6u)
			return 6u;
		if (st == 7u)
			return 7u;
	}
	return 1u; /* O1 Initial */
}

int pon_hal_ploam_state_get(u32 *curr, u32 *prev, u32 *elapsed_ms)
{
	static bool have;
	static u32 cur_st, prev_st;
	static u64 since_ms;
	struct timespec ts;
	u64 now_ms = 0;

	u32 st = saturn_ploam_state();
	if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
		now_ms = (u64)ts.tv_sec * 1000ull + (u64)(ts.tv_nsec / 1000000L);
	if (!have) {
		have = true;
		cur_st = st;
		prev_st = 0u;
		since_ms = now_ms;
	} else if (st != cur_st) {
		prev_st = cur_st;
		cur_st = st;
		since_ms = now_ms;
	}
	if (curr)
		*curr = cur_st;
	if (prev)
		*prev = prev_st;
	if (elapsed_ms)
		*elapsed_ms = (u32)(now_ms >= since_ms ? (now_ms - since_ms) : 0ull);
	return 0;
}

static int saturn_gtc_status_get(u32 *onu_id, u32 *eqd, bool *ds_fec, bool *us_fec)
{
	char buf[256];
	unsigned int oid = 0xffffu, eq = 0xffffffu;

	if (onu_id) *onu_id = 0u;
	if (eqd) *eqd = 0u;
	if (ds_fec) *ds_fec = false;
	if (us_fec) *us_fec = false;

	if (sat_read_sysfs(SATURN_PON_SYS "/onu_state", buf, sizeof buf) != 0)
		return -EIO;
	const char *p = strstr(buf, "onu_id=");
	if (p && sscanf(p + 7, "%u", &oid) == 1 && oid != 0xffffu && oid != 65535u) {
		if (onu_id) *onu_id = oid;
	}
	p = strstr(buf, "eqd=");
	if (p && sscanf(p + 4, "%u", &eq) == 1 && eq != 0xffffffu && eq != 16777215u) {
		if (eqd) *eqd = eq;
	}
	return 0;
}

static int saturn_ddm_read_raw(u8 a2[16], bool *psds_rx_los, bool *laser_en)
{
	char buf[256];

	if (psds_rx_los) *psds_rx_los = false;
	if (laser_en) *laser_en = true;
	if (sat_read_sysfs(SATURN_PON_SYS "/psds_status", buf, sizeof buf) == 0) {
		const char *p = strstr(buf, "rx_los=");
		if (p && psds_rx_los)
			*psds_rx_los = (p[7] != '0');
	}
	if (sat_read_sysfs(SATURN_PON_SYS "/laser_enable", buf, sizeof buf) == 0) {
		if (laser_en)
			*laser_en = (atoi(buf) != 0);
	}
	return saturn_i2c_read_a2(a2);
}

int pon_hal_tx_disable_write(bool dis)
{
	return sat_write_sysfs(SATURN_PON_SYS "/laser_enable", dis ? "0" : "1");
}

int pon_hal_lan_status(bool *up, u32 *speed_mbps)
{
	char buf[64];
	bool link = false;
	u32 sp = 0u;

	if (sat_read_sysfs("/sys/class/net/eth0/carrier", buf, sizeof buf) == 0)
		link = (atoi(buf) != 0);
	else if (sat_read_sysfs("/sys/class/net/eth0/operstate", buf, sizeof buf) == 0)
		link = (strncmp(buf, "up", 2) == 0 || strncmp(buf, "unknown", 7) == 0);

	if (link) {
		if (sat_read_sysfs("/sys/class/net/eth0/speed", buf, sizeof buf) == 0) {
			long v = strtol(buf, NULL, 10);
			if (v > 0)
				sp = (u32)v;
		}
		if (sp == 0u)
			sp = 10000u;
	}
	if (up) *up = link;
	if (speed_mbps) *speed_mbps = sp;
	return 0;
}

/* Native slot 0 is DS OMCI; slots 6 & 7 are PUC US OMCI / HP-OMCI. */
static int saturn_gem_limit(void)
{
	return g_sat_native ? g_native_gem_slots : 256;
}

static int saturn_gem_alloc_slot(u32 gid)
{
	for (int i = 1; i < saturn_gem_limit(); i++) {
		if (g_sat_native && (i == 6 || i == 7))
			continue;
		if (g_sat_gems[i].used && g_sat_gems[i].gem_id == gid)
			return i;
	}
	for (int i = 1; i < saturn_gem_limit(); i++) {
		if (g_sat_native && (i == 6 || i == 7))
			continue;
		if (!g_sat_gems[i].used)
			return i;
	}
	return -1;
}

int pon_hal_omcid_ioctl(bool is_optic, u32 cmd, void *data, u32 size)
{
	u8 *b = (u8 *)data;
	saturn_sdk_init();

	if (is_optic) {
		int rc = pon_hal_typed_ioctl(true, cmd, data, size);
		if (rc == -ENOTTY)
			return 0;
		if (rc < 0 && cmd != 0x2000cf06u && cmd != 0x2000cf07u) {
			if (b && size)
				memset(b, 0, size);
			return 0;
		}
		return rc;
	}

	switch (cmd) {
	case GPON_FIO_PLOAM_STATE_GET: /* 0x400c0604 (12 B) */
		if (b && size >= 12u) {
			u32 cur = saturn_ploam_state();
			memset(b, 0, size);
			sat_set_u32(b + 0, cur);
			sat_set_u32(b + 4, cur);
		}
		return 0;

	case GPON_FIO_ONU_VERSION_GET: /* 0x41e00104 (480 B) */
		if (b && size >= 480u) {
			char model[80] = "CA8271S";
			if (sat_read_sysfs("/tmp/sysinfo/model", model, sizeof(model)) != 0 || !model[0])
				snprintf(model, sizeof(model), "CA8271S");
			memset(b, 0, size);
			snprintf((char *)b + 0,   80, "Saturn-CA8271S");
			snprintf((char *)b + 80,  80, g_sat_native ? "6.18-saturn" : "4.14.172-saturn");
			snprintf((char *)b + 320, 80, "CA8271S");
			snprintf((char *)b + 400, 80, "%.79s", model);
		}
		return 0;

	case 0x400c0111u: /* OMCID_IOC_ONU_PORTMAP_GET (12 B) */
		if (b && size >= 2u) {
			memset(b, 0, size);
			b[0] = 1u; /* 1 physical UNI port (SFP+ Port 6) */
			b[1] = 0u;
		}
		return 0;

	case 0x401c0461u: /* OMCID_IOC_GPE_CAPABILITY_GET (28 B) */
		if (b && size >= 28u) {
			memset(b, 0, size);
			sat_set_u32(b + 0, saturn_gem_limit());  /* max_gem_port */
			sat_set_u32(b + 4, g_sat_native ? 15u : 32u); /* PUC data T-CONTs */
			sat_set_u32(b + 8, 1u);    /* max_eth_uni */
			sat_set_u32(b + 16, 64u);  /* max_queue */
			sat_set_u32(b + 20, 2048u);
			sat_set_u32(b + 24, 4u);
		}
		return 0;

	case 0x40080314u: /* OMCID_IOC_GTC_SERIAL_NUMBER_GET (8 B) */
		if (b && size >= 8u)
			memcpy(b, g_sat_sn, 8u);
		return 0;

	case 0x400a0316u: /* OMCID_IOC_GTC_PW_GET (10 B) */
		if (b && size >= 10u)
			memcpy(b, g_sat_pw, 10u);
		return 0;

	case 0x40040108u: /* OMCID_IOC_ONU_LINE_ENABLE_GET (4 B) */
		if (b && size >= 4u)
			sat_set_u32(b, g_sat_line_en ? 1u : 0u);
		return 0;

	case 0x80040107u: /* OMCID_IOC_ONU_LINE_ENABLE_SET (4 B) */
		if (b && size >= 4u) {
			g_sat_line_en = (sat_get_u32(b) != 0u);
			if (g_sat_native)
				(void)sat_write_sysfs(SATURN_PON_SYS "/laser_enable", g_sat_line_en ? "1" : "0");
			else if (g_port_en_set)
				g_port_en_set(0, CA_PORT_GPON_7, g_sat_line_en ? 1 : 0);
		}
		return 0;

	case 0x80080313u: /* FIO_GTC_SERIAL_NUMBER_SET (8 B) */
		if (b && size >= 8u) {
			memcpy(g_sat_sn, b, 8u);
			if (g_sat_native) {
				char sn_buf[32];
				snprintf(sn_buf, sizeof sn_buf, "%c%c%c%c%02X%02X%02X%02X",
					 g_sat_sn[0], g_sat_sn[1], g_sat_sn[2], g_sat_sn[3],
					 g_sat_sn[4], g_sat_sn[5], g_sat_sn[6], g_sat_sn[7]);
				(void)sat_write_sysfs(SATURN_PON_SYS "/serial", sn_buf);
			}
		}
		return 0;

	case 0x800a0315u:
	case 0x80240315u: /* FIO_GTC_PASSWORD_SET */
		if (b && size >= 10u) {
			u32 n = size < sizeof g_sat_pw ? size : (u32)sizeof g_sat_pw;
			memcpy(g_sat_pw, b, n);
			if (g_sat_native) {
				char hex_buf[80];
				size_t p = 0;
				for (u32 i = 0; i < n && p + 2 < sizeof hex_buf; i++)
					p += (size_t)snprintf(hex_buf + p, sizeof hex_buf - p, "%02x", g_sat_pw[i]);
				(void)sat_write_sysfs(SATURN_PON_SYS "/reg_id", hex_buf);
			}
		}
		return 0;

	case 0x402c0304u: /* OMCID_IOC_GTC_STATUS_GET (44 B) */
		if (b && size >= 4u) {
			memset(b, 0, size);
			sat_set_u32(b + 0, saturn_ploam_state());
		}
		return 0;

	case 0xc0340704u: /* OMCID_IOC_LAN_PORT_CFG_GET */
	case 0xc010070au: { /* FIO_LAN_PORT_STATUS_GET */
		uint32_t link = 0;
		uint32_t speed_mbps = 10000u;
		if (g_sat_native) {
			char sbuf[32];
			if (sat_read_sysfs("/sys/class/net/eth0/carrier", sbuf, sizeof sbuf) == 0)
				link = (atoi(sbuf) != 0) ? 1u : 0u;
			if (sat_read_sysfs("/sys/class/net/eth0/speed", sbuf, sizeof sbuf) == 0) {
				int spd = atoi(sbuf);
				if (spd > 0)
					speed_mbps = (uint32_t)spd;
			}
		} else if (g_eth_link_get) {
			g_eth_link_get(0, CA_PORT_ETH_6, &link);
		}
		if (b && size >= 16u) {
			memset(b, 0, size);
			sat_set_u32(b + 4, 1u);
			sat_set_u32(b + 8, link ? 1u : 0u);
			sat_set_u32(b + 12, link ? speed_mbps : 0u);
		}
		return 0;
	}

	case 0x8008041bu: { /* OMCID_IOC_GPE_TCONT_CREATE */
		if (b && size >= 8u) {
			u32 idx = sat_get_u32(b + 0);
			if (idx < 32u) {
				g_sat_tconts[idx].used = true;
				if (g_sat_tconts[idx].alloc_id == 0u)
					g_sat_tconts[idx].alloc_id = 0xffu;
				g_sat_tconts[idx].reg_ep = idx;
				g_sat_tconts[idx].pre_ep = 127u;
			}
		}
		return 0;
	}

	case 0x8010041cu: { /* OMCID_IOC_GPE_TCONT_SET */
		if (b && size >= 16u) {
			u32 idx = sat_get_u32(b + 0);
			u32 aid = sat_get_u32(b + 4);
			if (g_sat_native && idx >= 15u && aid && aid != 0xffu && aid < 0x4000u)
				return -ERANGE;
			if (idx < 32u) {
				g_sat_tconts[idx].used = true;
				g_sat_tconts[idx].alloc_id = aid;
				g_sat_tconts[idx].reg_ep = sat_get_u32(b + 8);
				g_sat_tconts[idx].pre_ep = sat_get_u32(b + 12);
				if (g_sat_native && g_sat_tconts[idx].hw_set &&
				    (!aid || aid == 0xffu || aid >= 0x4000u)) {
					char del[32];
					snprintf(del, sizeof del, "del %u", idx + 1u);
					int rc = sat_write_sysfs(SATURN_PON_SYS "/tcont", del);
					if (rc) return rc;
					g_sat_tconts[idx].hw_set = false;
				}
				if (g_sat_native && aid > 0u && aid != 0xffu && aid < 0x4000u) {
					u32 hw_tcont = idx + 1u;
					char cmd_buf[64];
					snprintf(cmd_buf, sizeof cmd_buf, "add %u %u 0", hw_tcont, aid);
					int rc = sat_write_sysfs(SATURN_PON_SYS "/tcont", cmd_buf);
					g_sat_tconts[idx].hw_set = (rc == 0);
					sat_dp_log("native tcont_set idx=%u hw_tcont=%u alloc_id=%u rc=%d", idx, hw_tcont, aid, rc);
					if (rc) return rc;
				} else if (g_tcont_set && aid > 0u && aid != 0xffu && aid < 0x4000u) {
					uint32_t sched[12];
					u32 hw_tcont = idx + 1u; /* T-CONT 0 is reserved for OMCC on Saturn */
					memset(sched, 0, sizeof sched);
					sched[0] = 0; /* CA_QUEUE_SCHEDULE_MODE_SP */
					sched[1] = 8; /* sp_queue_num == queue_num_per_tcont */
					uint32_t rc = g_tcont_set(0, CA_PORT_GPON_7, aid, hw_tcont, 1, sched);
					g_sat_tconts[idx].hw_set = (rc == 0);
					sat_dp_log("tcont_set idx=%u hw_tcont=%u alloc_id=%u rc=%u", idx, hw_tcont, aid, rc);
					if (rc == 0 && g_us_q_set) {
						u32 qbase = (hw_tcont - 1u) * 8u;
						for (u8 q = 0; q < 8u; q++) {
							uint32_t qrc = g_us_q_set(0, 0, qbase + q, 1, hw_tcont, 0xffffu, 0u, q);
							if (q == 0 || qrc != 0)
								sat_dp_log("us_q_set q=%u tcont=%u prio=%u rc=%u",
									   qbase + q, hw_tcont, q, qrc);
						}
					}
				}
			}
		}
		return 0;
	}

	case 0xc010041du: { /* OMCID_IOC_GPE_TCONT_GET */
		if (b && size >= 16u) {
			u32 idx = sat_get_u32(b + 0);
			if (idx < 32u) {
				sat_set_u32(b + 4, g_sat_tconts[idx].used ? g_sat_tconts[idx].alloc_id : 0xffu);
				sat_set_u32(b + 8, g_sat_tconts[idx].used ? g_sat_tconts[idx].reg_ep : idx);
				sat_set_u32(b + 12, g_sat_tconts[idx].used ? g_sat_tconts[idx].pre_ep : 127u);
				return 0;
			}
		}
		return -EINVAL;
	}

	case 0x8004041eu: { /* OMCID_IOC_GPE_TCONT_DELETE */
		if (b && size >= 4u) {
			u32 idx = sat_get_u32(b + 0);
			if (idx < 32u) {
				if (g_sat_native && g_sat_tconts[idx].hw_set) {
					char cmd_buf[32];
					snprintf(cmd_buf, sizeof cmd_buf, "del %u", idx + 1u);
					(void)sat_write_sysfs(SATURN_PON_SYS "/tcont", cmd_buf);
				}
				memset(&g_sat_tconts[idx], 0, sizeof g_sat_tconts[idx]);
				g_sat_tconts[idx].alloc_id = 0xffu;
			}
		}
		return 0;
	}

	case 0xc01c0404u: /* OMCID_IOC_GPE_GEM_PORT_ADD */
	case 0x801c045cu: { /* OMCID_IOC_GPE_GEM_PORT_SET */
		if (b && size >= 28u) {
			u32 gid = sat_get_u32(b + 0);
			u32 is_omci = sat_get_u32(b + 8);
			u32 is_mc = sat_get_u32(b + 12);
			u32 dir = sat_get_u32(b + 16);
			u32 en = sat_get_u32(b + 20);
			u32 enc = sat_get_u32(b + 24);
			if (is_omci || gid == 0u) {
				sat_set_u32(b + 4, 0u);
				return 0;
			}
			int slot = saturn_gem_alloc_slot(gid);
			if (slot < 0)
				return -ENOSPC;
			if (slot > 0) {
				g_sat_gems[slot].used = true;
				g_sat_gems[slot].gem_id = gid;
				g_sat_gems[slot].is_omci = is_omci;
				g_sat_gems[slot].is_mc = is_mc;
				g_sat_gems[slot].dir = dir ? dir : 3u;
				g_sat_gems[slot].enable = en;
				g_sat_gems[slot].enc = enc & 0x3u;
				sat_set_u32(b + 4, (u32)slot);
			}
		}
		return 0;
	}

	case 0xc01c0406u: { /* OMCID_IOC_GPE_GEM_PORT_GET */
		if (b && size >= 28u) {
			u32 gid = sat_get_u32(b + 0);
			for (int i = 1; i < saturn_gem_limit(); i++) {
				if (g_sat_gems[i].used && g_sat_gems[i].gem_id == gid) {
					sat_set_u32(b + 4, (u32)i);
					sat_set_u32(b + 8, g_sat_gems[i].is_omci);
					sat_set_u32(b + 12, g_sat_gems[i].is_mc);
					sat_set_u32(b + 16, g_sat_gems[i].dir);
					sat_set_u32(b + 20, g_sat_gems[i].enable);
					sat_set_u32(b + 24, g_sat_gems[i].enc);
					return 0;
				}
			}
		}
		return -ENOENT;
	}

	case 0x80040405u: { /* OMCID_IOC_GPE_GEM_PORT_DELETE */
		if (b && size >= 4u) {
			u32 gid = sat_get_u32(b + 0);
			for (int i = 1; i < saturn_gem_limit(); i++) {
				if (g_sat_gems[i].used && g_sat_gems[i].gem_id == gid) {
					if (g_sat_native && g_sat_gems[i].hw_added) {
						char cmd_buf[32];
						snprintf(cmd_buf, sizeof cmd_buf, "del %d", i);
						(void)sat_write_sysfs(SATURN_PON_SYS "/gem", cmd_buf);
					}
					memset(&g_sat_gems[i], 0, sizeof g_sat_gems[i]);
					break;
				}
			}
		}
		return 0;
	}

	case 0xc118055bu: { /* OMCID_IOC_GPE_TAGGING_FILTER_CREATE */
		if (b && size >= 4u) {
			for (u32 k = 0; k < 128u; k++) {
				if (!g_sat_tf_used[k]) {
					g_sat_tf_used[k] = true;
					sat_set_u32(b + 0, k);
					return 0;
				}
			}
			return -ENOSPC;
		}
		return 0;
	}

	case 0x8004055cu: /* OMCID_IOC_GPE_TAGGING_FILTER_DELETE */
		if (b && size >= 4u) {
			u32 idx = sat_get_u32(b + 0);
			if (idx < 128u) g_sat_tf_used[idx] = false;
		}
		return 0;

	case 0xc4140508u: /* OMCID_IOC_GPE_EXT_VLAN_GET */
		if (b && size >= 16u) {
			u32 idx = sat_get_u32(b + 0);
			memset(b, 0, size);
			sat_set_u32(b + 0, idx);
			if (idx < 128u && g_sat_ev_valid[idx]) {
				sat_set_u32(b + 12, 0x80000000u | (((idx << 6) & 0x3fffu) << 16));
				if (size >= 1042u)
					sat_set_u16(b + 1040, g_sat_ev_nrules[idx]);
			}
		}
		return 0;

	case 0x84120509u: /* OMCID_IOC_GPE_EXT_VLAN_SET */
		if (b && size >= 16u) {
			u32 idx = sat_get_u32(b + 0);
			if (idx < 128u) {
				bool valid = ((sat_get_u32(b + 12) & 0x80000000u) != 0u);
				g_sat_ev_valid[idx] = valid;
				g_sat_ev_nrules[idx] = (valid && size >= 1042u) ? (u16)sat_get_u16(b + 1040) : 0u;
			}
		}
		return 0;

	case 0x40040410u: /* OMCID_IOC_GPE_METER_CREATE */
		if (b && size >= 4u) {
			for (u32 k = 0; k < 128u; k++) {
				if (!g_sat_meter_used[k]) {
					g_sat_meter_used[k] = true;
					sat_set_u32(b + 0, k);
					return 0;
				}
			}
			return -ENOSPC;
		}
		return 0;

	case 0x80040411u: /* OMCID_IOC_GPE_METER_DELETE */
		if (b && size >= 4u) {
			u32 idx = sat_get_u32(b + 0);
			if (idx < 128u) g_sat_meter_used[idx] = false;
		}
		return 0;

	default:
		if (b && size && ((cmd >> 29) == 2u))
			memset(b, 0, size);
		return 0;
	}
}

/* Never guess between multiple active upstream grants. Multicast is RX-only. */
static u32 saturn_find_active_tcont(u16 alloc_id, bool mc)
{
	u32 found = 0;
	if (mc)
		return 1;
	for (u32 i = 0; i < (g_sat_native ? 15u : 32u); i++) {
		const struct sat_tcont_ent *tc = &g_sat_tconts[i];
		if (!tc->used || !tc->hw_set || !tc->alloc_id ||
		    tc->alloc_id == 0xffu || tc->alloc_id >= 0x4000u)
			continue;
		if (alloc_id && tc->alloc_id != alloc_id)
			continue;
		if (found)
			return 0;
		found = i + 1u;
	}
	return found;
}

static int saturn_ensure_gem_hw(u16 gem_id, u16 alloc_id, bool is_mc, u16 *out_gem_index)
{
	if ((!g_sat_native && !g_gem_add) || gem_id == 0u)
		return -EINVAL;
	int slot = saturn_gem_alloc_slot(gem_id);
	if (slot <= 0)
		return -ENOSPC;
	u32 tcont_id = saturn_find_active_tcont(alloc_id, is_mc);
	if (!tcont_id) {
		sat_dp_log("no unique T-CONT gem=%u alloc=%u", gem_id, alloc_id);
		return -ENOENT;
	}
	if (g_sat_gems[slot].hw_added && g_sat_gems[slot].tcont_id == tcont_id) {
		*out_gem_index = g_sat_gems[slot].hw_gem_index;
		return 0;
	}

	if (g_sat_native) {
		char cmd_buf[64];
		snprintf(cmd_buf, sizeof cmd_buf, "add %d %u %u %u %u",
			 slot, (unsigned)gem_id, tcont_id, is_mc ? 1u : 0u,
			 g_sat_gems[slot].enc ? 1u : 0u);
		int rc = sat_write_sysfs(SATURN_PON_SYS "/gem", cmd_buf);
		sat_dp_log("native gem_add slot=%d gem_id=%u tcont=%u mc=%d rc=%d",
			   slot, (unsigned)gem_id, tcont_id, is_mc ? 1 : 0, rc);
		if (rc != 0)
			return rc;
		(void)sat_write_sysfs(SATURN_PON_SYS "/bridge_enable", "1");
		g_sat_gems[slot].used = true;
		g_sat_gems[slot].hw_added = true;
		g_sat_gems[slot].gem_id = gem_id;
		g_sat_gems[slot].tcont_id = tcont_id;
		g_sat_gems[slot].hw_gem_index = (u16)slot;
		*out_gem_index = (u16)slot;
		return 0;
	}
	u32 dir = is_mc ? 1u : 2u; /* 0=UP, 1=DN, 2=BI */
	u8 gem[80];
	memset(gem, 0, sizeof gem);
	sat_set_u32(gem + 4, (u32)gem_id);    /* gem_port_id */
	sat_set_u32(gem + 8, tcont_id);       /* tcont_id */
	sat_set_u32(gem + 12, dir);           /* direction */
	sat_set_u32(gem + 16, 0u);            /* up_queue */
	sat_set_u32(gem + 44, 0u);            /* dn_queue */

	uint32_t rc = g_gem_add(0, CA_PORT_GPON_7, gem);
	u16 gidx = sat_get_u16(gem + 0);
	sat_dp_log("gem_port_add gem_id=%u tcont=%u dir=%u rc=%u -> gem_index=0x%04x",
		   gem_id, tcont_id, dir, rc, gidx);
	if (rc != 0)
		return -EIO;

	g_sat_gems[slot].used = true;
	g_sat_gems[slot].hw_added = true;
	g_sat_gems[slot].gem_id = gem_id;
	g_sat_gems[slot].tcont_id = tcont_id;
	g_sat_gems[slot].hw_gem_index = gidx;
	*out_gem_index = gidx;
	return 0;
}

static void saturn_add_cls_pair(u16 gem_index, s32 router_vid, s32 olt_vid)
{
	if (!g_cls_add)
		return;
	if (router_vid < 1 || router_vid > 4094 || olt_vid < 1 || olt_vid > 4094)
		return;

	/* 1. Upstream: SFP+ Port 6 (router_vid) -> PON Port 7 (gem_index, olt_vid) */
	{
		u8 key[512], mask[256], act[256];
		uint32_t idx = 0;
		memset(key, 0, sizeof key);
		memset(mask, 0, sizeof mask);
		memset(act, 0, sizeof act);

		sat_set_u32(key + 4, CA_PORT_ETH_6);          /* src_port = Port 6 */
		sat_set_u16(key + 24 + 32 + 4, (u16)router_vid); /* l2.vlan_otag.min.vid */
		sat_set_u16(key + 24 + 38 + 4, (u16)router_vid); /* l2.vlan_otag.max.vid */
		key[24 + 60] = 1u;                            /* l2.vlan_count = 1 */

		sat_set_u16(mask + 0, (1u << 1) | (1u << 6)); /* src_port | l2 */
		sat_set_u16(mask + 4, (1u << 4) | (1u << 6)); /* l2_mask: vlan_otag | vlan_count */
		mask[4 + 4] = (1u << 1);                      /* vlan_otag_mask: vid */

		sat_set_u32(act + 0, 3u);                     /* CA_CLASSIFIER_FORWARD_PORT */
		sat_set_u32(act + 4 + 12, CA_PORT_GPON_7);    /* dest.port = PON Port 7 */
		sat_set_u16(act + 28 + 0, gem_index);         /* options.action_handle.gem_index */
		u32 opt_mask = (1u << 0);                     /* action_handle */
		if (router_vid != olt_vid) {
			sat_set_u16(act + 28 + 44, (u16)olt_vid);
			sat_set_u32(act + 28 + 48, 3u);       /* SWAP */
			opt_mask |= (1u << 14);               /* outer_vlan_act */
		}
		sat_set_u32(act + 28 + 72, opt_mask);

		uint32_t rc = g_cls_add(0, 2, key, mask, act, &idx);
		sat_dp_log("cls_add US rvid=%d -> gem_idx=0x%04x ovid=%d rc=%u idx=%u",
			   router_vid, gem_index, olt_vid, rc, idx);
		if (rc == 0 && g_sat_cls_cnt < 64u)
			g_sat_cls_ids[g_sat_cls_cnt++] = idx;
	}

	/* 2. Downstream Ingress: PON Port 7 (gem_index, olt_vid) -> SFP+ Port 6 */
	{
		u8 key[512], mask[256], act[256];
		uint32_t idx = 0;
		memset(key, 0, sizeof key);
		memset(mask, 0, sizeof mask);
		memset(act, 0, sizeof act);

		sat_set_u32(key + 4, CA_PORT_GPON_7);         /* src_port = PON Port 7 */
		sat_set_u16(key + 12, gem_index);             /* key_handle.gem_index */
		sat_set_u32(key + 16, 1u);                    /* CA_CLASSIFIER_HANDLE_TYPE_GEM_INDEX */
		sat_set_u16(key + 24 + 32 + 4, (u16)olt_vid); /* l2.vlan_otag.min.vid */
		sat_set_u16(key + 24 + 38 + 4, (u16)olt_vid); /* l2.vlan_otag.max.vid */
		key[24 + 60] = 1u;                            /* l2.vlan_count = 1 */

		sat_set_u16(mask + 0, (1u << 1) | (1u << 3) | (1u << 6)); /* src_port | key_handle | l2 */
		sat_set_u16(mask + 4, (1u << 4) | (1u << 6)); /* l2_mask: vlan_otag | vlan_count */
		mask[4 + 4] = (1u << 1);                      /* vlan_otag_mask: vid */

		sat_set_u32(act + 0, 3u);                     /* CA_CLASSIFIER_FORWARD_PORT */
		sat_set_u32(act + 4 + 12, CA_PORT_ETH_6);     /* dest.port = SFP+ Port 6 */

		uint32_t rc = g_cls_add(0, 2, key, mask, act, &idx);
		sat_dp_log("cls_add DS gem_idx=0x%04x ovid=%d -> port6 rc=%u idx=%u",
			   gem_index, olt_vid, rc, idx);
		if (rc == 0 && g_sat_cls_cnt < 64u)
			g_sat_cls_ids[g_sat_cls_cnt++] = idx;
	}

	/* 3. Downstream Egress VLAN SWAP on SFP+ Port 6 (olt_vid -> router_vid) */
	if (router_vid != olt_vid) {
		u8 key[512], mask[256], act[256];
		uint32_t idx = 0;
		memset(key, 0, sizeof key);
		memset(mask, 0, sizeof mask);
		memset(act, 0, sizeof act);

		sat_set_u32(key + 8, CA_PORT_ETH_6);          /* dest_port = SFP+ Port 6 (Egress CLS) */
		sat_set_u16(key + 24 + 32 + 4, (u16)olt_vid); /* l2.vlan_otag.min.vid */
		sat_set_u16(key + 24 + 38 + 4, (u16)olt_vid); /* l2.vlan_otag.max.vid */
		key[24 + 60] = 1u;                            /* l2.vlan_count = 1 */

		sat_set_u16(mask + 0, (1u << 2) | (1u << 6)); /* dest_port | l2 */
		sat_set_u16(mask + 4, (1u << 4) | (1u << 6)); /* l2_mask: vlan_otag | vlan_count */
		mask[4 + 4] = (1u << 1);                      /* vlan_otag_mask: vid */

		sat_set_u32(act + 0, 1u);                     /* CA_CLASSIFIER_FORWARD_FE */
		sat_set_u16(act + 28 + 44, (u16)router_vid);  /* options.outer_vid = router_vid */
		sat_set_u32(act + 28 + 48, 3u);               /* options.outer_vlan_act = SWAP */
		sat_set_u32(act + 28 + 72, (1u << 14));       /* options.masks = outer_vlan_act */

		uint32_t rc = g_cls_add(0, 2, key, mask, act, &idx);
		sat_dp_log("cls_add DS_EGR port6 ovid=%d -> rvid=%d rc=%u idx=%u",
			   olt_vid, router_vid, rc, idx);
		if (rc == 0 && g_sat_cls_cnt < 64u)
			g_sat_cls_ids[g_sat_cls_cnt++] = idx;
	}
}

void pon_hal_svc_sync(const struct pon_hal_svc_rule *rules, u32 nrules)
{
	saturn_sdk_init();
	sat_dp_log("svc_sync nrules=%u native=%d", nrules, g_sat_native ? 1 : 0);

	if (g_sat_native) {
		if (sat_write_sysfs(SATURN_PON_SYS "/svc_rule", "begin") &&
		    sat_write_sysfs(SATURN_PON_SYS "/svc_rule", "clear"))
			return;
	} else if (g_cls_del) {
		for (u32 i = 0; i < g_sat_cls_cnt; i++)
			g_cls_del(0, g_sat_cls_ids[i]);
	}
	g_sat_cls_cnt = 0;

	for (u32 i = 0; i < nrules; i++) {
		const struct pon_hal_svc_rule *r = &rules[i];
		sat_dp_log("  rule[%u]: gem=%u rvid=%d ovid=%d mc=%d",
			   i, r->gem_id, r->router_vid, r->olt_vid, r->mc ? 1 : 0);
		if (r->gem_id == 0u)
			continue;
		if (r->mc && !g_sat_native)
			continue;

		u16 gem_idx = 0;
		if (saturn_ensure_gem_hw(r->gem_id, r->alloc_id, r->mc, &gem_idx) != 0)
			continue;

		if (g_sat_native) {
			int rvid = (r->router_vid == PON_HAL_SVC_VID_UNTAGGED) ? 0 : r->router_vid;
			if (rvid >= 0 && rvid <= 4094 &&
			    r->olt_vid >= 1 && r->olt_vid <= 4094) {
				u32 tcont_id = (gem_idx < 128u && g_sat_gems[gem_idx].used) ?
					       g_sat_gems[gem_idx].tcont_id : 1u;
				char cmd_buf[80];
				snprintf(cmd_buf, sizeof cmd_buf, "add %u %u %d %d %u",
					 (unsigned)gem_idx, (unsigned)tcont_id,
					 rvid, r->olt_vid, r->mc ? 1u : 0u);
				int rc = sat_write_sysfs(SATURN_PON_SYS "/svc_rule", cmd_buf);
				sat_dp_log("  native svc_rule '%s' rc=%d", cmd_buf, rc);
			}
			continue;
		}

		if (r->olt_vid >= 1 && r->olt_vid <= 4094) {
			uint32_t ports[2] = { CA_PORT_ETH_6, CA_PORT_GPON_7 };
			uint32_t dummy = 0;
			uint32_t rc1 = g_vlan_create ? g_vlan_create(0, (uint32_t)r->olt_vid) : 0;
			uint32_t rc2 = g_vlan_port_set ? g_vlan_port_set(0, (uint32_t)r->olt_vid, 2, ports, 0, &dummy) : 0;
			sat_dp_log("  vlan vid=%d create=%u port_set=%u", r->olt_vid, rc1, rc2);
		}
		if (r->router_vid >= 1 && r->router_vid <= 4094 && r->router_vid != r->olt_vid) {
			uint32_t ports[2] = { CA_PORT_ETH_6, CA_PORT_GPON_7 };
			uint32_t dummy = 0;
			if (g_vlan_create)
				g_vlan_create(0, (uint32_t)r->router_vid);
			if (g_vlan_port_set)
				g_vlan_port_set(0, (uint32_t)r->router_vid, 2, ports, 0, &dummy);
		}

		saturn_add_cls_pair(gem_idx, r->router_vid, r->olt_vid);
	}
	if (g_sat_native)
		(void)sat_write_sysfs(SATURN_PON_SYS "/svc_rule", "commit");
}

/* ---- Unified PON HAL entry points (Cortina Saturn backend) ---- */

enum pon_hal_soc pon_hal_soc(void)
{
	return saturn_is_active() ? PON_HAL_SOC_SATURN : PON_HAL_SOC_FALCON;
}

bool pon_hal_is_active(void)
{
	return saturn_is_active();
}

const char *pon_hal_lan_ifname(void)
{
	return "eth0";
}

const char *pon_hal_lct_ifname(void)
{
	return "eth0";
}

int pon_hal_fw_version_get(char *out, u32 cap)
{
	if (!out || !cap)
		return -EINVAL;
	snprintf(out, cap, "Saturn-CA8271S (%s)", g_sat_native ? "native-6.18" : "ca-sdk-4.14");
	return 0;
}

void pon_hal_version_fill(u8 *b, u32 len)
{
	if (!b || len < 400u)
		return;
	snprintf((char *)(b + 0), 80u, "Saturn-CA8271S (native-6.18)");
	snprintf((char *)(b + 80), 80u, "ca_saturn_pon (Linux 6.18)");
	snprintf((char *)(b + 160), 80u, "CA8271S Taroko V0.2");
	snprintf((char *)(b + 240), 80u, "Nokia XS-010S-Q SFP+");
	snprintf((char *)(b + 320), 80u, "ca_saturn_eth");
}

int pon_hal_gtc_status_get(struct pon_hal_gtc_status *st)
{
	if (!st)
		return -EINVAL;
	memset(st, 0, sizeof *st);
	return saturn_gtc_status_get(&st->onu_id, &st->eqd, &st->ds_fec, &st->us_fec);
}

int pon_hal_ddm_read(struct pon_hal_ddm *ddm)
{
	u8 a2[16];
	bool psds_los = false, laser_en = true;
	int rc;

	if (!ddm)
		return -EINVAL;
	rc = saturn_ddm_read_raw(a2, &psds_los, &laser_en);
	if (rc < 0)
		return rc;
	{
		u16 raw_rx = get_be16(a2 + 8);
		u8 sc = a2[14];
		bool tx_en = laser_en && !(sc & 0x80u);
		bool rx_los = psds_los || ((sc & 0x02u) != 0u) || raw_rx == 0u;
		pon_hal_ddm_fill_a2(a2, tx_en, rx_los, ddm);
	}
	return 0;
}

void pon_hal_at24_ensure_bound(void) {}
int pon_hal_mbox_send(u16 cmd, u8 rw, const void *in, u32 in_len, void *out, u32 out_cap)
{
	(void)cmd; (void)rw; (void)in; (void)in_len; (void)out; (void)out_cap;
	return -EOPNOTSUPP;
}
int pon_hal_mbox_reset(u8 mode) { (void)mode; return -EOPNOTSUPP; }
int pon_hal_fec_counters_get(struct pon_hal_fec_counters *fc)
{
	if (fc) memset(fc, 0, sizeof *fc);
	return -EOPNOTSUPP;
}
int pon_hal_ploam_counters_get(struct pon_hal_ploam_counters *c)
{
	if (c) memset(c, 0, sizeof *c);
	return -EOPNOTSUPP;
}
int pon_hal_gsw_rmon_ctp(u16 logical_port, u32 subif_group,
			 u64 *rx_bytes, u64 *tx_bytes,
			 u32 *rx_pkts, u32 *tx_pkts)
{
	(void)logical_port; (void)subif_group;
	if (rx_bytes) *rx_bytes = 0;
	if (tx_bytes) *tx_bytes = 0;
	if (rx_pkts) *rx_pkts = 0;
	if (tx_pkts) *tx_pkts = 0;
	return -EOPNOTSUPP;
}
int pon_hal_gsw_mac_table(struct pon_hal_mac_entry *out, u32 cap)
{
	(void)out; (void)cap;
	return -EOPNOTSUPP;
}
void pon_hal_pm_set_src(const struct pon_hal_pm_src *src) { (void)src; }
void pon_hal_pm_step(void) {}
void pon_hal_pm_tick(void) {}
void pon_hal_pm_interval_end(void) {}
int pon_hal_cred_set(const u8 sn[8], const u8 *reg_id, u32 reg_len, u8 pon_mode)
{
	(void)sn; (void)reg_id; (void)reg_len; (void)pon_mode;
	return -EOPNOTSUPP;
}
void pon_hal_cred_get(u8 sn[8], u8 reg_id[36])
{
	if (sn) memcpy(sn, g_sat_sn, 8u);
	if (reg_id) memcpy(reg_id, g_sat_pw, 36u);
}
int pon_hal_cred_hw_read(u8 sn[8], u8 reg_id[36], u8 *mode_out)
{
	(void)sn; (void)reg_id; (void)mode_out;
	return -EOPNOTSUPP;
}
int pon_hal_gem_netdev_add(const char *ifname, u8 gem_idx, u16 gem_id)
{
	(void)ifname; (void)gem_idx; (void)gem_id;
	return -EOPNOTSUPP;
}
int pon_hal_gem_netdev_del(const char *ifname) { (void)ifname; return -EOPNOTSUPP; }
u8 pon_hal_pon_mode_get(void) { return PON_HAL_MODE_XGSPON; }
int pon_hal_pon_tag_get(u8 pon_tag[8]) { (void)pon_tag; return -EOPNOTSUPP; }
int pon_hal_xgpon_sn_get(u8 sn[8]) { (void)sn; return -EOPNOTSUPP; }
void pon_hal_omci_ik_set(const u8 omci_ik[16]) { (void)omci_ik; }
void pon_hal_gem_tcont_hint(u16 gem_port_id, int tcont_idx) { (void)gem_port_id; (void)tcont_idx; }
void pon_hal_gem_enc_hint(u16 gem_port_id, u8 enc_ring) { (void)gem_port_id; (void)enc_ring; }
void pon_hal_link_recovery_tick(u64 now_ms) { (void)now_ms; }
void pon_hal_igmp_ver_set(u8 ver) { (void)ver; }
void pon_hal_nto1_mode_set(bool enable) { (void)enable; }
void pon_hal_svc_ensure_up(void) {}
void pon_hal_mgmt_prepare(u16 gem_id, s32 olt_vid, s32 router_vid)
{
	(void)gem_id; (void)olt_vid; (void)router_vid;
}
void pon_hal_mgmt_sync(u16 gem_id, s32 olt_vid, s32 router_vid)
{
	(void)gem_id; (void)olt_vid; (void)router_vid;
}
