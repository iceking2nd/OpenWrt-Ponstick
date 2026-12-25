/*
 * saturn-pond: Cortina Saturn (CA8271S) OMCI (GPON/XG-PON/XGS-PON) & 10G-EPON CTC OAM daemon
 *
 * Uses libca-sdk.so (ca_special_packet_set, ca_rx_register, ca_tx, ca_gpon_*, ca_epon_*, ca_l2_vlan_*)
 * and publishes live protocol telemetry to /var/run/saturn-pon/daemon.json for LuCI.
 */
#include <ctype.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define SATURN_OMCI_DEV  "/dev/saturn_omci"

#define CA_PORT_CPU_0    0x00040010u
#define CA_PORT_OMCI_SRC 0x00030004u
#define CA_PORT_PON_7    0x00030007u
#define CA_PORT_ETH_6    0x00030006u

#define CA_PKT_TYPE_OAM  2u
#define CA_PKT_TYPE_OMCI 5u

#define STATUS_JSON_PATH "/var/run/saturn-pon/daemon.json"
#define STATUS_JSON_TMP  "/var/run/saturn-pon/daemon.json.tmp"
#define MAX_EVENTS       16

struct ca_pkt_block {
	void *next;
	uint8_t *data;
	uint32_t len;
	uint32_t rsvd[2];
};

typedef uint32_t (*ca_rx_cb_t)(uint32_t dev, void *pkt, void *cookie);
typedef uint32_t (*ca_sp_set_fn)(uint32_t dev, uint32_t src_port, uint32_t pkt_type,
				 uint8_t fwd_cpu, uint32_t cpu_port, uint8_t prio, void *opt);
typedef uint32_t (*ca_rx_reg_fn)(uint32_t dev, uint32_t type, ca_rx_cb_t fn,
				 uint8_t prio, void *cookie, uint32_t flags);
typedef uint32_t (*ca_rx_unreg_fn)(uint32_t dev, uint32_t type, ca_rx_cb_t fn, uint8_t prio);
typedef uint32_t (*ca_tx_fn)(uint32_t dev, void *pkt);
typedef uint32_t (*ca_u32_get_fn)(uint32_t dev, uint32_t port, uint32_t *val);
typedef uint32_t (*ca_vlan_fn)(uint32_t dev, uint32_t vid);
typedef uint32_t (*ca_omci_mic_fn)(uint32_t dev, uint8_t dir, const uint8_t *msg,
				   uint32_t msg_len, uint8_t mic_len, uint8_t *mic);
typedef uint32_t (*ca_u8_set_fn)(uint32_t dev, uint32_t port, uint8_t val);
typedef uint32_t (*ca_u32_set_fn)(uint32_t dev, uint32_t port, uint32_t val);
typedef uint32_t (*ca_tx_en_fn)(uint32_t dev, uint8_t en);

struct scfg_params {
	int pon_mac_mode;
	char vendor_id[8];
	uint32_t vssn;
	uint8_t mac[6];
	char loid[32];
	char passwd[80];
	char olt_type[24];
};

struct daemon_state {
	pthread_mutex_t lock;
	int running;
	struct scfg_params cfg;
	int is_epon;
	int rx_registered;
	uint32_t rx_frames;
	uint32_t tx_frames;
	uint32_t rx_errors;
	uint32_t mib_resets;
	uint32_t mib_sync;
	uint32_t gem_count;
	uint32_t tcont_count;
	uint32_t vlan_count;
	char oam_state[32];
	char loid_auth[32];
	time_t start_ts;
	time_t last_rx_ts;
	char events[MAX_EVENTS][128];
	int ev_head;
	int ev_count;
	/* Native Linux 6.18 /dev/saturn_omci channel */
	int native_fd;
	/* SDK function pointers */
	void *sdk_h;
	ca_sp_set_fn sp_set;
	ca_rx_reg_fn rx_reg;
	ca_rx_unreg_fn rx_unreg;
	ca_tx_fn tx;
	ca_vlan_fn vlan_create;
	ca_omci_mic_fn omci_mic;
	ca_u32_get_fn epon_link_get;
	ca_u32_get_fn gpon_state_get;
	ca_u32_get_fn omci_pid_get;
};

