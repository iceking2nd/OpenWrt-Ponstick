/* SPDX-License-Identifier: GPL-2.0-only */
/* pon_hal.c — Shared non-Falcon PON HAL helpers (DDM/typed ioctl, LAN link events, mgmt MAC, decoders). */
#include "gpon/pon_hal.h"
#include "gpon/gpon.h"
#include "sha256/sha256.h"

#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

void pon_hal_ddm_fill_a2(const u8 a2[16], bool tx_en, bool rx_los, struct pon_hal_ddm *ddm)
{
	if (!a2 || !ddm)
		return;
	memset(ddm, 0, sizeof *ddm);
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
	ddm->tx_enabled = tx_en;
	ddm->rx_los = rx_los;
}

int pon_hal_if_set_flags(const char *ifname, unsigned int add_flags)
{
	struct ifreq ifr;
	int fd, rc = 0;

	if (!ifname || !ifname[0])
		return -EINVAL;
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

int pon_hal_if_set_up(const char *ifname)
{
	return pon_hal_if_set_flags(ifname, IFF_UP);
}

int pon_hal_if_set_down(const char *ifname)
{
	struct ifreq ifr;
	int fd, rc = 0;

	if (!ifname || !ifname[0])
		return -EINVAL;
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

int pon_hal_typed_ioctl(bool is_optic, u32 req, void *buf, u32 len)
{
	u8 *b = (u8 *)buf;

	if (is_optic && req == 0x2000cf06u) /* FIO_BOSA_TX_ENABLE */
		return pon_hal_tx_disable_write(false);
	if (is_optic && req == 0x2000cf07u) /* FIO_BOSA_TX_DISABLE */
		return pon_hal_tx_disable_write(true);

	if (!buf || !len)
		return -EINVAL;

	if (is_optic) {
		struct pon_hal_ddm ddm;
		if (pon_hal_ddm_read(&ddm) < 0)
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
				FILE *tf = fopen("/sys/class/thermal/thermal_zone0/temp", "re");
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
		if (pon_hal_ploam_state_get(&cur, &prev, &el) < 0)
			return -EIO;
		set_be32(b + 0, cur);
		set_be32(b + 4, prev);
		set_be32(b + 8, el);
		return 0;
	}
	case 0x40080802u: /* TY_PSM (8 B): normal active */
		memset(buf, 0, len);
		return 0;
	case GPON_FIO_ONU_VERSION_GET: /* 480 B: 5 x 80-byte strings */
		if (len < 400u) return -EINVAL;
		memset(buf, 0, len);
		pon_hal_version_fill(b, len);
		return 0;
	case 0x80040706u: /* FIO_LAN_PORT_DISABLE */
		return pon_hal_if_set_down(pon_hal_lct_ifname());
	case 0x80040705u: /* FIO_LAN_PORT_ENABLE */
		return pon_hal_if_set_up(pon_hal_lct_ifname());
	default:
		return -ENOTTY;
	}
}

void pon_hal_fec_decode(const u8 *rep, struct pon_hal_fec_counters *fc)
{
	memset(fc, 0, sizeof *fc);
	fc->bytes_corr = ((u64)rep[15] << 32) | (u64)get_be32(rep + 16);
	fc->words_corr = ((u64)rep[23] << 32) | (u64)get_be32(rep + 24);
	fc->words_uncorr = ((u64)rep[31] << 32) | (u64)get_be32(rep + 32);
	fc->frames = ((u64)rep[39] << 32) | (u64)get_be32(rep + 40);
	fc->words = fc->frames * PON_HAL_FEC_WORDS_PER_FRAME;
	fc->fec_sec = (u64)get_be32(rep + 52);
}

void pon_hal_ploam_counters_decode(const u8 *ds, u32 ds_len, const u8 *us, u32 us_len,
				   struct pon_hal_ploam_counters *c)
{
	u32 i;

	if (!c)
		return;
	memset(c, 0, sizeof *c);
	if (ds) {
		for (i = 0; i < PON_HAL_PLOAM_DS__N && (i + 1u) * 4u <= ds_len; i++)
			c->ds[i] = get_be32(ds + i * 4u);
	}
	if (us) {
		for (i = 0; i < PON_HAL_PLOAM_US__N && (i + 1u) * 4u <= us_len; i++)
			c->us[i] = get_be32(us + i * 4u);
	}
}

u32 pon_hal_lan_speed_mode(bool up, u32 mbps)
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
	return PON_HAL_LAN_SPEED_10000;
}

