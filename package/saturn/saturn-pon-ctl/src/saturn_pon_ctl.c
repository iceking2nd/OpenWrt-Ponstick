/*
 * saturn-pon-ctl: Cortina Saturn (CA8271S) PON / 10G-EPON & SFF-8472 DDM CLI
 * Outputs structured JSON for LuCI / rpcd and CLI inspection.
 */
#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define CA_PORT_ETH_6   0x00030006u
#define CA_PORT_PON_7   0x00000007u
#define SATURN_PON_SYS  "/sys/class/saturn-pon/pon0"

typedef uint32_t (*ca_u32_get_fn)(uint32_t dev, uint32_t port, uint32_t *val);

struct scfg_info {
	int pon_mac_mode;
	int phy_if_port6;
	int gpon_onu_mode;
	int epon_onu_mode;
	char vendor_id[16];
	char vssn[16];
	char olt_type[32];
	char mac_addr[32];
	char loid[64];
	char passwd[80];
};

static const char *pon_mode_name(int m)
{
	switch (m) {
	case 0: return "1G-EPON";
	case 1: return "10G/1G-EPON";
	case 2: return "10G/10G-EPON";
	case 3: return "GPON";
	case 4: return "XG-PON";
	case 5: return "XGS-PON";
	case 6: return "NG-PON2";
	case 7: return "Active-Ethernet";
	default: return "Unknown";
	}
}

static const char *pon_family_name(int m)
{
	if (m >= 0 && m <= 2) return "epon";
	if (m >= 3 && m <= 6) return "gpon";
	return "eth";
}

static const char *phy_if_name(int v)
{
	switch (v) {
	case 0x06: return "XFI (10G)";
	case 0x08: return "SXGMII / XFI (10G)";
	case 0x09: return "SGMII (1G)";
	case 0x0a: return "HSGMII (2.5G)";
	case 0x0b: return "RXAUI (10G)";
	case 0x0c: return "USXGMII";
	case 0x0d: return "AUTO-XFI";
	case 0x0e: return "XFI-1G";
	case 0x11: return "XFI-2500BASE-X (2.5G)";
	default: return "Custom";
	}
}

static const char *gpon_state_name(int st, int mode)
{
	if (mode == 3) {
		switch (st) {
		case 0: return "O1 Initial";
		case 1: return "O2 Standby";
		case 2: return "O3 Serial Number";
		case 3: return "O4 Ranging";
		case 4: return "O5 Operation";
		case 5: return "O6 POPUP";
		case 6: return "O7 Emergency Stop";
		default: return "Unknown";
		}
	}
	/* XG-PON1 / XGS-PON (G.987/G.9807) */
	switch (st) {
	case 0: return "O1.1 Initial (Off-Sync)";
	case 1: return "O1.2 Initial (Profile)";
	case 2: return "O2-3 Serial Number";
	case 3: return "O4 Ranging";
	case 4: return "O5.1 Operation";
	case 5: return "O5.2 Operation (Associated)";
	case 6: return "O6 Intermittent LODS";
	case 7: return "O7 Emergency Stop";
	default: return "Unknown";
	}
}

static void json_escape(const char *s, char *out, size_t outsz)
{
	size_t j = 0;
	for (size_t i = 0; s[i] && j + 2 < outsz; i++) {
		unsigned char c = (unsigned char)s[i];
		if (c == '"' || c == '\\') {
			out[j++] = '\\';
			out[j++] = (char)c;
		} else if (c >= 0x20 && c < 0x7f) {
			out[j++] = (char)c;
		}
	}
	out[j] = '\0';
}

static void trim_ascii(const uint8_t *src, size_t n, char *dst, size_t dstsz)
{
	size_t len = n < dstsz - 1 ? n : dstsz - 1;
	memcpy(dst, src, len);
	dst[len] = '\0';
	for (size_t i = 0; i < len; i++) {
		if ((unsigned char)dst[i] < 0x20 || (unsigned char)dst[i] >= 0x7f)
			dst[i] = ' ';
	}
	while (len > 0 && dst[len - 1] == ' ')
		dst[--len] = '\0';
}

static int i2c_read_block(int fd, uint8_t addr, uint8_t reg, uint8_t *buf, size_t len)
{
	/* Keep the EEPROM offset and data under one adapter lock. */
	struct i2c_msg msgs[] = {
		{ .addr = addr, .len = 1, .buf = &reg },
		{ .addr = addr, .flags = I2C_M_RD, .len = len, .buf = buf },
	};
	struct i2c_rdwr_ioctl_data xfer = { .msgs = msgs, .nmsgs = 2 };
	return ioctl(fd, I2C_RDWR, &xfer) == 2 ? 0 : -1;
}