static struct daemon_state g;

static void log_event_locked(const char *msg)
{
	time_t now = time(NULL);
	struct tm tm;
	localtime_r(&now, &tm);
	snprintf(g.events[g.ev_head], sizeof(g.events[0]),
		 "%02d:%02d:%02d %s", tm.tm_hour, tm.tm_min, tm.tm_sec, msg);
	g.ev_head = (g.ev_head + 1) % MAX_EVENTS;
	if (g.ev_count < MAX_EVENTS)
		g.ev_count++;
}

static void log_event(const char *msg)
{
	pthread_mutex_lock(&g.lock);
	log_event_locked(msg);
	pthread_mutex_unlock(&g.lock);
	syslog(LOG_INFO, "%s", msg);
}

static void parse_hex_array(const char *val, char *out, size_t outsz)
{
	size_t j = 0;
	const char *p = strchr(val, '{');
	if (!p) { out[0] = '\0'; return; }
	p++;
	while (*p && *p != '}' && j + 1 < outsz) {
		while (*p == ' ' || *p == ',' || *p == '\t') p++;
		if (!*p || *p == '}') break;
		char *end = NULL;
		unsigned long b = strtoul(p, &end, 0);
		if (end == p) break;
		p = end;
		if (b == 0) break;
		if (b >= 0x20 && b < 0x7f) out[j++] = (char)b;
	}
	out[j] = '\0';
}

static void load_scfg(struct scfg_params *c)
{
	memset(c, 0, sizeof(*c));
	c->pon_mac_mode = 4;
	strcpy(c->vendor_id, "HUAW");
	c->vssn = 0x23300003u;
	c->mac[0] = 0x10; c->mac[1] = 0x39; c->mac[2] = 0x4e;
	c->mac[3] = 0xb5; c->mac[4] = 0xdc; c->mac[5] = 0x82;
	strcpy(c->olt_type, "ALCL");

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
			if (strcmp(val, "1g-epon") == 0) c->pon_mac_mode = 0;
			else if (strcmp(val, "10g1g-epon") == 0) c->pon_mac_mode = 1;
			else if (strcmp(val, "10g-epon") == 0) c->pon_mac_mode = 2;
			else if (strcmp(val, "gpon") == 0) c->pon_mac_mode = 3;
			else if (strcmp(val, "xgspon") == 0) c->pon_mac_mode = 5;
			else c->pon_mac_mode = 4;
		} else if (strcmp(key, "nSerial") == 0 && strlen(val) >= 12) {
			snprintf(c->vendor_id, sizeof(c->vendor_id), "%.4s", val);
			c->vssn = (uint32_t)strtoul(val + 4, NULL, 16);
		} else if (strcmp(key, "saturn_olt_type") == 0 && val[0]) {
			snprintf(c->olt_type, sizeof(c->olt_type), "%s", val);
		} else if (strcmp(key, "omci_loid") == 0 || (strcmp(key, "loid") == 0 && !c->loid[0])) {
			snprintf(c->loid, sizeof(c->loid), "%s", val);
		} else if (strcmp(key, "ploam_password") == 0) {
			snprintf(c->passwd, sizeof(c->passwd), "%s", val);
		} else if (strcmp(key, "pon_mac") == 0) {
			unsigned int m[6];
			if (sscanf(val, "%x:%x:%x:%x:%x:%x", &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]) == 6) {
				for (int i = 0; i < 6; i++) c->mac[i] = (uint8_t)m[i];
			}
		}
	}
	fclose(f);
}

static uint32_t crc32_itu(const uint8_t *buf, size_t len)
{
	uint32_t crc = 0xffffffffu;
	for (size_t i = 0; i < len; i++) {
		crc ^= (uint32_t)buf[i] << 24;
		for (int b = 0; b < 8; b++)
			crc = (crc & 0x80000000u) ? ((crc << 1) ^ 0x04c11db7u) : (crc << 1);
	}
	return crc ^ 0xffffffffu;
}