bool pon_hal_lan_link_step(u64 now_ms, bool up, u32 mbps, u8 out[20])
{
	static bool have;
	static u32 last_state, last_speed;
	static u64 last_sent;
	u32 state = up ? 1u : 0u, speed = pon_hal_lan_speed_mode(up, mbps);

	if (!out)
		return false;
	if (have && state == last_state && speed == last_speed && now_ms - last_sent < 5000u)
		return false;
	memset(out, 0, 20u);
	set_be32(out + 0, 0u);
	set_be32(out + 4, have ? last_state : 0u);
	set_be32(out + 8, state);
	set_be32(out + 12, speed);
	set_be32(out + 16, 1u);
	have = true;
	last_state = state;
	last_speed = speed;
	last_sent = now_ms;
	return true;
}

bool pon_hal_lan_link_event(u64 now_ms, u8 out[20])
{
	static u64 last_poll;
	static bool polled;
	bool up = false;
	u32 mbps = 0u;

	if (!pon_hal_is_active())
		return false;
	if (polled && now_ms - last_poll < 1000u)
		return false;
	polled = true;
	last_poll = now_ms;
	(void)pon_hal_lan_status(&up, &mbps);
	return pon_hal_lan_link_step(now_ms, up, mbps, out);
}

/* ---- Unified management / OMCI IP Host MAC resolution ---- */

