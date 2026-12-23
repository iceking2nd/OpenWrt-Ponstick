/* SPDX-License-Identifier: GPL-2.0-only */
#include "tr069d.h"

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef HAVE_UCI
#include <uci.h>
#endif

static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_trigger_inform = 0;
static volatile sig_atomic_t g_trigger_apply = 0;

void tr069_log(const char *level, const char *fmt, ...)
{
	time_t now = time(NULL);
	struct tm tm;
	localtime_r(&now, &tm);
	char ts[32];
	strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm);
	fprintf(stderr, "%s [tr069d] [%s] ", ts, level);
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	fflush(stderr);
}

static void on_signal(int sig)
{
	if (sig == SIGINT || sig == SIGTERM)
		g_stop = 1;
	else if (sig == SIGUSR1)
		g_trigger_inform = 1;
	else if (sig == SIGUSR2)
		g_trigger_apply = 1;
}

static void state_path(const struct tr069_config *cfg, const char *name,
		       char *out, size_t sz)
{
	const char *dir = cfg->state_dir[0] ? cfg->state_dir : TR069_STATE_DIR;
	snprintf(out, sz, "%s/%s", dir, name);
}

static bool read_small_file(const char *path, char *out, size_t sz)
{
	FILE *f = fopen(path, "r");
	if (!f)
		return false;
	size_t n = fread(out, 1, sz - 1, f);
	fclose(f);
	out[n] = '\0';
	while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r'))
		out[--n] = '\0';
	return true;
}

static void write_small_file(const char *path, const char *val)
{
	FILE *f = fopen(path, "w");
	if (!f)
		return;
	fprintf(f, "%s\n", val ? val : "");
	fclose(f);
}

static void cfg_defaults(struct tr069_config *c)
{
	memset(c, 0, sizeof(*c));
	c->enabled = false;
	snprintf(c->profile, sizeof(c->profile), "ct");
	snprintf(c->ifname, sizeof(c->ifname), "pon_mgmt");
	snprintf(c->conn_req_path, sizeof(c->conn_req_path), "/tr069");
	c->conn_req_port = 7547;
	c->periodic_interval = 43200;
	c->periodic_enable = true;
	c->tls_insecure = true;
	c->auto_apply_vlan = true;
	c->allow_reboot = true;
	snprintf(c->manufacturer, sizeof(c->manufacturer), "Huawei");
	snprintf(c->oui, sizeof(c->oui), "00259E");
	snprintf(c->product_class, sizeof(c->product_class), "SFP-ONU");
	snprintf(c->serial_number, sizeof(c->serial_number), "000000000000");
	snprintf(c->hw_version, sizeof(c->hw_version), "1.0");
	snprintf(c->sw_version, sizeof(c->sw_version), "V5R021C00S050");
}

#ifdef HAVE_UCI
static void uci_get_str(struct uci_context *ctx, const char *pkg,
			const char *sec, const char *opt,
			char *out, size_t sz)
{
	struct uci_ptr ptr = { 0 };
	char spec[128];
	snprintf(spec, sizeof(spec), "%s.%s.%s", pkg, sec, opt);
	if (uci_lookup_ptr(ctx, &ptr, spec, true) == UCI_OK &&
	    ptr.o && ptr.o->type == UCI_TYPE_STRING && ptr.o->v.string[0]) {
		snprintf(out, sz, "%s", ptr.o->v.string);
	}
}

static bool uci_get_bool(struct uci_context *ctx, const char *pkg,
			 const char *sec, const char *opt, bool def)
{
	char v[16] = "";
	uci_get_str(ctx, pkg, sec, opt, v, sizeof(v));
	if (!v[0])
		return def;
	return strcmp(v, "1") == 0 || strcasecmp(v, "true") == 0;
}