static int send_pon_pkt(uint32_t pkt_type, const uint8_t *buf, uint32_t len)
{
	if (!buf || len == 0)
		return -1;
	if (g.native_fd >= 0) {
		ssize_t n = write(g.native_fd, buf, len);
		if (n == (ssize_t)len) {
			pthread_mutex_lock(&g.lock);
			g.tx_frames++;
			pthread_mutex_unlock(&g.lock);
			return 0;
		}
		return -1;
	}
	if (!g.tx)
		return -1;
	struct ca_pkt_block blk;
	memset(&blk, 0, sizeof(blk));
	blk.data = (uint8_t *)buf;
	blk.len = len;

	uint32_t omci_pid = 0;
	if (!g.is_epon && g.omci_pid_get)
		g.omci_pid_get(0, 7, &omci_pid);

	uint8_t pkt[136];
	memset(pkt, 0, sizeof(pkt));
	*(void **)(pkt + 0)     = &blk;
	*(uint32_t *)(pkt + 4)  = 1;
	*(uint16_t *)(pkt + 8)  = 0;
	*(uint32_t *)(pkt + 12) = CA_PORT_CPU_0; /* 0x00040010 */
	*(uint32_t *)(pkt + 20) = CA_PORT_PON_7; /* 0x00030007 */
	*(uint32_t *)(pkt + 24) = omci_pid;      /* dst_sub_port_id = OMCI GEM port ID */
	*(uint16_t *)(pkt + 28) = (uint16_t)len;
	*(uint8_t  *)(pkt + 30) = 7;
	*(uint32_t *)(pkt + 68) = pkt_type;
	*(uint32_t *)(pkt + 72) = 0x40u;         /* CA_TX_BYPASS_FWD_ENGINE */

	uint32_t rc = g.tx(0, pkt);
	if (rc == 0) {
		pthread_mutex_lock(&g.lock);
		g.tx_frames++;
		pthread_mutex_unlock(&g.lock);
	}
	return (rc == 0) ? 0 : -1;
}

static inline uint16_t get_be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline void put_be16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)(v & 0xff); }
static inline void put_be32(uint8_t *p, uint32_t v) {
	p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)(v & 0xff);
}

