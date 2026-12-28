/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TR069D_H
#define TR069D_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define TR069_MAX_WAN_DEVS      16
#define TR069_MAX_WAN_CONNS     4
#define TR069_MAX_EVENTS        8
#define TR069_MAX_PARAMS        64
#define TR069_HTTP_BUF_MAX      (128 * 1024)

#define TR069_STATUS_JSON       "/var/run/omci-ng/tr069.json"
#define TR069_STATE_DIR         "/etc/tr069"
#define TR069_REBOOT_KEY_FILE   "/etc/tr069/reboot_key"
#define TR069_BOOTSTRAP_FILE    "/etc/tr069/bootstrapped"
#define TR069_WAN_CACHE_FILE    "/etc/tr069/wan_table.json"

struct tr069_config {
	bool enabled;
	char profile[16];          /* ct | cu | cmcc | generic */
	char ifname[32];           /* default: pon_mgmt */
	char source_ip[64];        /* IPv4 address of ifname, refreshed by dm */
	char acs_url[256];
	char acs_user[64];
	char acs_pass[64];
	char conn_req_user[64];
	char conn_req_pass[64];
	char conn_req_path[64];
	uint16_t conn_req_port;    /* default: 7547 */
	uint32_t periodic_interval;/* default: 43200 */
	bool periodic_enable;
	bool tls_insecure;
	bool auto_apply_vlan;      /* auto apply ACS VLAN table to gpon.onu */
	bool allow_reboot;         /* allow ACS Reboot RPC */
	bool dry_run;              /* test mode: don't call reboot() or config_onu */
	bool debug;                /* dump full SOAP TX/RX payloads to stderr */
	char state_dir[128];       /* override TR069_STATE_DIR for host tests */
	char status_json[128];     /* override TR069_STATUS_JSON for host tests */

	/* Device identity overrides (auto-populated from gpon UCI if empty) */
	char manufacturer[64];
	char oui[16];
	char product_class[64];
	char serial_number[64];
	char hw_version[64];
	char sw_version[64];
	char loid[64];
	char loid_pass[64];
	char parameter_key[64];
	char provisioning_code[64];

	/* STUN / UDPConnectionRequest (NAT traversal) */
	bool stun_enable;
	char stun_server[128];
	uint16_t stun_port;
	char stun_user[64];
	char stun_pass[64];
};

struct tr069_ping_diag {
	char state[32];         /* None | Requested | Complete | Error_* */
	char iface[64];
	char host[128];
	uint32_t reps;
	uint32_t timeout_ms;
	uint32_t block_size;
	uint32_t dscp;
	uint32_t success_cnt;
	uint32_t failure_cnt;
	uint32_t avg_ms;
	uint32_t min_ms;
	uint32_t max_ms;
	bool pending;
};

struct tr069_trace_diag {
	char state[32];
	char iface[64];
	char host[128];
	uint32_t tries;
	uint32_t timeout_ms;
	uint32_t max_hops;
	uint32_t resp_ms;
	uint32_t hop_cnt;
	bool pending;
};

struct tr069_voip_cfg {
	bool enable;
	bool line_enable;
	char proxy_server[128];
	uint16_t proxy_port;
	char registrar_server[128];
	uint16_t registrar_port;
	char outbound_proxy[128];
	uint16_t outbound_port;
	char domain[128];
	char directory_number[64];
	char auth_user[64];
	char auth_pass[64];
	bool dirty;

	/* H.248 / Megaco provisioning (X_CT-COM_H248 / X_CU_H248) */
	char h248_mgc[128];
	uint16_t h248_mgc_port;
	char h248_mgc_bak[128];
	uint16_t h248_mgc_bak_port;
	char h248_mid[128];
	char h248_term[64];
	char h248_rtp_prefix[32];
	bool h248_dirty;
};

struct tr069_wan_conn {
	bool in_use;
	bool is_ppp;               /* false = WANIPConnection, true = WANPPPConnection */
	uint32_t inst_id;
	bool enable;
	char name[64];
	char conn_type[32];        /* IP_Routed, PPPoE_Bridged, IP_Bridged */
	char addr_type[16];        /* DHCP, Static */
	char service_list[64];     /* TR069, INTERNET, OTHER, IPTV, VOIP */
	char vlan_mode[24];        /* TAG, UNTAG, TRANSPARENT */
	int32_t vlan_id;           /* -1 = unset, 0..4094 */
	int8_t pcp;                /* -1 = unset, 0..7 */
	int32_t mcast_vlan;        /* -1 = unset, 0..4094 */
	bool nat_enabled;
	char username[64];
	char password[64];
	char lan_interface[128];
	char external_ip[64];
	char mac_addr[32];
};

struct tr069_wan_dev {
	bool in_use;
	uint32_t inst_id;
	/* Link-level VLAN config (X_CT-COM_WANGponLinkConfig / WANEponLinkConfig) */
	bool link_enable;
	int32_t link_vlan;         /* -1 = unset */
	int8_t link_pcp;           /* -1 = unset */
	int32_t link_mode;         /* 2 = TAG */
	struct tr069_wan_conn conns[TR069_MAX_WAN_CONNS];
};