static void load_uci_config(struct tr069_config *c)
{
	struct uci_context *ctx = uci_alloc_context();
	if (!ctx)
		return;

	/* Inherit ONU identity from gpon.onu */
	uci_get_str(ctx, "gpon", "onu", "vendor_id", c->manufacturer, sizeof(c->manufacturer));
	uci_get_str(ctx, "gpon", "onu", "equipment_id", c->product_class, sizeof(c->product_class));
	uci_get_str(ctx, "gpon", "onu", "nSerial", c->serial_number, sizeof(c->serial_number));
	uci_get_str(ctx, "gpon", "onu", "ont_version", c->hw_version, sizeof(c->hw_version));
	uci_get_str(ctx, "gpon", "onu", "omcid_version", c->sw_version, sizeof(c->sw_version));
	uci_get_str(ctx, "gpon", "onu", "omci_loid", c->loid, sizeof(c->loid));
	uci_get_str(ctx, "gpon", "onu", "omci_lpwd", c->loid_pass, sizeof(c->loid_pass));

	/* Load tr069.main overrides */
	c->enabled = uci_get_bool(ctx, "tr069", "main", "enabled", c->enabled);
	uci_get_str(ctx, "tr069", "main", "profile", c->profile, sizeof(c->profile));
	uci_get_str(ctx, "tr069", "main", "ifname", c->ifname, sizeof(c->ifname));
	uci_get_str(ctx, "tr069", "main", "acs_url", c->acs_url, sizeof(c->acs_url));
	uci_get_str(ctx, "tr069", "main", "acs_user", c->acs_user, sizeof(c->acs_user));
	uci_get_str(ctx, "tr069", "main", "acs_pass", c->acs_pass, sizeof(c->acs_pass));
	uci_get_str(ctx, "tr069", "main", "conn_req_user", c->conn_req_user, sizeof(c->conn_req_user));
	uci_get_str(ctx, "tr069", "main", "conn_req_pass", c->conn_req_pass, sizeof(c->conn_req_pass));
	uci_get_str(ctx, "tr069", "main", "conn_req_path", c->conn_req_path, sizeof(c->conn_req_path));
	char num[32] = "";
	uci_get_str(ctx, "tr069", "main", "conn_req_port", num, sizeof(num));
	if (num[0])
		c->conn_req_port = (uint16_t)atoi(num);
	num[0] = '\0';
	uci_get_str(ctx, "tr069", "main", "periodic_interval", num, sizeof(num));
	if (num[0])
		c->periodic_interval = (uint32_t)strtoul(num, NULL, 10);
	c->periodic_enable = uci_get_bool(ctx, "tr069", "main", "periodic_enable", c->periodic_enable);
	c->stun_enable = uci_get_bool(ctx, "tr069", "main", "stun_enable", false);
	uci_get_str(ctx, "tr069", "main", "stun_server", c->stun_server, sizeof(c->stun_server));
	num[0] = '\0';
	uci_get_str(ctx, "tr069", "main", "stun_port", num, sizeof(num));
	if (num[0])
		c->stun_port = (uint16_t)atoi(num);
	c->tls_insecure = uci_get_bool(ctx, "tr069", "main", "tls_insecure", c->tls_insecure);
	c->auto_apply_vlan = uci_get_bool(ctx, "tr069", "main", "auto_apply_vlan", c->auto_apply_vlan);
	c->allow_reboot = uci_get_bool(ctx, "tr069", "main", "allow_reboot", c->allow_reboot);

	uci_get_str(ctx, "tr069", "main", "manufacturer", c->manufacturer, sizeof(c->manufacturer));
	uci_get_str(ctx, "tr069", "main", "oui", c->oui, sizeof(c->oui));
	uci_get_str(ctx, "tr069", "main", "product_class", c->product_class, sizeof(c->product_class));
	uci_get_str(ctx, "tr069", "main", "serial_number", c->serial_number, sizeof(c->serial_number));

	uci_free_context(ctx);
}

static void load_uci_voip(struct tr069_voip_cfg *v)
{
	struct uci_context *ctx = uci_alloc_context();
	if (!ctx)
		return;
	v->enable = uci_get_bool(ctx, "pon_voip", "main", "enabled", false);
	v->line_enable = v->enable;
	uci_get_str(ctx, "pon_voip", "main", "sip_proxy", v->proxy_server, sizeof(v->proxy_server));
	char num[16] = "";
	uci_get_str(ctx, "pon_voip", "main", "sip_proxy_port", num, sizeof(num));
	v->proxy_port = num[0] ? (uint16_t)atoi(num) : 5060;
	uci_get_str(ctx, "pon_voip", "main", "sip_domain", v->domain, sizeof(v->domain));
	uci_get_str(ctx, "pon_voip", "main", "ims_user", v->directory_number, sizeof(v->directory_number));
	uci_get_str(ctx, "pon_voip", "main", "ims_auth_user", v->auth_user, sizeof(v->auth_user));
	uci_get_str(ctx, "pon_voip", "main", "ims_pass", v->auth_pass, sizeof(v->auth_pass));
	uci_free_context(ctx);
}
#endif