/* ==================== GPON / XG-PON / XGS-PON OMCI Handler ==================== */
static void handle_omci_rx(const uint8_t *rx, uint32_t rx_len)
{
	if (rx_len < 12) {
		pthread_mutex_lock(&g.lock);
		g.rx_errors++;
		pthread_mutex_unlock(&g.lock);
		return;
	}

	uint16_t tci = get_be16(rx);
	uint8_t msg_type = rx[2];
	uint8_t dev_id = rx[3]; /* 0x0a = baseline, 0x0b = extended */
	uint16_t me_class = get_be16(rx + 4);
	uint16_t me_inst  = get_be16(rx + 6);
	uint8_t mt = msg_type & 0x1f;

	/* Ignore non-AR (unacknowledged) or already-AK responses */
	if (!(msg_type & 0x40))
		return;

	uint8_t tx[1980];
	memset(tx, 0, sizeof(tx));
	put_be16(tx + 0, tci);
	tx[2] = (uint8_t)(0x20 | mt); /* AK=1, AR=0 */
	tx[3] = dev_id;
	put_be16(tx + 4, me_class);
	put_be16(tx + 6, me_inst);

	uint8_t *body = (dev_id == 0x0b) ? (tx + 10) : (tx + 8);
	const uint8_t *rbody = (dev_id == 0x0b) ? (rx + 10) : (rx + 8);
	uint16_t body_len = 32;

	char ev[120];
	snprintf(ev, sizeof(ev), "OMCI RX mt=0x%02x ME=%u inst=0x%04x", mt, me_class, me_inst);

	switch (mt) {
	case 0x0f: /* MIB Reset */
		pthread_mutex_lock(&g.lock);
		g.mib_resets++;
		g.mib_sync = 0;
		g.gem_count = 0;
		g.tcont_count = 0;
		g.vlan_count = 0;
		log_event_locked("OMCI MIB Reset");
		pthread_mutex_unlock(&g.lock);
		body[0] = 0x00; /* Success */
		body_len = 1;
		break;

	case 0x0d: /* MIB Upload */
		body[0] = 0x00;
		put_be16(body + 0, 0); /* 0 subsequent commands for minimal boot */
		body_len = 2;
		break;

	case 0x0e: /* MIB Upload Next */
		body_len = 32;
		break;

	case 0x09: { /* Get */
		uint16_t mask = get_be16(rbody);
		body[0] = 0x00; /* Success */
		put_be16(body + 1, mask);
		uint8_t *p = body + 3;
		if (me_class == 256) { /* ONU-G */
			if (mask & 0x8000) { memcpy(p, g.cfg.vendor_id, 4); p += 4; }
			if (mask & 0x4000) { memcpy(p, "V1.0          ", 14); p += 14; }
			if (mask & 0x2000) {
				memcpy(p, g.cfg.vendor_id, 4);
				put_be32(p + 4, g.cfg.vssn);
				p += 8;
			}
			if (mask & 0x0800) { *p++ = 0; }
			if (mask & 0x0400) { *p++ = 0; }
		} else if (me_class == 257) { /* ONU2-G */
			if (mask & 0x8000) { memcpy(p, "XS-010S-Q           ", 20); p += 20; }
			if (mask & 0x4000) { *p++ = 0xa0; } /* OMCC version */
			if (mask & 0x2000) { put_be16(p, 0x0001); p += 2; }
			if (mask & 0x1000) { *p++ = 1; }
		} else if (me_class == 2) { /* ONU Data */
			if (mask & 0x8000) { *p++ = (uint8_t)(g.mib_sync & 0xff); }
		} else if (me_class == 7) { /* Software Image */
			if (mask & 0x8000) { memcpy(p, "V1.0.0        ", 14); p += 14; }
			if (mask & 0x4000) { *p++ = (me_inst == 0) ? 1 : 0; } /* is_committed */
			if (mask & 0x2000) { *p++ = (me_inst == 0) ? 1 : 0; } /* is_active */
			if (mask & 0x1000) { *p++ = 1; } /* is_valid */
		} else if (me_class == 65530 || me_class == 65531) { /* CTC LOID Auth */
			if (mask & 0x8000) { *p++ = 0; }
			if (mask & 0x4000) {
				size_t l = strlen(g.cfg.loid);
				if (l > 24) l = 24;
				memcpy(p, g.cfg.loid, l);
				p += 24;
			}
			if (mask & 0x2000) {
				size_t l = strlen(g.cfg.passwd);
				if (l > 12) l = 12;
				memcpy(p, g.cfg.passwd, l);
				p += 12;
			}
			pthread_mutex_lock(&g.lock);
			strcpy(g.loid_auth, "Responded");
			pthread_mutex_unlock(&g.lock);
		}
		body_len = (uint16_t)((p - body) > 3 ? (p - body) : 3);
		break;
	}

	case 0x04: /* Create */
	case 0x08: /* Set */
	case 0x06: /* Delete */
		pthread_mutex_lock(&g.lock);
		g.mib_sync++;
		if (mt == 0x04) {
			if (me_class == 268) g.gem_count++;
			else if (me_class == 262) g.tcont_count++;
			else if (me_class == 171 || me_class == 84) g.vlan_count++;
		}
		if (me_class == 65530 || me_class == 65531) {
			strcpy(g.loid_auth, "Accepted");
			log_event_locked("OMCI CTC LOID Auth Accepted");
		}
		pthread_mutex_unlock(&g.lock);
		body[0] = 0x00; /* Success */
		body_len = 1;
		break;

	case 0x18: /* Synchronize Time */
	case 0x12: /* Test */
	case 0x19: /* Reboot */
		body[0] = 0x00;
		body_len = 1;
		break;

	default:
		body[0] = 0x00;
		body_len = 1;
		break;
	}

	uint32_t tx_len;
	if (dev_id == 0x0b) {
		put_be16(tx + 8, body_len);
		tx_len = 10u + body_len + 4u;
		if (g.cfg.pon_mac_mode >= 4 && g.omci_mic &&
		    g.omci_mic(0, 2, tx, 10u + body_len, 4, tx + 10u + body_len) == 0) {
			/* hardware AES-CMAC MIC written */
		} else {
			put_be32(tx + 10u + body_len, crc32_itu(tx, 10u + body_len));
		}
	} else {
		put_be16(tx + 42, 0x0028); /* baseline CPCS-SDU length = 40 at offset 42..43 */
		tx_len = 48u;
		if (g.cfg.pon_mac_mode >= 4 && g.omci_mic &&
		    g.omci_mic(0, 2, tx, 44u, 4, tx + 44u) == 0) {
			/* hardware AES-CMAC MIC written */
		} else {
			put_be32(tx + 44u, crc32_itu(tx, 44u));
		}
	}

	send_pon_pkt(CA_PKT_TYPE_OMCI, tx, tx_len);
	log_event(ev);
}