static void parse_hex_array_ascii(const char *val, char *out, size_t outsz)
{
	size_t j = 0;
	const char *p = strchr(val, '{');
	if (!p) {
		out[0] = '\0';
		return;
	}
	p++;
	while (*p && *p != '}' && j + 1 < outsz) {
		while (*p && (*p == ' ' || *p == ',' || *p == '\t')) p++;
		if (!*p || *p == '}') break;
		char *end = NULL;
		unsigned long b = strtoul(p, &end, 0);
		if (end == p) break;
		p = end;
		if (b == 0) break;
		if (b >= 0x20 && b < 0x7f)
			out[j++] = (char)b;
	}
	out[j] = '\0';
}

static int mode_str_to_num(const char *s)
{
	if (!s || !*s) return 4;
	if (strcmp(s, "1g-epon") == 0) return 0;
	if (strcmp(s, "10g1g-epon") == 0) return 1;
	if (strcmp(s, "10g-epon") == 0) return 2;
	if (strcmp(s, "gpon") == 0) return 3;
	if (strcmp(s, "xgpon") == 0 || strcmp(s, "xgpon1") == 0) return 4;
	if (strcmp(s, "xgspon") == 0) return 5;
	return -1;
}

static void parse_scfg(struct scfg_info *sc)
{
	memset(sc, 0, sizeof(*sc));
	sc->pon_mac_mode = 4;
	sc->phy_if_port6 = 8;
	sc->gpon_onu_mode = 0;
	sc->epon_onu_mode = 2;
	strcpy(sc->vendor_id, "HUAW");
	strcpy(sc->vssn, "0x23300003");
	strcpy(sc->olt_type, "ALCL");
	strcpy(sc->mac_addr, "10:39:4e:b5:dc:82");

	/* Read single source of truth: OpenWrt UCI /etc/config/gpon */
	FILE *f = fopen("/etc/config/gpon", "r");
	if (!f) return;
	char line[512];
	int in_onu = 0;
	while (fgets(line, sizeof(line), f)) {
		char *p = line;
		while (*p == ' ' || *p == '\t') p++;
		if (*p == '#' || *p == '\0' || *p == '\n') continue;
		if (strncmp(p, "config ", 7) == 0) {
			in_onu = (strstr(p, "onu") != NULL);
			continue;
		}
		if (!in_onu || strncmp(p, "option ", 7) != 0) continue;
		p += 7;
		while (*p == ' ' || *p == '\t') p++;
		char key[64] = {0}, val[128] = {0};
		size_t ki = 0;
		while (*p && *p != ' ' && *p != '\t' && ki + 1 < sizeof(key))
			key[ki++] = *p++;
		while (*p == ' ' || *p == '\t') p++;
		char q = 0;
		if (*p == '\'' || *p == '"') q = *p++;
		size_t vi = 0;
		while (*p && *p != '\r' && *p != '\n' && vi + 1 < sizeof(val)) {
			if (q && *p == q) break;
			if (!q && (*p == ' ' || *p == '\t')) break;
			val[vi++] = *p++;
		}
		if (strcmp(key, "pon_mode") == 0) {
			sc->pon_mac_mode = mode_str_to_num(val);
		} else if (strcmp(key, "nSerial") == 0 && strlen(val) >= 12) {
			snprintf(sc->vendor_id, sizeof(sc->vendor_id), "%.4s", val);
			snprintf(sc->vssn, sizeof(sc->vssn), "0x%.8s", val + 4);
		} else if (strcmp(key, "vendor_id") == 0 && strlen(val) >= 4) {
			snprintf(sc->vendor_id, sizeof(sc->vendor_id), "%.4s", val);
		} else if (strcmp(key, "pon_mac") == 0 && val[0]) {
			snprintf(sc->mac_addr, sizeof(sc->mac_addr), "%s", val);
		} else if (strcmp(key, "omci_loid") == 0 || (strcmp(key, "loid") == 0 && !sc->loid[0])) {
			snprintf(sc->loid, sizeof(sc->loid), "%s", val);
		} else if (strcmp(key, "ploam_password") == 0) {
			snprintf(sc->passwd, sizeof(sc->passwd), "%s", val);
		} else if (strcmp(key, "saturn_phy6") == 0) {
			sc->phy_if_port6 = (int)strtol(val, NULL, 0);
		} else if (strcmp(key, "saturn_olt_type") == 0 && val[0]) {
			snprintf(sc->olt_type, sizeof(sc->olt_type), "%s", val);
		} else if (strcmp(key, "saturn_gpon_mode") == 0) {
			sc->gpon_onu_mode = (int)strtol(val, NULL, 0);
		} else if (strcmp(key, "saturn_epon_mode") == 0) {
			sc->epon_onu_mode = (int)strtol(val, NULL, 0);
		}
	}
	fclose(f);
}