static int hal_hex_nibble(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static bool hal_parse_mac_str(const char *s, u8 mac[6])
{
	if (!s)
		return false;
	while (*s == ' ' || *s == '\t' || *s == '\'' || *s == '"')
		s++;
	for (int i = 0; i < 6; i++) {
		int hi = hal_hex_nibble(s[i * 3]);
		int lo = hal_hex_nibble(s[i * 3 + 1]);
		if (hi < 0 || lo < 0)
			return false;
		if (i < 5 && s[i * 3 + 2] != ':')
			return false;
		mac[i] = (u8)((hi << 4) | lo);
	}
	return true;
}

static bool hal_mac_is_valid_unicast(const u8 mac[6])
{
	if ((mac[0] & 1u) != 0u)
		return false;
	for (int i = 0; i < 6; i++)
		if (mac[i] != 0u)
			return true;
	return false;
}

static bool hal_uci_tok(const char **sp, char *out, size_t cap)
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

static bool hal_uci_opt_read(const char *path, const char *sec_name,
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

		if (!hal_uci_tok(&p, kw, sizeof kw))
			continue;
		if (strcmp(kw, "config") == 0) {
			in_sec = hal_uci_tok(&p, k, sizeof k) &&
				 hal_uci_tok(&p, v, sizeof v) &&
				 strcmp(v, sec_name) == 0;
		} else if (in_sec && strcmp(kw, "option") == 0) {
			if (hal_uci_tok(&p, k, sizeof k) &&
			    hal_uci_tok(&p, v, sizeof v) &&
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

static bool hal_uci_device_mac(const char *path, const char *dev_name,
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

		if (!hal_uci_tok(&p, kw, sizeof kw))
			continue;
		if (strcmp(kw, "config") == 0) {
			if (in_dev && strcmp(cur_name, dev_name) == 0 && cur_mac[0]) {
				snprintf(out, cap, "%s", cur_mac);
				fclose(f);
				return true;
			}
			in_dev = hal_uci_tok(&p, k, sizeof k) && strcmp(k, "device") == 0;
			cur_name[0] = '\0';
			cur_mac[0] = '\0';
			if (in_dev && hal_uci_tok(&p, v, sizeof v))
				snprintf(cur_name, sizeof cur_name, "%s", v);
		} else if (in_dev && strcmp(kw, "option") == 0) {
			if (!hal_uci_tok(&p, k, sizeof k) || !hal_uci_tok(&p, v, sizeof v))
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

static bool hal_base_ethaddr(u8 base[6])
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
				ok = hal_parse_mac_str(p + 8, base);
		}
		fclose(f);
	}
	if (!ok) {
		FILE *p = popen("fw_printenv -n ethaddr 2>/dev/null", "r");
		if (p) {
			if (fgets(buf, sizeof buf, p))
				ok = hal_parse_mac_str(buf, base);
			pclose(p);
		}
	}
	if (!ok)
		memcpy(base, fallback, 6u);
	return ok;
}

void pon_hal_iphost_mac_from_serial(const u8 *serial, u32 n, u8 mac[6])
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
		suffix = ((u64)d[0] << 16) | ((u64)d[1] << 8) | d[2];
	}
	v = ((0x10b36full << 24) | suffix) + 1u;
	for (int i = 5; i >= 0; i--) {
		mac[i] = (u8)v;
		v >>= 8;
	}
}

void pon_hal_mgmt_mac(u8 mac[6])
{
	char val[64];
	u8 base_mac[6], lct_mac[6];
	bool have_base;

	if (hal_uci_opt_read("/etc/config/gpon", "onu", "mgmt_mac", val, sizeof val) &&
	    hal_parse_mac_str(val, mac) && hal_mac_is_valid_unicast(mac))
		return;

	if ((hal_uci_opt_read("/etc/config/network", "mgmt", "macaddr", val, sizeof val) ||
	     hal_uci_device_mac("/etc/config/network", PON_HAL_MGMT_IFNAME, val, sizeof val) ||
	     hal_uci_opt_read("/etc/config/network", "host_dev", "macaddr", val, sizeof val) ||
	     hal_uci_device_mac("/etc/config/network", "host", val, sizeof val)) &&
	    hal_parse_mac_str(val, mac) && hal_mac_is_valid_unicast(mac))
		return;

	have_base = hal_base_ethaddr(base_mac);

	if ((hal_uci_device_mac("/etc/config/network", pon_hal_lct_ifname(), val, sizeof val) &&
	     hal_parse_mac_str(val, lct_mac) && hal_mac_is_valid_unicast(lct_mac) &&
	     (!have_base || memcmp(lct_mac, base_mac, 6u) != 0)) ||
	    (hal_uci_device_mac("/etc/config/network", "br-lan", val, sizeof val) &&
	     hal_parse_mac_str(val, lct_mac) && hal_mac_is_valid_unicast(lct_mac) &&
	     (!have_base || memcmp(lct_mac, base_mac, 6u) != 0)) ||
	    (hal_uci_opt_read("/etc/config/network", "lct", "macaddr", val, sizeof val) &&
	     hal_parse_mac_str(val, lct_mac) && hal_mac_is_valid_unicast(lct_mac) &&
	     (!have_base || memcmp(lct_mac, base_mac, 6u) != 0)) ||
	    (hal_uci_opt_read("/etc/config/network", "lan", "macaddr", val, sizeof val) &&
	     hal_parse_mac_str(val, lct_mac) && hal_mac_is_valid_unicast(lct_mac) &&
	     (!have_base || memcmp(lct_mac, base_mac, 6u) != 0))) {
		memcpy(mac, lct_mac, 6u);
		return;
	}

	if (have_base) {
		memcpy(mac, base_mac, 6u);
		mac[0] &= 0xfcu;
		mac[5] = (mac[5] >= 0xfeu) ? (u8)(mac[5] - 1u) : (u8)(mac[5] + 1u);
		return;
	}

	{
		u8 sn[12];
		if (pon_hal_sfp_eeprom_read(0, 68u, sn, sizeof sn) == 0) {
			pon_hal_iphost_mac_from_serial(sn, sizeof sn, mac);
			return;
		}
	}
	memcpy(mac, base_mac, 6u);
	mac[0] &= 0xfcu;
	mac[5] = (mac[5] >= 0xfeu) ? (u8)(mac[5] - 1u) : (u8)(mac[5] + 1u);
}

int pon_hal_iphost_mac(u8 mac[6])
{
	pon_hal_mgmt_mac(mac);
	return 0;
}