/* ==================== 10G-EPON / 1G-EPON CTC OAM Handler ==================== */
static void send_epon_oam_info(const uint8_t *remote_tlv, uint8_t remote_len)
{
	uint8_t f[128];
	memset(f, 0, sizeof(f));
	/* Slow protocol multicast dst 01:80:c2:00:00:02 */
	f[0] = 0x01; f[1] = 0x80; f[2] = 0xc2; f[3] = 0x00; f[4] = 0x00; f[5] = 0x02;
	memcpy(f + 6, g.cfg.mac, 6);
	f[12] = 0x88; f[13] = 0x09; /* Slow Protocols */
	f[14] = 0x03;               /* OAM Subtype */
	f[15] = 0x00; f[16] = 0x50; /* Flags: Local & Remote Stable */
	f[17] = 0x00;               /* Code: Information OAMPDU */

	uint8_t *p = f + 18;
	/* Local Information TLV (16 bytes) */
	*p++ = 0x01; *p++ = 0x10; *p++ = 0x01;
	*p++ = 0x00; *p++ = 0x01; /* Revision */
	*p++ = 0x00;              /* State */
	*p++ = 0x15;              /* OAM Config: Active, Events, Var, Loopback */
	*p++ = 0x05; *p++ = 0xee; /* Max OAMPDU 1518 */
	*p++ = 0x11; *p++ = 0x11; *p++ = 0x11; /* CTC OUI */
	*p++ = 0x82; *p++ = 0x71; *p++ = 0x00; *p++ = 0x01; /* Vendor Specific */

	if (remote_tlv && remote_len == 16) {
		memcpy(p, remote_tlv, 16);
		p[0] = 0x02; /* Remote Info TLV */
		p += 16;
	}
	/* CTC Extended OAM Discovery TLV (0xfe, OUI 11:11:11, ver 0x30 CTC3.0) */
	*p++ = 0xfe; *p++ = 0x07;
	*p++ = 0x11; *p++ = 0x11; *p++ = 0x11;
	*p++ = 0x01; /* Ext Support */
	*p++ = 0x30; /* CTC 3.0 */
	*p++ = 0x00; /* End of TLVs */

	uint32_t len = (uint32_t)(p - f);
	if (len < 60) len = 60;
	send_pon_pkt(CA_PKT_TYPE_OAM, f, len);
}