static unsigned long long read_sysfs_ull(const char *path)
{
	FILE *f = fopen(path, "r");
	if (!f) return 0;
	unsigned long long v = 0;
	if (fscanf(f, "%llu", &v) != 1) v = 0;
	fclose(f);
	return v;
}

static int read_sysfs_str(const char *path, char *buf, size_t bufsz)
{
	FILE *f = fopen(path, "r");
	if (!f) return -1;
	size_t n = fread(buf, 1, bufsz - 1, f);
	fclose(f);
	buf[n] = '\0';
	while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
		buf[--n] = '\0';
	return 0;
}

static int write_sysfs_str(const char *path, const char *val)
{
	int fd = open(path, O_WRONLY);
	if (fd < 0) return -1;
	size_t len = strlen(val);
	ssize_t n = write(fd, val, len);
	close(fd);
	return (n == (ssize_t)len) ? 0 : -1;
}

static const char *pon_mode_sysfs_name(int m)
{
	switch (m) {
	case 0: return "1g-epon";
	case 1: return "10g1g-epon";
	case 2: return "10g-epon";
	case 3: return "gpon";
	case 4: return "xgpon1";
	case 5: return "xgspon";
	default: return NULL;
	}
}

static int apply_scfg_native(const struct scfg_info *sc)
{
	struct stat st;
	if (stat(SATURN_PON_SYS, &st) != 0) {
		fprintf(stderr, "saturn-pon-ctl: %s not found\n", SATURN_PON_SYS);
		return 1;
	}

	const char *mname = pon_mode_sysfs_name(sc->pon_mac_mode);
	if (!mname)
		return 1;

	/* 1. Serial number: 4-char vendor_id + 8 hex digits VSSN */
	uint32_t vssn_u32 = (uint32_t)strtoul(sc->vssn, NULL, 0);
	char sn_buf[32];
	snprintf(sn_buf, sizeof(sn_buf), "%.4s%08X", sc->vendor_id, vssn_u32);
	write_sysfs_str(SATURN_PON_SYS "/serial", sn_buf);

	/* 2. Registration ID / GPON password: prefer passwd if set, else loid */
	const char *reg = sc->passwd[0] ? sc->passwd : sc->loid;
	if (reg[0])
		write_sysfs_str(SATURN_PON_SYS "/reg_id", reg);

	/* 3. PON mode (triggers PSDS + MAC init) */
	if (write_sysfs_str(SATURN_PON_SYS "/mode", mname) != 0) {
		fprintf(stderr, "saturn-pon-ctl: failed to set mode %s\n", mname);
		return 1;
	}

	/* 4. Enable laser burst & EPON L2FE bridge */
	write_sysfs_str(SATURN_PON_SYS "/laser_enable", "1");
	if (sc->pon_mac_mode >= 0 && sc->pon_mac_mode <= 2)
		write_sysfs_str(SATURN_PON_SYS "/bridge_enable", "1");

	return 0;
}