static int run_cwmp_session(struct tr069_runtime *rt,
			    const struct tr069_event *events, int nevents)
{
	/* Always refresh live interface IP/MAC/ConnectionRequestURL & DDM */
	tr069_dm_refresh_system(rt);

	if (!rt->cfg.acs_url[0]) {
		char opt43_url[256] = "";
		if (read_small_file("/var/run/omci-ng/tr069_opt43_url",
				    opt43_url, sizeof(opt43_url)) &&
		    opt43_url[0]) {
			snprintf(rt->cfg.acs_url, sizeof(rt->cfg.acs_url),
				 "%s", opt43_url);
			tr069_log("INFO", "Using DHCP Option 43 ACS URL: %s",
				  rt->cfg.acs_url);
		}
	}
	if (!rt->cfg.provisioning_code[0]) {
		char opt43_prov[64] = "";
		if (read_small_file("/var/run/omci-ng/tr069_opt43_provcode",
				    opt43_prov, sizeof(opt43_prov)) &&
		    opt43_prov[0]) {
			snprintf(rt->cfg.provisioning_code,
				 sizeof(rt->cfg.provisioning_code), "%s",
				 opt43_prov);
			tr069_log("INFO", "Using DHCP Option 43 ProvisioningCode: %s",
				  rt->cfg.provisioning_code);
		}
	}
	if (!rt->cfg.acs_url[0]) {
		snprintf(rt->last_result, sizeof(rt->last_result), "no_acs_url");
		tr069_status_write(rt);
		return -1;
	}

	char *tx_buf = malloc(TR069_HTTP_BUF_MAX);
	char *rx_buf = malloc(TR069_HTTP_BUF_MAX);
	if (!tx_buf || !rx_buf) {
		free(tx_buf);
		free(rx_buf);
		return -1;
	}

	struct tr069_http_conn http;
	tr069_http_init(&http);

	char cwmp_id[32];
	snprintf(cwmp_id, sizeof(cwmp_id), "%lu", (unsigned long)time(NULL));

	int tx_len = tr069_soap_build_inform(rt, events, nevents, cwmp_id,
					     tx_buf, TR069_HTTP_BUF_MAX);
	int status = 0;
	size_t rx_len = 0;

	snprintf(rt->last_inform_event, sizeof(rt->last_inform_event), "%s",
		 nevents > 0 ? events[0].code : "");

	tr069_log("INFO", "Sending Inform (%s) to %s",
		  rt->last_inform_event, rt->cfg.acs_url);
	if (rt->cfg.debug)
		tr069_log("DBG", "<<< Inform TX (%d bytes):\n%.*s", tx_len, tx_len, tx_buf);

	int rc = tr069_http_post_soap(&http, &rt->cfg, tx_buf, (size_t)tx_len,
				      &status, rx_buf, TR069_HTTP_BUF_MAX,
				      &rx_len);
	if (rt->cfg.debug)
		tr069_log("DBG", ">>> Inform RX (rc=%d http=%d %zu bytes):\n%.*s",
			  rc, status, rx_len, (int)rx_len, rx_buf);
	if (rc != 0 || status != 200 || !tr069_soap_is_inform_response(rx_buf)) {
		tr069_log("ERR", "Inform failed (rc=%d http=%d)", rc, status);
		rt->online = false;
		rt->inform_err_cnt++;
		snprintf(rt->last_result, sizeof(rt->last_result),
			 "inform_failed_http_%d", status);
		tr069_http_close(&http);
		free(tx_buf);
		free(rx_buf);
		tr069_status_write(rt);
		return -1;
	}

	rt->online = true;
	rt->last_inform_ts = time(NULL);
	rt->inform_ok_cnt++;
	rt->retry_count = 0;
	snprintf(rt->last_result, sizeof(rt->last_result), "ok");

	/* Clear pending bootstrap / reboot flags once InformResponse is received */
	char path[192];
	state_path(&rt->cfg, "bootstrapped", path, sizeof(path));
	write_small_file(path, rt->cfg.acs_url);
	state_path(&rt->cfg, "reboot_key", path, sizeof(path));
	unlink(path);

	/* Empty POST to let ACS send queued RPCs (AddObject/SetParameterValues/GetParameterValues/Reboot) */
	size_t next_tx_len = 0;
	for (int turn = 0; turn < 32; turn++) {
		status = 0;
		rx_len = 0;
		rc = tr069_http_post_soap(&http, &rt->cfg, tx_buf, next_tx_len,
					  &status, rx_buf, TR069_HTTP_BUF_MAX,
					  &rx_len);
		if (rc != 0) {
			tr069_log("WARN", "Session turn %d transport ended", turn);
			break;
		}
		if (status == 204 || rx_len == 0) {
			tr069_log("INFO", "CWMP session completed cleanly (%d RPC turns)", turn);
			break;
		}
		if (status != 200) {
			tr069_log("WARN", "Unexpected HTTP %d during RPC loop", status);
			break;
		}
		if (rt->cfg.debug)
			tr069_log("DBG", ">>> RPC turn %d RX (%zu bytes):\n%.*s",
				  turn, rx_len, (int)rx_len, rx_buf);
		if (tr069_soap_dispatch_acs_rpc(rt, rx_buf, rx_len, tx_buf,
						TR069_HTTP_BUF_MAX,
						&next_tx_len) != 0)
			break;
		if (rt->cfg.debug)
			tr069_log("DBG", "<<< RPC turn %d TX (%zu bytes):\n%.*s",
				  turn, next_tx_len, (int)next_tx_len, tx_buf);
	}

	tr069_http_close(&http);
	free(tx_buf);
	free(rx_buf);

	if (rt->wan_dirty) {
		rt->wan_dirty = false;
		tr069_wan_apply(rt);
	}
	if (rt->voip.dirty || rt->voip.h248_dirty) {
		rt->voip.dirty = false;
		tr069_voip_apply(rt);
	}
	if (rt->mgmt_dirty) {
		rt->mgmt_dirty = false;
		tr069_mgmt_persist(rt);
	}
	rt->next_inform_ts = rt->cfg.periodic_enable ?
			     (time(NULL) + (time_t)rt->cfg.periodic_interval) : 0;
	tr069_status_write(rt);

	if (rt->reboot_pending) {
		state_path(&rt->cfg, "reboot_key", path, sizeof(path));
		write_small_file(path, rt->reboot_cmd_key);
		tr069_status_write(rt);
		if (rt->cfg.dry_run) {
			tr069_log("INFO", "[dry-run] Would execute reboot (cmd_key='%s')",
				  rt->reboot_cmd_key);
			rt->reboot_pending = false;
		} else {
			tr069_log("INFO", "Executing ACS-requested reboot...");
			sync();
			(void)system("/sbin/reboot");
			sleep(5);
		}
	}

	return 0;
}