static void handle_epon_oam_rx(const uint8_t *rx, uint32_t rx_len)
{
	if (rx_len < 18) return;
	/* Check Slow Protocol OAM (0x8809 / 0x03) */
	if (rx[12] != 0x88 || rx[13] != 0x09 || rx[14] != 0x03)
		return;

	uint8_t code = rx[17];
	if (code == 0x00) { /* Information OAMPDU */
		const uint8_t *rem = (rx_len >= 34 && rx[18] == 0x01 && rx[19] == 0x10) ? (rx + 18) : NULL;
		send_epon_oam_info(rem, rem ? 16 : 0);
		pthread_mutex_lock(&g.lock);
		if (strcmp(g.oam_state, "SEND_ANY") != 0) {
			strcpy(g.oam_state, "SEND_ANY");
			log_event_locked("10G-EPON OAM Discovery -> SEND_ANY");
		}
		pthread_mutex_unlock(&g.lock);
		return;
	}

	if (code == 0xfe && rx_len >= 22 && rx[18] == 0x11 && rx[19] == 0x11 && rx[20] == 0x11) {
		uint8_t ext_op = rx[21];
		if (ext_op == 0x05 && rx_len >= 25) { /* CTC Auth */
			uint8_t auth_code = rx[22];
			if (auth_code == 0x01) { /* Auth Request -> send LOID + Password */
				uint8_t f[96];
				memset(f, 0, sizeof(f));
				f[0] = 0x01; f[1] = 0x80; f[2] = 0xc2; f[3] = 0x00; f[4] = 0x00; f[5] = 0x02;
				memcpy(f + 6, g.cfg.mac, 6);
				f[12] = 0x88; f[13] = 0x09; f[14] = 0x03;
				f[15] = 0x00; f[16] = 0x50; f[17] = 0xfe;
				f[18] = 0x11; f[19] = 0x11; f[20] = 0x11;
				f[21] = 0x05; /* Auth */
				f[22] = 0x02; /* Auth Response */
				put_be16(f + 23, 37);
				f[25] = 0x01; /* LOID + Password */
				size_t ll = strlen(g.cfg.loid);
				if (ll > 24) ll = 24;
				memcpy(f + 26, g.cfg.loid, ll);
				size_t pl = strlen(g.cfg.passwd);
				if (pl > 12) pl = 12;
				memcpy(f + 50, g.cfg.passwd, pl);
				send_pon_pkt(CA_PKT_TYPE_OAM, f, 64);
				pthread_mutex_lock(&g.lock);
				strcpy(g.loid_auth, "Sent");
				log_event_locked("10G-EPON CTC LOID Auth Response sent");
				pthread_mutex_unlock(&g.lock);
			} else if (auth_code == 0x03) {
				pthread_mutex_lock(&g.lock);
				strcpy(g.loid_auth, "Success");
				log_event_locked("10G-EPON CTC LOID Auth SUCCESS");
				pthread_mutex_unlock(&g.lock);
			} else if (auth_code == 0x04) {
				pthread_mutex_lock(&g.lock);
				strcpy(g.loid_auth, "Failed");
				log_event_locked("10G-EPON CTC LOID Auth FAILED");
				pthread_mutex_unlock(&g.lock);
			}
		} else {
			char ev[96];
			snprintf(ev, sizeof(ev), "10G-EPON CTC OAM RX op=0x%02x len=%u", ext_op, rx_len);
			log_event(ev);
		}
	}
}

static uint32_t sdk_rx_callback(uint32_t dev, void *pkt_ptr, void *cookie)
{
	(void)dev;
	(void)cookie;
	if (!pkt_ptr) return 0;

	uint8_t *pkt = (uint8_t *)pkt_ptr;
	struct ca_pkt_block *blk = *(struct ca_pkt_block **)(pkt + 0);
	uint32_t pkt_type = *(uint32_t *)(pkt + 68);
	if (!blk || !blk->data || blk->len == 0)
		return 0;

	pthread_mutex_lock(&g.lock);
	g.rx_frames++;
	g.last_rx_ts = time(NULL);
	pthread_mutex_unlock(&g.lock);

	if (pkt_type == CA_PKT_TYPE_OMCI || !g.is_epon)
		handle_omci_rx(blk->data, blk->len);
	else
		handle_epon_oam_rx(blk->data, blk->len);

	return 0;
}