int main(int argc, char **argv)
{
	struct scfg_info sc;
	parse_scfg(&sc);

	if (argc >= 2 && strcmp(argv[1], "apply-scfg") == 0)
		return apply_scfg_native(&sc);

	/* Query native Linux 6.18 /sys/class/saturn-pon/pon0 first, fallback to 4.14 libca-sdk.so */
	int sdk_ok = 0;
	int native_pon = 0;
	char native_state[24] = "Unknown";
	int psds_synced = 0, psds_rx_los = 1;
	uint32_t onu_state = 0, onu_id = 0, onu_eqd = 0;
	uint32_t epon_link = 0, mpcp_state = 0;
	uint32_t eth_link = 0, eth_speed = 0, eth_duplex = 0;
	int live_mode = sc.pon_mac_mode;

	struct stat st;
	if (stat(SATURN_PON_SYS, &st) == 0) {
		native_pon = 1;
		sdk_ok = 1;

		char buf[256];
		if (read_sysfs_str(SATURN_PON_SYS "/mode", buf, sizeof(buf)) == 0) {
			char *lp = strchr(buf, '(');
			if (lp) {
				int m = atoi(lp + 1);
				if (m >= 0 && m <= 5)
					live_mode = m;
			}
		}

		if (read_sysfs_str(SATURN_PON_SYS "/onu_state", buf, sizeof(buf)) == 0) {
			unsigned int st_v = 0, id_v = 0, eqd_v = 0, llid_mask = 0;
			char *p;
			sscanf(buf, "state=%23[A-Z0-9-]", native_state);
			if ((p = strchr(buf, '(')) != NULL)
				sscanf(p + 1, "%u", &st_v);
			if ((p = strstr(buf, "onu_id=")) != NULL)
				sscanf(p + 7, "%u", &id_v);
			if ((p = strstr(buf, "eqd=")) != NULL)
				sscanf(p + 4, "%u", &eqd_v);
			if ((p = strstr(buf, "llid_mask=0x")) != NULL)
				sscanf(p + 12, "%x", &llid_mask);
			if (live_mode >= 3 && live_mode <= 6) {
				onu_state = st_v;
				onu_id = (id_v == 65535u) ? 0u : id_v;
				onu_eqd = (eqd_v == 0xffffffu) ? 0u : eqd_v;
			} else if (live_mode >= 0 && live_mode <= 2) {
				epon_link = (llid_mask != 0u) ? 1u : 0u;
				mpcp_state = epon_link ? 1u : 0u;
			}
		}

		if (read_sysfs_str(SATURN_PON_SYS "/psds_status", buf, sizeof(buf)) == 0) {
			char *p;
			if ((p = strstr(buf, "synced=")) != NULL)
				psds_synced = atoi(p + 7);
			if ((p = strstr(buf, "rx_los=")) != NULL)
				psds_rx_los = atoi(p + 7);
		}

		if (read_sysfs_str("/sys/class/net/eth0/carrier", buf, sizeof(buf)) == 0)
			eth_link = (atoi(buf) != 0) ? 1u : 0u;
		if (read_sysfs_str("/sys/class/net/eth0/speed", buf, sizeof(buf)) == 0) {
			int spd = atoi(buf);
			if (spd >= 10000) eth_speed = 5;
			else if (spd >= 2500) eth_speed = 4;
			else if (spd >= 1000) eth_speed = 2;
			else if (spd >= 100) eth_speed = 1;
		}
		if (read_sysfs_str("/sys/class/net/eth0/duplex", buf, sizeof(buf)) == 0)
			eth_duplex = (strncmp(buf, "full", 4) == 0) ? 1u : 0u;
	} else if (stat("/dev/ca-sdk-dev", &st) == 0) {
		void *h = dlopen("/lib/libca-sdk.so", RTLD_LAZY);
		if (h) {
			sdk_ok = 1;
			ca_u32_get_fn f_eth_link = dlsym(h, "ca_eth_port_link_status_get");
			ca_u32_get_fn f_eth_speed = dlsym(h, "ca_eth_port_speed_get");
			ca_u32_get_fn f_eth_duplex = dlsym(h, "ca_eth_port_duplex_get");
			if (f_eth_link) f_eth_link(0, CA_PORT_ETH_6, &eth_link);
			if (f_eth_speed) f_eth_speed(0, CA_PORT_ETH_6, &eth_speed);
			if (f_eth_duplex) f_eth_duplex(0, CA_PORT_ETH_6, &eth_duplex);

			if (sc.pon_mac_mode >= 3 && sc.pon_mac_mode <= 6) {
				ca_u32_get_fn f_state = dlsym(h, "ca_gpon_port_onu_state_get");
				ca_u32_get_fn f_id = dlsym(h, "ca_gpon_port_onu_id_get");
				ca_u32_get_fn f_eqd = dlsym(h, "ca_gpon_port_onu_eqd_get");
				if (f_state) f_state(0, CA_PORT_PON_7, &onu_state);
				if (f_id) f_id(0, CA_PORT_PON_7, &onu_id);
				if (f_eqd) f_eqd(0, CA_PORT_PON_7, &onu_eqd);
			} else if (sc.pon_mac_mode >= 0 && sc.pon_mac_mode <= 2) {
				ca_u32_get_fn f_elink = dlsym(h, "ca_epon_port_link_status_get");
				ca_u32_get_fn f_mpcp = dlsym(h, "ca_epon_mpcp_registration_status_get");
				if (f_elink) f_elink(0, CA_PORT_PON_7, &epon_link);
				if (f_mpcp) f_mpcp(0, CA_PORT_PON_7, &mpcp_state);
			}
			dlclose(h);
		}
	}

	/* Read SFF-8472 A0h (0x50) and A2h DDM (0x51) from /dev/i2c-0 */
	int i2c_ok = 0;
	char sfp_vendor[32] = "", sfp_pn[32] = "", sfp_rev[16] = "", sfp_sn[32] = "", sfp_date[16] = "";
	int wavelength_nm = 0;
	double temp_c = 0.0, vcc_v = 0.0, tx_bias_ma = 0.0;
	int has_tx_pwr = 0, has_rx_pwr = 0;
	double tx_dbm = -40.0, rx_dbm = -40.0;
	int rx_los = 1, tx_fault = 0;

	int i2c_fd = open("/dev/i2c-0", O_RDWR);
	if (i2c_fd >= 0) {
		uint8_t a0[96], a2[16];
		if (i2c_read_block(i2c_fd, 0x50, 0x00, a0, sizeof(a0)) == 0) {
			trim_ascii(a0 + 20, 16, sfp_vendor, sizeof(sfp_vendor));
			trim_ascii(a0 + 40, 16, sfp_pn, sizeof(sfp_pn));
			trim_ascii(a0 + 56, 4, sfp_rev, sizeof(sfp_rev));
			trim_ascii(a0 + 68, 16, sfp_sn, sizeof(sfp_sn));
			trim_ascii(a0 + 84, 6, sfp_date, sizeof(sfp_date));
			wavelength_nm = (a0[60] << 8) | a0[61];
		}
		if (i2c_read_block(i2c_fd, 0x51, 0x60, a2, sizeof(a2)) == 0) {
			i2c_ok = 1;
			int16_t t_raw = (int16_t)((a2[0] << 8) | a2[1]);
			uint16_t v_raw = (uint16_t)((a2[2] << 8) | a2[3]);
			uint16_t b_raw = (uint16_t)((a2[4] << 8) | a2[5]);
			uint16_t tx_raw = (uint16_t)((a2[6] << 8) | a2[7]);
			uint16_t rx_raw = (uint16_t)((a2[8] << 8) | a2[9]);
			temp_c = t_raw / 256.0;
			vcc_v = v_raw * 0.0001;
			tx_bias_ma = b_raw * 0.002;
			if (tx_raw > 0) {
				has_tx_pwr = 1;
				tx_dbm = 10.0 * log10(tx_raw * 0.0001);
			}
			if (rx_raw > 0) {
				has_rx_pwr = 1;
				rx_dbm = 10.0 * log10(rx_raw * 0.0001);
			}
			rx_los = (a2[14] & 0x02) ? 1 : 0;
			tx_fault = (a2[14] & 0x04) ? 1 : 0;
		}
		close(i2c_fd);
	}

	unsigned long long rx_bytes = read_sysfs_ull("/sys/class/net/eth0/statistics/rx_bytes");
	unsigned long long tx_bytes = read_sysfs_ull("/sys/class/net/eth0/statistics/tx_bytes");
	unsigned long long rx_pkts = read_sysfs_ull("/sys/class/net/eth0/statistics/rx_packets");
	unsigned long long tx_pkts = read_sysfs_ull("/sys/class/net/eth0/statistics/tx_packets");

	char e_vendor[64], e_pn[64], e_rev[32], e_sn[64], e_date[32];
	char e_vid[32], e_vssn[32], e_olt[64], e_mac[64], e_loid[128], e_pw[128];
	json_escape(sfp_vendor, e_vendor, sizeof(e_vendor));
	json_escape(sfp_pn, e_pn, sizeof(e_pn));
	json_escape(sfp_rev, e_rev, sizeof(e_rev));
	json_escape(sfp_sn, e_sn, sizeof(e_sn));
	json_escape(sfp_date, e_date, sizeof(e_date));
	json_escape(sc.vendor_id, e_vid, sizeof(e_vid));
	json_escape(sc.vssn, e_vssn, sizeof(e_vssn));
	json_escape(sc.olt_type, e_olt, sizeof(e_olt));
	json_escape(sc.mac_addr, e_mac, sizeof(e_mac));
	json_escape(sc.loid, e_loid, sizeof(e_loid));
	json_escape(sc.passwd, e_pw, sizeof(e_pw));

	printf("{\n");
	printf("  \"sdk_ok\": %s,\n", sdk_ok ? "true" : "false");
	printf("  \"driver\": \"%s\",\n", native_pon ? "native-6.18" : "ca-sdk-4.14");
	printf("  \"pon\": {\n");
	printf("    \"mode\": %d,\n", live_mode);
	printf("    \"mode_name\": \"%s\",\n", pon_mode_name(live_mode));
	printf("    \"family\": \"%s\",\n", pon_family_name(live_mode));
	printf("    \"onu_state\": %u,\n", onu_state);
	printf("    \"onu_state_name\": \"%s\",\n", native_pon ? native_state : gpon_state_name((int)onu_state, live_mode));
	printf("    \"onu_id\": %u,\n", onu_id);
	printf("    \"eqd\": %u,\n", onu_eqd);
	printf("    \"epon_link\": %u,\n", epon_link);
	printf("    \"mpcp_state\": %u,\n", mpcp_state);
	printf("    \"psds_synced\": %s,\n", psds_synced ? "true" : "false");
	printf("    \"psds_rx_los\": %s\n", psds_rx_los ? "true" : "false");
	printf("  },\n");
	printf("  \"eth\": {\n");
	printf("    \"port6_link\": %s,\n", eth_link ? "true" : "false");
	printf("    \"port6_speed_code\": %u,\n", eth_speed);
	printf("    \"port6_duplex\": \"%s\",\n", eth_duplex ? "Full" : "Half");
	printf("    \"port6_if_code\": %d,\n", sc.phy_if_port6);
	printf("    \"port6_if_name\": \"%s\",\n", phy_if_name(sc.phy_if_port6));
	printf("    \"rx_bytes\": %llu,\n", rx_bytes);
	printf("    \"tx_bytes\": %llu,\n", tx_bytes);
	printf("    \"rx_packets\": %llu,\n", rx_pkts);
	printf("    \"tx_packets\": %llu\n", tx_pkts);
	printf("  },\n");
	printf("  \"optic\": {\n");
	printf("    \"i2c_ok\": %s,\n", i2c_ok ? "true" : "false");
	printf("    \"vendor\": \"%s\",\n", e_vendor);
	printf("    \"part_num\": \"%s\",\n", e_pn);
	printf("    \"revision\": \"%s\",\n", e_rev);
	printf("    \"serial\": \"%s\",\n", e_sn);
	printf("    \"date\": \"%s\",\n", e_date);
	printf("    \"wavelength_nm\": %d,\n", wavelength_nm);
	printf("    \"temp_c\": %.2f,\n", temp_c);
	printf("    \"vcc_v\": %.3f,\n", vcc_v);
	printf("    \"tx_bias_ma\": %.2f,\n", tx_bias_ma);
	if (has_tx_pwr)
		printf("    \"tx_power_dbm\": %.2f,\n", tx_dbm);
	else
		printf("    \"tx_power_dbm\": null,\n");
	if (has_rx_pwr)
		printf("    \"rx_power_dbm\": %.2f,\n", rx_dbm);
	else
		printf("    \"rx_power_dbm\": null,\n");
	printf("    \"rx_los\": %s,\n", rx_los ? "true" : "false");
	printf("    \"tx_fault\": %s\n", tx_fault ? "true" : "false");
	printf("  },\n");
	printf("  \"scfg\": {\n");
	printf("    \"pon_mac_mode\": %d,\n", sc.pon_mac_mode);
	printf("    \"phy_if_port6\": %d,\n", sc.phy_if_port6);
	printf("    \"vendor_id\": \"%s\",\n", e_vid);
	printf("    \"vssn\": \"%s\",\n", e_vssn);
	printf("    \"olt_type\": \"%s\",\n", e_olt);
	printf("    \"mac_addr\": \"%s\",\n", e_mac);
	printf("    \"loid\": \"%s\",\n", e_loid);
	printf("    \"passwd\": \"%s\",\n", e_pw);
	printf("    \"gpon_onu_mode\": %d,\n", sc.gpon_onu_mode);
	printf("    \"epon_onu_mode\": %d\n", sc.epon_onu_mode);
	printf("  }\n");
	printf("}\n");
	return 0;
}