struct tr069_optical_info {
	bool valid;
	int ploam_state;
	double temp_c;
	double vcc_v;
	double bias_ma;
	double tx_mw;
	double rx_mw;
	uint16_t raw[5];
};

struct tr069_event {
	char code[64];
	char cmd_key[64];
};

struct tr069_runtime {
	struct tr069_config cfg;
	struct tr069_wan_dev wan_devs[TR069_MAX_WAN_DEVS];
	struct tr069_optical_info optic;
	struct tr069_voip_cfg voip;
	struct tr069_ping_diag ping;
	struct tr069_trace_diag trace;

	/* Local management interface info */
	char local_ip[64];
	char local_mac[32];
	char conn_req_url[160];
	char udp_cr_addr[96];
	bool nat_detected;

	/* UserInfo registration state (X_CT-COM_UserInfo) */
	int userinfo_status;       /* 0 = success, 99 = unregistered */
	int userinfo_result;       /* 1 = service provisioned, 99 = none */

	/* Session / status tracking */
	bool online;
	time_t last_inform_ts;
	time_t next_inform_ts;
	char last_inform_event[64];
	char last_result[128];
	char last_rpc[64];
	uint32_t inform_ok_cnt;
	uint32_t inform_err_cnt;
	uint32_t wan_updates_cnt;
	bool wan_dirty;
	bool mgmt_dirty;
	bool reboot_pending;
	char reboot_cmd_key[64];
	uint32_t retry_count;
};

/* Logging */
void tr069_log(const char *level, const char *fmt, ...);

/* MD5 (md5.c) */
void tr069_md5_hex(const void *data, size_t len, char out_hex[33]);

/* HTTP client (http_client.c) */
struct tr069_http_conn {
	int fd;
	void *tls;                 /* mbedTLS context when is_https == true */
	bool is_https;
	char host[128];
	uint16_t port;
	char path[256];
	char cookie[256];
	/* Digest auth challenge state */
	bool digest_valid;
	char realm[128];
	char nonce[128];
	char qop[32];
	char opaque[128];
	uint32_t nc;
	bool use_basic;
};

void tr069_http_init(struct tr069_http_conn *c);
void tr069_http_close(struct tr069_http_conn *c);
int tr069_http_post_soap(struct tr069_http_conn *c,
			 const struct tr069_config *cfg,
			 const char *soap_body, size_t body_len,
			 int *http_status,
			 char *resp_buf, size_t resp_cap, size_t *resp_len);

/* ConnectionRequest server & STUN UDP CR (conn_req.c) */
int tr069_conn_req_open(const char *ifname, uint16_t port);
/* Returns 1 if valid authenticated ConnectionRequest received, 0 otherwise */
int tr069_conn_req_handle(int listen_fd, const struct tr069_runtime *rt);
int tr069_stun_open(const char *ifname, const char *source_ip);
void tr069_stun_send_bind(int fd, const struct tr069_config *cfg);
/* Returns 1 if UDPConnectionRequest received, 0 otherwise (also parses STUN reply) */
int tr069_stun_handle(int fd, struct tr069_runtime *rt);

/* Diagnostics execution (vlan_apply.c) */
void tr069_run_diagnostics(struct tr069_runtime *rt);

/* Data model (dm.c) */
void tr069_dm_init(struct tr069_runtime *rt);
void tr069_dm_refresh_system(struct tr069_runtime *rt);
int tr069_dm_get_param(struct tr069_runtime *rt, const char *name,
		       char *val, size_t val_sz, const char **xsd_type);
int tr069_dm_set_param(struct tr069_runtime *rt, const char *name,
		       const char *val);
int tr069_dm_add_object(struct tr069_runtime *rt, const char *obj_name,
			uint32_t *out_inst);
int tr069_dm_del_object(struct tr069_runtime *rt, const char *obj_name);
int tr069_dm_list_names(struct tr069_runtime *rt, const char *prefix,
			bool next_level,
			void (*cb)(const char *name, bool writable, void *ctx),
			void *ctx);
int tr069_dm_list_values(struct tr069_runtime *rt, const char *prefix,
			 void (*cb)(const char *name, const char *val,
				    const char *xsd_type, void *ctx),
			 void *ctx);

/* SOAP / CWMP XML (soap.c) */
int tr069_soap_build_inform(struct tr069_runtime *rt,
			    const struct tr069_event *events, int nevents,
			    const char *cwmp_id,
			    char *out, size_t out_cap);
int tr069_soap_dispatch_acs_rpc(struct tr069_runtime *rt,
				const char *xml, size_t xml_len,
				char *resp, size_t resp_cap, size_t *resp_len);
bool tr069_soap_is_inform_response(const char *xml);

/* VLAN table & VoIP persistence / UCI apply (vlan_apply.c) */
void tr069_status_write(const struct tr069_runtime *rt);
int tr069_wan_apply(struct tr069_runtime *rt);
int tr069_voip_apply(struct tr069_runtime *rt);
int tr069_mgmt_persist(struct tr069_runtime *rt);

#endif /* TR069D_H */