static void write_status_json(void)
{
	mkdir("/var/run/saturn-pon", 0755);
	FILE *f = fopen(STATUS_JSON_TMP, "w");
	if (!f) return;

	pthread_mutex_lock(&g.lock);
	fprintf(f, "{\n");
	fprintf(f, "  \"running\": true,\n");
	fprintf(f, "  \"protocol\": \"%s\",\n", g.is_epon ? "10G-EPON CTC OAM" : "G.988 OMCI");
	fprintf(f, "  \"pon_mac_mode\": %d,\n", g.cfg.pon_mac_mode);
	fprintf(f, "  \"rx_registered\": %s,\n", g.rx_registered ? "true" : "false");
	fprintf(f, "  \"rx_frames\": %u,\n", g.rx_frames);
	fprintf(f, "  \"tx_frames\": %u,\n", g.tx_frames);
	fprintf(f, "  \"rx_errors\": %u,\n", g.rx_errors);
	fprintf(f, "  \"mib_resets\": %u,\n", g.mib_resets);
	fprintf(f, "  \"mib_sync\": %u,\n", g.mib_sync);
	fprintf(f, "  \"gem_count\": %u,\n", g.gem_count);
	fprintf(f, "  \"tcont_count\": %u,\n", g.tcont_count);
	fprintf(f, "  \"vlan_count\": %u,\n", g.vlan_count);
	fprintf(f, "  \"oam_state\": \"%s\",\n", g.oam_state);
	fprintf(f, "  \"loid_auth\": \"%s\",\n", g.loid_auth);
	fprintf(f, "  \"uptime_s\": %ld,\n", (long)(time(NULL) - g.start_ts));
	fprintf(f, "  \"last_rx_ts\": %ld,\n", (long)g.last_rx_ts);
	fprintf(f, "  \"events\": [");
	int start = (g.ev_count < MAX_EVENTS) ? 0 : g.ev_head;
	for (int i = 0; i < g.ev_count; i++) {
		int idx = (start + i) % MAX_EVENTS;
		fprintf(f, "%s\"%s\"", i ? ", " : "", g.events[idx]);
	}
	fprintf(f, "]\n}\n");
	pthread_mutex_unlock(&g.lock);

	fclose(f);
	rename(STATUS_JSON_TMP, STATUS_JSON_PATH);
}

static void on_sig(int sig)
{
	(void)sig;
	g.running = 0;
}