int main(int argc, char **argv)
{
	struct tr069_runtime rt;
	memset(&rt, 0, sizeof(rt));
	cfg_defaults(&rt.cfg);
#ifdef HAVE_UCI
	load_uci_config(&rt.cfg);
	load_uci_voip(&rt.voip);
#endif

	bool oneshot = false;
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--acs-url") == 0 && i + 1 < argc)
			snprintf(rt.cfg.acs_url, sizeof(rt.cfg.acs_url), "%s", argv[++i]);
		else if (strcmp(argv[i], "--acs-user") == 0 && i + 1 < argc)
			snprintf(rt.cfg.acs_user, sizeof(rt.cfg.acs_user), "%s", argv[++i]);
		else if (strcmp(argv[i], "--acs-pass") == 0 && i + 1 < argc)
			snprintf(rt.cfg.acs_pass, sizeof(rt.cfg.acs_pass), "%s", argv[++i]);
		else if (strcmp(argv[i], "--ifname") == 0 && i + 1 < argc)
			snprintf(rt.cfg.ifname, sizeof(rt.cfg.ifname), "%s", argv[++i]);
		else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc)
			rt.cfg.conn_req_port = (uint16_t)atoi(argv[++i]);
		else if (strcmp(argv[i], "--conn-user") == 0 && i + 1 < argc)
			snprintf(rt.cfg.conn_req_user, sizeof(rt.cfg.conn_req_user), "%s", argv[++i]);
		else if (strcmp(argv[i], "--conn-pass") == 0 && i + 1 < argc)
			snprintf(rt.cfg.conn_req_pass, sizeof(rt.cfg.conn_req_pass), "%s", argv[++i]);
		else if (strcmp(argv[i], "--loid") == 0 && i + 1 < argc)
			snprintf(rt.cfg.loid, sizeof(rt.cfg.loid), "%s", argv[++i]);
		else if (strcmp(argv[i], "--state-dir") == 0 && i + 1 < argc)
			snprintf(rt.cfg.state_dir, sizeof(rt.cfg.state_dir), "%s", argv[++i]);
		else if (strcmp(argv[i], "--status-json") == 0 && i + 1 < argc)
			snprintf(rt.cfg.status_json, sizeof(rt.cfg.status_json), "%s", argv[++i]);
		else if (strcmp(argv[i], "--dry-run") == 0)
			rt.cfg.dry_run = true;
		else if (strcmp(argv[i], "--debug") == 0)
			rt.cfg.debug = true;
		else if (strcmp(argv[i], "--oneshot") == 0)
			oneshot = true;
		else if (strcmp(argv[i], "--enable") == 0)
			rt.cfg.enabled = true;
	}

	if (!rt.cfg.enabled && !oneshot) {
		tr069_log("INFO", "tr069d disabled in UCI; exiting");
		return 0;
	}

	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGUSR1, on_signal);
	signal(SIGUSR2, on_signal);
	signal(SIGPIPE, SIG_IGN);

	const char *sdir = rt.cfg.state_dir[0] ? rt.cfg.state_dir : TR069_STATE_DIR;
	mkdir(sdir, 0755);

	tr069_dm_init(&rt);
	tr069_dm_refresh_system(&rt);

	int cr_fd = tr069_conn_req_open(rt.cfg.ifname, rt.cfg.conn_req_port);
	int stun_fd = (rt.cfg.stun_enable && strcmp(rt.local_ip, "127.0.0.1") != 0) ?
		tr069_stun_open(rt.cfg.ifname, rt.cfg.source_ip) : -1;
	time_t next_stun = 0;

	/* Build initial boot events */
	struct tr069_event evs[4];
	int nev = 0;
	char prev_acs[256] = "", rkey[64] = "", pbuf[192];

	state_path(&rt.cfg, "bootstrapped", pbuf, sizeof(pbuf));
	if (!read_small_file(pbuf, prev_acs, sizeof(prev_acs)) ||
	    strcmp(prev_acs, rt.cfg.acs_url) != 0) {
		snprintf(evs[nev].code, sizeof(evs[nev].code), "0 BOOTSTRAP");
		evs[nev].cmd_key[0] = '\0';
		nev++;
	}
	snprintf(evs[nev].code, sizeof(evs[nev].code), "1 BOOT");
	evs[nev].cmd_key[0] = '\0';
	nev++;

	state_path(&rt.cfg, "reboot_key", pbuf, sizeof(pbuf));
	if (read_small_file(pbuf, rkey, sizeof(rkey))) {
		snprintf(evs[nev].code, sizeof(evs[nev].code), "M Reboot");
		snprintf(evs[nev].cmd_key, sizeof(evs[nev].cmd_key), "%s", rkey);
		nev++;
	}
	if (strcmp(rt.cfg.profile, "ct") == 0 && rt.cfg.loid[0]) {
		snprintf(evs[nev].code, sizeof(evs[nev].code), "X CT-COM BIND");
		evs[nev].cmd_key[0] = '\0';
		nev++;
	} else if (strcmp(rt.cfg.profile, "cu") == 0 && rt.cfg.loid[0]) {
		snprintf(evs[nev].code, sizeof(evs[nev].code), "X CU BIND");
		evs[nev].cmd_key[0] = '\0';
		nev++;
	}

	int rc = run_cwmp_session(&rt, evs, nev);
	if (oneshot) {
		if (cr_fd >= 0)
			close(cr_fd);
		return rc == 0 ? 0 : 1;
	}

	time_t next_periodic = time(NULL) + (time_t)rt.cfg.periodic_interval;
	uint32_t backoff = 10;
	time_t next_retry = (rc == 0) ? 0 : time(NULL) + (time_t)backoff;
	time_t next_ip_check = time(NULL) + 5;
	char last_ip[64];
	snprintf(last_ip, sizeof(last_ip), "%s", rt.local_ip);

	while (!g_stop) {
		struct pollfd pfds[2] = {
			{ .fd = cr_fd,   .events = POLLIN },
			{ .fd = stun_fd, .events = POLLIN },
		};
		int nfds = (stun_fd >= 0) ? 2 : 1;
		int pr = (cr_fd >= 0 || stun_fd >= 0) ? poll(pfds, (nfds_t)nfds, 1000) : (sleep(1), 0);
		time_t now = time(NULL);

		/* Run ACS-requested IPPing / TraceRoute diagnostics and report 8 DIAGNOSTICS COMPLETE */
		if (rt.ping.pending || rt.trace.pending) {
			tr069_run_diagnostics(&rt);
			struct tr069_event de = { .code = "8 DIAGNOSTICS COMPLETE" };
			run_cwmp_session(&rt, &de, 1);
		}

		/* STUN Binding keepalive & UDPConnectionRequest handling */
		if (rt.cfg.stun_enable && stun_fd < 0 && strcmp(rt.local_ip, "127.0.0.1") != 0)
			stun_fd = tr069_stun_open(rt.cfg.ifname, rt.cfg.source_ip);
		if (rt.cfg.stun_enable && stun_fd >= 0 && now >= next_stun) {
			tr069_stun_send_bind(stun_fd, &rt.cfg);
			next_stun = now + 60;
		}
		if (pr > 0 && stun_fd >= 0 && (pfds[1].revents & POLLIN)) {
			if (tr069_stun_handle(stun_fd, &rt) == 1) {
				struct tr069_event ce = { .code = "6 CONNECTION REQUEST" };
				run_cwmp_session(&rt, &ce, 1);
				next_periodic = time(NULL) + (time_t)rt.cfg.periodic_interval;
			}
		}

		/* Periodically (and on SIGUSR1) track DHCP IP changes & reopen ConnectionRequest socket */
		if (now >= next_ip_check || g_trigger_inform) {
			next_ip_check = now + 5;
			tr069_dm_refresh_system(&rt);
			if (cr_fd < 0 && strcmp(rt.local_ip, "127.0.0.1") != 0)
				cr_fd = tr069_conn_req_open(rt.cfg.ifname, rt.cfg.conn_req_port);
			if (strcmp(rt.local_ip, last_ip) != 0) {
				tr069_log("INFO", "Management IP updated: %s -> %s (%s)",
					  last_ip, rt.local_ip, rt.conn_req_url);
				snprintf(last_ip, sizeof(last_ip), "%s", rt.local_ip);
				tr069_status_write(&rt);
				/* The STUN socket is bound to the old source IP; rebind it. */
				if (stun_fd >= 0) {
					close(stun_fd);
					stun_fd = -1;
				}
				if (rt.cfg.stun_enable && strcmp(rt.local_ip, "127.0.0.1") != 0) {
					stun_fd = tr069_stun_open(rt.cfg.ifname, rt.cfg.source_ip);
					next_stun = 0;
				}
				if (strcmp(rt.local_ip, "127.0.0.1") != 0) {
					if (next_retry) {
						backoff = 10;
						next_retry = now;
					} else if (!g_trigger_inform) {
						struct tr069_event ve = { .code = "4 VALUE CHANGE" };
						run_cwmp_session(&rt, &ve, 1);
						next_periodic = time(NULL) + (time_t)rt.cfg.periodic_interval;
					}
				}
			}
		}

		if (pr > 0 && cr_fd >= 0 && (pfds[0].revents & POLLIN)) {
			if (tr069_conn_req_handle(cr_fd, &rt) == 1) {
				struct tr069_event ce = { .code = "6 CONNECTION REQUEST" };
				run_cwmp_session(&rt, &ce, 1);
				next_periodic = time(NULL) + (time_t)rt.cfg.periodic_interval;
			}
		}

		if (g_trigger_inform) {
			g_trigger_inform = 0;
			if (next_retry) {
				if (run_cwmp_session(&rt, evs, nev) == 0) {
					next_retry = 0;
					backoff = 10;
					next_periodic = time(NULL) + (time_t)rt.cfg.periodic_interval;
				}
			} else {
				struct tr069_event pe = { .code = "2 PERIODIC" };
				run_cwmp_session(&rt, &pe, 1);
				next_periodic = time(NULL) + (time_t)rt.cfg.periodic_interval;
			}
		}

		if (g_trigger_apply) {
			g_trigger_apply = 0;
			tr069_wan_apply(&rt);
		}

		if (next_retry && now >= next_retry) {
			rt.retry_count++;
			if (run_cwmp_session(&rt, evs, nev) == 0) {
				next_retry = 0;
				backoff = 10;
				next_periodic = time(NULL) + (time_t)rt.cfg.periodic_interval;
			} else {
				if (backoff < 300)
					backoff *= 2;
				next_retry = time(NULL) + (time_t)backoff;
			}
		} else if (rt.cfg.periodic_enable && now >= next_periodic) {
			struct tr069_event pe = { .code = "2 PERIODIC" };
			if (run_cwmp_session(&rt, &pe, 1) == 0) {
				next_periodic = time(NULL) + (time_t)rt.cfg.periodic_interval;
			} else {
				next_periodic = time(NULL) + 60;
			}
		}
	}

	if (cr_fd >= 0)
		close(cr_fd);
	tr069_log("INFO", "tr069d shutting down");
	return 0;
}