int main(void)
{
	memset(&g, 0, sizeof(g));
	g.native_fd = -1;
	pthread_mutex_init(&g.lock, NULL);
	g.running = 1;
	g.start_ts = time(NULL);
	strcpy(g.oam_state, "WAIT_LINK");
	strcpy(g.loid_auth, "Idle");

	openlog("saturn-pond", LOG_PID, LOG_DAEMON);
	signal(SIGINT, on_sig);
	signal(SIGTERM, on_sig);
	signal(SIGPIPE, SIG_IGN);

	load_scfg(&g.cfg);
	g.is_epon = (g.cfg.pon_mac_mode >= 0 && g.cfg.pon_mac_mode <= 2) ? 1 : 0;

	/* Prefer native Linux 6.18 /dev/saturn_omci over legacy 4.14 libca-sdk.so */
	struct stat st;
	if (stat(SATURN_OMCI_DEV, &st) == 0) {
		if (g.is_epon) {
			execl("/usr/sbin/oamd", "oamd", (char *)NULL);
			return 1;
		}
		g.native_fd = open(SATURN_OMCI_DEV, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (g.native_fd < 0) {
			syslog(LOG_ERR, "open %s failed: %s", SATURN_OMCI_DEV, strerror(errno));
			return 1;
		}
		g.rx_registered = 1;
		log_event(g.is_epon
			  ? "Native 6.18 10G-EPON CTC OAM active (/dev/saturn_omci)"
			  : "Native 6.18 G.988 OMCI active (/dev/saturn_omci)");
		write_status_json();

		uint8_t rxbuf[2048];
		time_t last_flush = time(NULL);
		while (g.running) {
			struct pollfd pfd = { .fd = g.native_fd, .events = POLLIN };
			int rc = poll(&pfd, 1, 2000);
			if (rc > 0 && (pfd.revents & POLLIN)) {
				ssize_t n = read(g.native_fd, rxbuf, sizeof(rxbuf));
				if (n > 0) {
					pthread_mutex_lock(&g.lock);
					g.rx_frames++;
					g.last_rx_ts = time(NULL);
					pthread_mutex_unlock(&g.lock);
					if (g.is_epon)
						handle_epon_oam_rx(rxbuf, (uint32_t)n);
					else
						handle_omci_rx(rxbuf, (uint32_t)n);
				}
			}
			time_t now = time(NULL);
			if (now - last_flush >= 2) {
				write_status_json();
				last_flush = now;
			}
		}
		close(g.native_fd);
		closelog();
		return 0;
	}

	if (!dlopen("/usr/lib/libnl-3.so.200", RTLD_NOW | RTLD_GLOBAL)) {
		syslog(LOG_ERR, "dlopen libnl-3 failed: %s", dlerror());
		return 1;
	}
	if (!dlopen("/lib/libca-plat-user.so", RTLD_NOW | RTLD_GLOBAL)) {
		syslog(LOG_ERR, "dlopen libca-plat-user failed: %s", dlerror());
		return 1;
	}
	g.sdk_h = dlopen("/lib/libca-sdk.so", RTLD_NOW);
	if (!g.sdk_h) {
		syslog(LOG_ERR, "dlopen libca-sdk failed: %s", dlerror());
		return 1;
	}

	g.sp_set         = dlsym(g.sdk_h, "ca_special_packet_set");
	g.rx_reg         = dlsym(g.sdk_h, "ca_rx_register");
	g.rx_unreg       = dlsym(g.sdk_h, "ca_rx_unregister");
	g.tx             = dlsym(g.sdk_h, "ca_tx");
	g.vlan_create    = dlsym(g.sdk_h, "ca_l2_vlan_create");
	g.omci_mic       = dlsym(g.sdk_h, "ca_generate_omci_mic");
	g.epon_link_get  = dlsym(g.sdk_h, "ca_epon_port_link_status_get");
	g.gpon_state_get = dlsym(g.sdk_h, "ca_gpon_port_onu_state_get");
	g.omci_pid_get   = dlsym(g.sdk_h, "ca_gpon_port_omci_port_id_get");

	ca_u8_set_fn  port_en_set = dlsym(g.sdk_h, "ca_port_enable_set");
	ca_u32_set_fn laser_set   = dlsym(g.sdk_h, g.is_epon ? "ca_epon_port_laser_mode_set" : "ca_gpon_port_laser_mode_set");
	ca_tx_en_fn   laser_tx    = dlsym(g.sdk_h, "ca_pon_laser_tx_set");

	uint8_t opt[32];
	memset(opt, 0, sizeof(opt));

	if (g.is_epon) {
		if (g.sp_set)
			g.sp_set(0, CA_PORT_PON_7, CA_PKT_TYPE_OAM, 1, CA_PORT_CPU_0, 7, opt);
		if (g.rx_reg && g.rx_reg(0, CA_PKT_TYPE_OAM, sdk_rx_callback, 0, NULL, 0) == 0) {
			g.rx_registered = 1;
			log_event("10G-EPON CTC OAM RX registered (CA_PKT_TYPE_OAM=2)");
		}
		if (port_en_set) port_en_set(0, 0x00010007u, 1);
		if (laser_set)   laser_set(0, 7, 0);
		if (laser_tx)    laser_tx(0, 1);
	} else {
		if (g.sp_set) {
			g.sp_set(0, CA_PORT_OMCI_SRC, CA_PKT_TYPE_OMCI, 1, CA_PORT_CPU_0, 7, opt);
			g.sp_set(0, CA_PORT_PON_7, CA_PKT_TYPE_OMCI, 1, CA_PORT_CPU_0, 7, opt);
		}
		if (g.rx_reg && g.rx_reg(0, CA_PKT_TYPE_OMCI, sdk_rx_callback, 0, NULL, 0) == 0) {
			g.rx_registered = 1;
			log_event("G.988 OMCI RX registered (CA_PKT_TYPE_OMCI=5)");
		}
		if (port_en_set) port_en_set(0, 0x00020007u, 1);
		if (laser_set)   laser_set(0, 7, 0);
		if (laser_tx)    laser_tx(0, 1);
	}

	write_status_json();

	while (g.running) {
		sleep(2);
		write_status_json();
	}

	if (g.rx_registered && g.rx_unreg) {
		g.rx_unreg(0, g.is_epon ? CA_PKT_TYPE_OAM : CA_PKT_TYPE_OMCI, sdk_rx_callback, 0);
	}
	closelog();
	return 0;
}
