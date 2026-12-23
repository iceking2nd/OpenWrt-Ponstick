/* SPDX-License-Identifier: GPL-2.0-only
 *
 * h248-sipd: Lightweight H.248 (Megaco RFC 3525 Text-Mode) Media Gateway
 * to local SIP B2BUA + RTP proxy bridge for SFP PON sticks.
 *
 * Bridges ISP H.248 (UDP 2944 on pon_voip) to local LAN SIP phones,
 * softphones, ATA boxes, or Asterisk (UDP 5060 on LAN) with zero transcoding.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define H248_BUF_SZ     8192
#define SIP_BUF_SZ      8192
#define RTP_BUF_SZ      2048
#define DEFAULT_STATUS  "/var/run/omci-ng/h248.json"

enum call_state {
	CALL_IDLE = 0,
	CALL_OUT_OFFHOOK,
	CALL_OUT_DIALING,
	CALL_IN_RINGING,
	CALL_ACTIVE,
};

struct h248_cfg {
	char ifname[32];
	char lan_ifname[32];
	char mgc_ip[64];
	uint16_t mgc_port;
	char mgc_bak_ip[64];
	uint16_t mgc_bak_port;
	char mid[128];
	uint16_t local_port;
	char term_id[64];       /* e.g. A0, AG00001, aaln/1 */
	char rtp_prefix[32];    /* e.g. RTP/, rtp/ */
	uint16_t sip_port;
	char sip_peer_ip[64];   /* optional static peer or learned from REGISTER */
	uint16_t sip_peer_port;
	char sip_peer_user[64];
	uint16_t rtp_wan_port;
	uint16_t rtp_lan_port;
	bool short_fmt;
	bool debug;
	char status_json[128];
};

struct h248_rt {
	struct h248_cfg cfg;

	int h248_fd;
	int sip_fd;
	int rtp_wan_fd;
	int rtp_lan_fd;

	char wan_ip[64];
	char lan_ip[64];

	bool use_backup;
	int reg_retries;
	bool registered;
	uint32_t tx_id;
	uint32_t reg_tx_id;
	uint32_t next_ctx_id;
	uint32_t next_rtp_id;
	uint32_t ev_req_id;      /* latest MGC Events RequestID */
	uint32_t rx_cmds;
	uint32_t tx_ok;
	time_t last_reg_try;
	time_t last_mgc_rx;
	char last_event[64];

	/* Active call state */
	enum call_state state;
	uint32_t ctx_id;
	char rtp_term[64];
	char dialed_digits[64];
	char caller_id[64];
	bool digits_sent;
	time_t state_ts;

	/* Remote RTP endpoints */
	struct sockaddr_in rtp_wan_peer;
	bool rtp_wan_ready;
	struct sockaddr_in rtp_lan_peer;
	bool rtp_lan_ready;
	int rtp_pt;             /* payload type: 8=PCMA, 0=PCMU */
	uint64_t rtp_wan_pkts;
	uint64_t rtp_lan_pkts;

	/* Active SIP dialog headers */
	struct sockaddr_in sip_dialog_addr;
	char sip_call_id[128];
	char sip_from[192];
	char sip_to[192];
	char sip_via[256];
	char sip_cseq[64];
	uint32_t local_cseq;
};

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
	(void)sig;
	g_stop = 1;
}

static void hlog(int prio, const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	syslog(prio, "%s", buf);
	fprintf(stderr, "[h248-sipd] %s\n", buf);
}

static const char *state_name(enum call_state s)
{
	switch (s) {
	case CALL_IDLE:        return "idle";
	case CALL_OUT_OFFHOOK: return "offhook";
	case CALL_OUT_DIALING: return "dialing";
	case CALL_IN_RINGING:  return "ringing";
	case CALL_ACTIVE:      return "active";
	default:               return "unknown";
	}
}

static bool get_if_ipv4(const char *ifname, char *out, size_t sz)
{
	out[0] = '\0';
	if (!ifname || !ifname[0])
		return false;
	struct ifaddrs *ifaddr = NULL, *ifa;
	if (getifaddrs(&ifaddr) != 0)
		return false;
	for (ifa = ifaddr; ifa; ifa = ifa->ifa_next) {
		if (!ifa->ifa_addr || !ifa->ifa_name)
			continue;
		if (ifa->ifa_addr->sa_family == AF_INET &&
		    strcmp(ifa->ifa_name, ifname) == 0) {
			struct sockaddr_in *sa = (struct sockaddr_in *)ifa->ifa_addr;
			inet_ntop(AF_INET, &sa->sin_addr, out, (socklen_t)sz);
			freeifaddrs(ifaddr);
			return true;
		}
	}
	freeifaddrs(ifaddr);
	return false;
}

static int open_udp_sock(const char *ifname, uint16_t port)
{
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;
	int one = 1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (ifname && ifname[0]) {
		if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE,
			       ifname, (socklen_t)strlen(ifname) + 1) < 0) {
			hlog(LOG_WARNING, "SO_BINDTODEVICE(%s) failed: %s",
			     ifname, strerror(errno));
			close(fd);
			return -1;
		}
	}
	struct sockaddr_in sa = { 0 };
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = htonl(INADDR_ANY);
	sa.sin_port = htons(port);
	if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		hlog(LOG_ERR, "bind UDP :%u failed: %s", (unsigned)port, strerror(errno));
		close(fd);
		return -1;
	}
	return fd;
}

static void json_esc(FILE *f, const char *s)
{
	fputc('"', f);
	for (const char *p = s ? s : ""; *p; p++) {
		if (*p == '"' || *p == '\\')
			fputc('\\', f);
		else if ((unsigned char)*p < 0x20)
			continue;
		fputc(*p, f);
	}
	fputc('"', f);
}

static void write_status(const struct h248_rt *rt)
{
	const char *path = rt->cfg.status_json[0] ? rt->cfg.status_json : DEFAULT_STATUS;
	char tmp[192];
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	mkdir("/var/run/omci-ng", 0755);
	FILE *f = fopen(tmp, "w");
	if (!f)
		return;
	const char *mgc = (rt->use_backup && rt->cfg.mgc_bak_ip[0]) ?
			  rt->cfg.mgc_bak_ip : rt->cfg.mgc_ip;
	uint16_t mport = (rt->use_backup && rt->cfg.mgc_bak_ip[0]) ?
			 rt->cfg.mgc_bak_port : rt->cfg.mgc_port;
	fprintf(f, "{\n");
	fprintf(f, "  \"registered\": %s,\n", rt->registered ? "true" : "false");
	fprintf(f, "  \"mgc\": \"%s:%u\",\n", mgc, (unsigned)mport);
	fprintf(f, "  \"mid\": "); json_esc(f, rt->cfg.mid); fprintf(f, ",\n");
	fprintf(f, "  \"wan_ip\": "); json_esc(f, rt->wan_ip); fprintf(f, ",\n");
	fprintf(f, "  \"lan_ip\": "); json_esc(f, rt->lan_ip); fprintf(f, ",\n");
	fprintf(f, "  \"term\": "); json_esc(f, rt->cfg.term_id); fprintf(f, ",\n");
	fprintf(f, "  \"call_state\": \"%s\",\n", state_name(rt->state));
	fprintf(f, "  \"sip_peer\": \"%s:%u\",\n", rt->cfg.sip_peer_ip, (unsigned)rt->cfg.sip_peer_port);
	fprintf(f, "  \"last_event\": "); json_esc(f, rt->last_event); fprintf(f, ",\n");
	fprintf(f, "  \"rx_cmds\": %u,\n", rt->rx_cmds);
	fprintf(f, "  \"tx_ok\": %u,\n", rt->tx_ok);
	fprintf(f, "  \"rtp_wan_pkts\": %llu,\n", (unsigned long long)rt->rtp_wan_pkts);
	fprintf(f, "  \"rtp_lan_pkts\": %llu\n", (unsigned long long)rt->rtp_lan_pkts);
	fprintf(f, "}\n");
	fclose(f);
	rename(tmp, path);
}

static void active_mgc_addr(const struct h248_rt *rt, struct sockaddr_in *out)
{
	memset(out, 0, sizeof(*out));
	out->sin_family = AF_INET;
	const char *ip = (rt->use_backup && rt->cfg.mgc_bak_ip[0]) ?
			 rt->cfg.mgc_bak_ip : rt->cfg.mgc_ip;
	uint16_t port = (rt->use_backup && rt->cfg.mgc_bak_ip[0]) ?
			rt->cfg.mgc_bak_port : rt->cfg.mgc_port;
	inet_pton(AF_INET, ip, &out->sin_addr);
	out->sin_port = htons(port ? port : 2944);
}

static void h248_send(struct h248_rt *rt, const char *msg, const struct sockaddr_in *dst)
{
	struct sockaddr_in sa;
	if (dst)
		sa = *dst;
	else
		active_mgc_addr(rt, &sa);
	if (rt->cfg.debug)
		hlog(LOG_DEBUG, "H248 TX -> %s:%u:\n%s",
		     inet_ntoa(sa.sin_addr), ntohs(sa.sin_port), msg);
	(void)sendto(rt->h248_fd, msg, strlen(msg), 0,
		     (struct sockaddr *)&sa, sizeof(sa));
}

static void h248_send_register(struct h248_rt *rt)
{
	char msg[1024];
	rt->reg_tx_id = ++rt->tx_id;
	if (rt->cfg.short_fmt) {
		snprintf(msg, sizeof(msg),
			 "!/1 %s T=%u{C=-{SC=ROOT{SV{MT=RS,RE=\"901 Cold Boot\",V=1}}}}",
			 rt->cfg.mid, rt->reg_tx_id);
	} else {
		snprintf(msg, sizeof(msg),
			 "MEGACO/1 %s\r\n"
			 "Transaction = %u {\r\n"
			 "  Context = - {\r\n"
			 "    ServiceChange = ROOT {\r\n"
			 "      Services {\r\n"
			 "        Method = Restart,\r\n"
			 "        Reason = \"901 Cold Boot\",\r\n"
			 "        Version = 1\r\n"
			 "      }\r\n"
			 "    }\r\n"
			 "  }\r\n"
			 "}\r\n",
			 rt->cfg.mid, rt->reg_tx_id);
	}
	rt->last_reg_try = time(NULL);
	snprintf(rt->last_event, sizeof(rt->last_event), "tx_register_tx%u", rt->reg_tx_id);
	h248_send(rt, msg, NULL);
	write_status(rt);
}

static void h248_send_notify(struct h248_rt *rt, const char *ev_body)
{
	char msg[1024];
	uint32_t tx = ++rt->tx_id;
	uint32_t rid = rt->ev_req_id ? rt->ev_req_id : 1;
	char ctx_str[32];
	if (rt->ctx_id > 0)
		snprintf(ctx_str, sizeof(ctx_str), "%u", rt->ctx_id);
	else
		snprintf(ctx_str, sizeof(ctx_str), "-");

	if (rt->cfg.short_fmt) {
		snprintf(msg, sizeof(msg),
			 "!/1 %s T=%u{C=%s{N=%s{OE=%u{%s}}}}",
			 rt->cfg.mid, tx, ctx_str, rt->cfg.term_id, rid, ev_body);
	} else {
		snprintf(msg, sizeof(msg),
			 "MEGACO/1 %s\r\n"
			 "Transaction = %u {\r\n"
			 "  Context = %s {\r\n"
			 "    Notify = %s {\r\n"
			 "      ObservedEvents = %u {\r\n"
			 "        %s\r\n"
			 "      }\r\n"
			 "    }\r\n"
			 "  }\r\n"
			 "}\r\n",
			 rt->cfg.mid, tx, ctx_str, rt->cfg.term_id, rid, ev_body);
	}
	h248_send(rt, msg, NULL);
}

static void reset_call(struct h248_rt *rt)
{
	rt->state = CALL_IDLE;
	rt->ctx_id = 0;
	rt->rtp_term[0] = '\0';
	rt->dialed_digits[0] = '\0';
	rt->caller_id[0] = '\0';
	rt->digits_sent = false;
	rt->rtp_wan_ready = false;
	rt->rtp_lan_ready = false;
	rt->sip_call_id[0] = '\0';
	rt->sip_from[0] = '\0';
	rt->sip_to[0] = '\0';
	rt->sip_via[0] = '\0';
	rt->sip_cseq[0] = '\0';
	write_status(rt);
}

/* Parse SDP c=IN IP4 <ip> and m=audio <port> RTP/AVP <pt> */
static bool parse_sdp(const char *txt, char *ip_out, size_t ip_sz,
		      uint16_t *port_out, int *pt_out)
{
	ip_out[0] = '\0';
	*port_out = 0;
	*pt_out = 8; /* PCMA default */

	const char *c = strstr(txt, "c=IN IP4 ");
	if (c) {
		c += 9;
		size_t i = 0;
		while (c[i] && !isspace((unsigned char)c[i]) &&
		       c[i] != '/' && c[i] != ',' && c[i] != '}' && i + 1 < ip_sz) {
			ip_out[i] = c[i];
			i++;
		}
		ip_out[i] = '\0';
	}
	const char *m = strstr(txt, "m=audio ");
	if (m) {
		unsigned int p = 0, pt = 8;
		if (sscanf(m + 8, "%u RTP/AVP %u", &p, &pt) >= 1) {
			*port_out = (uint16_t)p;
			*pt_out = (int)pt;
		}
	}
	return ip_out[0] != '\0' && *port_out > 0;
}

static bool extract_sip_hdr(const char *msg, const char *name,
			    char *out, size_t sz)
{
	out[0] = '\0';
	size_t nlen = strlen(name);
	const char *p = msg;
	while (p && *p) {
		if (strncasecmp(p, name, nlen) == 0 && p[nlen] == ':') {
			p += nlen + 1;
			while (*p == ' ' || *p == '\t')
				p++;
			const char *e = p;
			while (*e && *e != '\r' && *e != '\n')
				e++;
			size_t len = (size_t)(e - p);
			if (len >= sz)
				len = sz - 1;
			memcpy(out, p, len);
			out[len] = '\0';
			return true;
		}
		p = strchr(p, '\n');
		if (p)
			p++;
	}
	return false;
}

static void sip_send(struct h248_rt *rt, const char *msg,
		     const struct sockaddr_in *dst)
{
	if (rt->cfg.debug)
		hlog(LOG_DEBUG, "SIP TX -> %s:%u:\n%s",
		     inet_ntoa(dst->sin_addr), ntohs(dst->sin_port), msg);
	(void)sendto(rt->sip_fd, msg, strlen(msg), 0,
		     (struct sockaddr *)dst, sizeof(*dst));
}

static void sip_send_200_sdp(struct h248_rt *rt)
{
	char sdp[512], resp[2048];
	int pt = rt->rtp_pt ? rt->rtp_pt : 8;
	snprintf(sdp, sizeof(sdp),
		 "v=0\r\n"
		 "o=h248-sipd 1 1 IN IP4 %s\r\n"
		 "s=H248-Bridge\r\n"
		 "c=IN IP4 %s\r\n"
		 "t=0 0\r\n"
		 "m=audio %u RTP/AVP %d 0 8\r\n"
		 "a=rtpmap:8 PCMA/8000\r\n"
		 "a=rtpmap:0 PCMU/8000\r\n"
		 "a=sendrecv\r\n",
		 rt->lan_ip, rt->lan_ip, (unsigned)rt->cfg.rtp_lan_port, pt);
	snprintf(resp, sizeof(resp),
		 "SIP/2.0 200 OK\r\n"
		 "Via: %s\r\n"
		 "From: %s\r\n"
		 "To: %s;tag=h248mg\r\n"
		 "Call-ID: %s\r\n"
		 "CSeq: %s\r\n"
		 "Contact: <sip:h248@%s:%u>\r\n"
		 "Content-Type: application/sdp\r\n"
		 "Content-Length: %zu\r\n"
		 "\r\n%s",
		 rt->sip_via, rt->sip_from, rt->sip_to, rt->sip_call_id,
		 rt->sip_cseq, rt->lan_ip, (unsigned)rt->cfg.sip_port,
		 strlen(sdp), sdp);
	sip_send(rt, resp, &rt->sip_dialog_addr);
}

static void sip_send_inbound_invite(struct h248_rt *rt)
{
	if (!rt->cfg.sip_peer_ip[0] || rt->cfg.sip_peer_port == 0) {
		hlog(LOG_WARNING, "Inbound H.248 ring, but no LAN SIP phone registered");
		return;
	}
	memset(&rt->sip_dialog_addr, 0, sizeof(rt->sip_dialog_addr));
	rt->sip_dialog_addr.sin_family = AF_INET;
	inet_pton(AF_INET, rt->cfg.sip_peer_ip, &rt->sip_dialog_addr.sin_addr);
	rt->sip_dialog_addr.sin_port = htons(rt->cfg.sip_peer_port);

	const char *user = rt->cfg.sip_peer_user[0] ? rt->cfg.sip_peer_user : "1001";
	const char *cid = rt->caller_id[0] ? rt->caller_id : "anonymous";
	rt->local_cseq++;
	snprintf(rt->sip_call_id, sizeof(rt->sip_call_id), "h248-%lu-%u@%s",
		 (unsigned long)time(NULL), rt->local_cseq, rt->lan_ip);
	snprintf(rt->sip_from, sizeof(rt->sip_from), "<sip:%s@%s>;tag=h248in%u",
		 cid, rt->lan_ip, rt->local_cseq);
	snprintf(rt->sip_to, sizeof(rt->sip_to), "<sip:%s@%s:%u>",
		 user, rt->cfg.sip_peer_ip, (unsigned)rt->cfg.sip_peer_port);

	char sdp[512], req[2048];
	snprintf(sdp, sizeof(sdp),
		 "v=0\r\n"
		 "o=h248-sipd 1 1 IN IP4 %s\r\n"
		 "s=H248-Inbound\r\n"
		 "c=IN IP4 %s\r\n"
		 "t=0 0\r\n"
		 "m=audio %u RTP/AVP 8 0\r\n"
		 "a=rtpmap:8 PCMA/8000\r\n"
		 "a=rtpmap:0 PCMU/8000\r\n"
		 "a=sendrecv\r\n",
		 rt->lan_ip, rt->lan_ip, (unsigned)rt->cfg.rtp_lan_port);
	snprintf(req, sizeof(req),
		 "INVITE sip:%s@%s:%u SIP/2.0\r\n"
		 "Via: SIP/2.0/UDP %s:%u;branch=z9hG4bKh248-%u\r\n"
		 "Max-Forwards: 70\r\n"
		 "From: %s\r\n"
		 "To: %s\r\n"
		 "Call-ID: %s\r\n"
		 "CSeq: %u INVITE\r\n"
		 "Contact: <sip:h248@%s:%u>\r\n"
		 "Content-Type: application/sdp\r\n"
		 "Content-Length: %zu\r\n"
		 "\r\n%s",
		 user, rt->cfg.sip_peer_ip, (unsigned)rt->cfg.sip_peer_port,
		 rt->lan_ip, (unsigned)rt->cfg.sip_port, rt->local_cseq,
		 rt->sip_from, rt->sip_to, rt->sip_call_id, rt->local_cseq,
		 rt->lan_ip, (unsigned)rt->cfg.sip_port, strlen(sdp), sdp);
	sip_send(rt, req, &rt->sip_dialog_addr);
}

static void sip_send_bye_or_cancel(struct h248_rt *rt)
{
	if (!rt->sip_call_id[0] || rt->sip_dialog_addr.sin_port == 0)
		return;
	const char *method = (rt->state == CALL_IN_RINGING) ? "CANCEL" : "BYE";
	const char *user = rt->cfg.sip_peer_user[0] ? rt->cfg.sip_peer_user : "1001";
	char req[1024];
	rt->local_cseq++;
	snprintf(req, sizeof(req),
		 "%s sip:%s@%s:%u SIP/2.0\r\n"
		 "Via: SIP/2.0/UDP %s:%u;branch=z9hG4bKh248-%u\r\n"
		 "Max-Forwards: 70\r\n"
		 "From: %s\r\n"
		 "To: %s\r\n"
		 "Call-ID: %s\r\n"
		 "CSeq: %u %s\r\n"
		 "Content-Length: 0\r\n\r\n",
		 method, user, inet_ntoa(rt->sip_dialog_addr.sin_addr),
		 ntohs(rt->sip_dialog_addr.sin_port),
		 rt->lan_ip, (unsigned)rt->cfg.sip_port, rt->local_cseq,
		 rt->sip_from, rt->sip_to, rt->sip_call_id,
		 rt->local_cseq, method);
	sip_send(rt, req, &rt->sip_dialog_addr);
}

/* Parse unsigned integer after token like "Transaction =" or "T=" */
static bool parse_kv_uint(const char *buf, const char *k1, const char *k2, uint32_t *out)
{
	const char *p = strcasestr(buf, k1);
	if (!p && k2)
		p = strcasestr(buf, k2);
	if (!p)
		return false;
	const char *eq = strchr(p, '=');
	if (!eq)
		return false;
	eq++;
	while (*eq == ' ' || *eq == '\t')
		eq++;
	if (!isdigit((unsigned char)*eq))
		return false;
	*out = (uint32_t)strtoul(eq, NULL, 10);
	return true;
}

static bool parse_ctx_id(const char *buf, char *ctx_out, size_t sz)
{
	const char *p = strcasestr(buf, "Context");
	if (!p)
		p = strstr(buf, "C=");
	if (!p)
		p = strstr(buf, "C ");
	if (!p)
		return false;
	const char *eq = strchr(p, '=');
	if (!eq)
		return false;
	eq++;
	while (*eq == ' ' || *eq == '\t')
		eq++;
	size_t i = 0;
	while (eq[i] && !isspace((unsigned char)eq[i]) && eq[i] != '{' && i + 1 < sz) {
		ctx_out[i] = eq[i];
		i++;
	}
	ctx_out[i] = '\0';
	return i > 0;
}

static void handle_h248_rx(struct h248_rt *rt, const char *buf,
			   const struct sockaddr_in *src)
{
	if (rt->cfg.debug)
		hlog(LOG_DEBUG, "H248 RX <- %s:%u:\n%s",
		     inet_ntoa(src->sin_addr), ntohs(src->sin_port), buf);

	rt->last_mgc_rx = time(NULL);

	/* 1. Reply to our outgoing Transaction (Register / Notify) */
	uint32_t rtx = 0;
	if (parse_kv_uint(buf, "Reply", "P=", &rtx) &&
	    !strcasestr(buf, "Transaction") && !strstr(buf, "T=")) {
		rt->tx_ok++;
		if (rtx == rt->reg_tx_id && !strcasestr(buf, "Error")) {
			rt->registered = true;
			rt->reg_retries = 0;
			snprintf(rt->last_event, sizeof(rt->last_event), "registered");
			hlog(LOG_INFO, "H.248 registered with MGC %s:%u (tx=%u)",
			     inet_ntoa(src->sin_addr), ntohs(src->sin_port), rtx);
		}
		write_status(rt);
		return;
	}

	/* 2. Incoming MGC Transaction */
	uint32_t tx = 0;
	if (!parse_kv_uint(buf, "Transaction", "T=", &tx))
		return;

	rt->rx_cmds++;
	char ctx_in[32] = "-";
	parse_ctx_id(buf, ctx_in, sizeof(ctx_in));

	/* Update Events RequestID if present (Events = <id> or E=<id>) */
	uint32_t rid = 0;
	if (parse_kv_uint(buf, "Events", "E=", &rid) && rid > 0)
		rt->ev_req_id = rid;

	char reply[2048];

	/* AuditValue / AV (heartbeat & capability check) */
	if (strcasestr(buf, "AuditValue") || strstr(buf, "AV=")) {
		snprintf(rt->last_event, sizeof(rt->last_event), "rx_audit");
		snprintf(reply, sizeof(reply),
			 "MEGACO/1 %s\r\n"
			 "Reply = %u {\r\n"
			 "  Context = %s {\r\n"
			 "    AuditValue = ROOT {\r\n"
			 "      Media {\r\n"
			 "        TerminationState {\r\n"
			 "          ServiceStates = InService\r\n"
			 "        }\r\n"
			 "      }\r\n"
			 "    }\r\n"
			 "  }\r\n"
			 "}\r\n",
			 rt->cfg.mid, tx, ctx_in);
		h248_send(rt, reply, src);
		write_status(rt);
		return;
	}

	/* ServiceChange / SC from MGC */
	if (strcasestr(buf, "ServiceChange") || strstr(buf, "SC=")) {
		snprintf(rt->last_event, sizeof(rt->last_event), "rx_servicechange");
		snprintf(reply, sizeof(reply),
			 "MEGACO/1 %s\r\n"
			 "Reply = %u {\r\n"
			 "  Context = - {\r\n"
			 "    ServiceChange = ROOT\r\n"
			 "  }\r\n"
			 "}\r\n",
			 rt->cfg.mid, tx);
		h248_send(rt, reply, src);
		write_status(rt);
		return;
	}

	/* Subtract / S (teardown call) */
	if (strcasestr(buf, "Subtract") || strstr(buf, "S=")) {
		snprintf(rt->last_event, sizeof(rt->last_event), "rx_subtract");
		snprintf(reply, sizeof(reply),
			 "MEGACO/1 %s\r\n"
			 "Reply = %u {\r\n"
			 "  Context = %s {\r\n"
			 "    Subtract = %s\r\n"
			 "  }\r\n"
			 "}\r\n",
			 rt->cfg.mid, tx, ctx_in, rt->cfg.term_id);
		h248_send(rt, reply, src);
		if (rt->state != CALL_IDLE) {
			sip_send_bye_or_cancel(rt);
			reset_call(rt);
		}
		return;
	}

	/* Add / A (create context + RTP termination + exchange SDP) */
	if (strcasestr(buf, "Add =") || strcasestr(buf, "Add=") || strstr(buf, "A=")) {
		snprintf(rt->last_event, sizeof(rt->last_event), "rx_add");
		uint32_t cid = 0;
		if (strcmp(ctx_in, "$") == 0 || strcmp(ctx_in, "-") == 0) {
			cid = ++rt->next_ctx_id;
		} else {
			cid = (uint32_t)strtoul(ctx_in, NULL, 10);
			if (cid == 0)
				cid = ++rt->next_ctx_id;
		}
		rt->ctx_id = cid;
		if (!rt->rtp_term[0])
			snprintf(rt->rtp_term, sizeof(rt->rtp_term), "%s%u",
				 rt->cfg.rtp_prefix, ++rt->next_rtp_id);

		char rip[64] = "";
		uint16_t rport = 0;
		int rpt = 8;
		if (parse_sdp(buf, rip, sizeof(rip), &rport, &rpt)) {
			memset(&rt->rtp_wan_peer, 0, sizeof(rt->rtp_wan_peer));
			rt->rtp_wan_peer.sin_family = AF_INET;
			inet_pton(AF_INET, rip, &rt->rtp_wan_peer.sin_addr);
			rt->rtp_wan_peer.sin_port = htons(rport);
			rt->rtp_wan_ready = true;
			rt->rtp_pt = rpt;
			hlog(LOG_INFO, "H.248 Add ctx=%u remote RTP=%s:%u pt=%d",
			     cid, rip, (unsigned)rport, rpt);
		}

		bool has_ephem = (strcasestr(buf, "RTP") != NULL || strchr(buf, '$') != NULL);
		if (has_ephem) {
			snprintf(reply, sizeof(reply),
				 "MEGACO/1 %s\r\n"
				 "Reply = %u {\r\n"
				 "  Context = %u {\r\n"
				 "    Add = %s,\r\n"
				 "    Add = %s {\r\n"
				 "      Media {\r\n"
				 "        Stream = 1 {\r\n"
				 "          Local {\r\n"
				 "v=0\r\n"
				 "c=IN IP4 %s\r\n"
				 "m=audio %u RTP/AVP %d\r\n"
				 "          }\r\n"
				 "        }\r\n"
				 "      }\r\n"
				 "    }\r\n"
				 "  }\r\n"
				 "}\r\n",
				 rt->cfg.mid, tx, cid, rt->cfg.term_id, rt->rtp_term,
				 rt->wan_ip, (unsigned)rt->cfg.rtp_wan_port,
				 rt->rtp_pt ? rt->rtp_pt : 8);
		} else {
			snprintf(reply, sizeof(reply),
				 "MEGACO/1 %s\r\n"
				 "Reply = %u {\r\n"
				 "  Context = %u {\r\n"
				 "    Add = %s\r\n"
				 "  }\r\n"
				 "}\r\n",
				 rt->cfg.mid, tx, cid, rt->cfg.term_id);
		}
		h248_send(rt, reply, src);

		/* If outbound SIP call was waiting for MGC RTP SDP -> answer SIP 200 OK */
		if ((rt->state == CALL_OUT_DIALING || rt->state == CALL_OUT_OFFHOOK) &&
		    rt->rtp_wan_ready) {
			rt->state = CALL_ACTIVE;
			rt->state_ts = time(NULL);
			sip_send_200_sdp(rt);
		}
		write_status(rt);
		return;
	}

	/* Modify / MF (events, digitmap, ringing al/ri, caller ID andisp/dwa, SDP update) */
	if (strcasestr(buf, "Modify") || strstr(buf, "MF=")) {
		snprintf(rt->last_event, sizeof(rt->last_event), "rx_modify");

		char rip[64] = "";
		uint16_t rport = 0;
		int rpt = 8;
		if (parse_sdp(buf, rip, sizeof(rip), &rport, &rpt)) {
			memset(&rt->rtp_wan_peer, 0, sizeof(rt->rtp_wan_peer));
			rt->rtp_wan_peer.sin_family = AF_INET;
			inet_pton(AF_INET, rip, &rt->rtp_wan_peer.sin_addr);
			rt->rtp_wan_peer.sin_port = htons(rport);
			rt->rtp_wan_ready = true;
			rt->rtp_pt = rpt;
		}

		/* Extract caller ID if MGC included andisp/dwa or cg/ct */
		const char *cidp = strcasestr(buf, "dwa");
		if (cidp) {
			const char *q1 = strchr(cidp, '"');
			if (q1) {
				const char *q2 = strchr(q1 + 1, '"');
				if (q2 && (size_t)(q2 - q1 - 1) < sizeof(rt->caller_id)) {
					memcpy(rt->caller_id, q1 + 1, (size_t)(q2 - q1 - 1));
					rt->caller_id[q2 - q1 - 1] = '\0';
				}
			}
		}

		snprintf(reply, sizeof(reply),
			 "MEGACO/1 %s\r\n"
			 "Reply = %u {\r\n"
			 "  Context = %s {\r\n"
			 "    Modify = %s\r\n"
			 "  }\r\n"
			 "}\r\n",
			 rt->cfg.mid, tx, ctx_in, rt->cfg.term_id);
		h248_send(rt, reply, src);

		/* Inbound ring signal al/ri -> ring LAN SIP phone */
		if (strcasestr(buf, "al/ri") && rt->state == CALL_IDLE) {
			rt->state = CALL_IN_RINGING;
			rt->state_ts = time(NULL);
			hlog(LOG_INFO, "H.248 inbound ring (cid='%s') -> SIP INVITE", rt->caller_id);
			sip_send_inbound_invite(rt);
		}
		/* Outbound call: MGC asked for digits (dd/ce) -> send dialed digits immediately */
		if (rt->state == CALL_OUT_OFFHOOK && !rt->digits_sent &&
		    rt->dialed_digits[0] && strcasestr(buf, "dd/ce")) {
			char ev[128];
			snprintf(ev, sizeof(ev), "dd/ce { ds = \"%s\", meth = FM }",
				 rt->dialed_digits);
			h248_send_notify(rt, ev);
			rt->digits_sent = true;
			rt->state = CALL_OUT_DIALING;
			rt->state_ts = time(NULL);
		}
		write_status(rt);
		return;
	}
}

static void handle_sip_rx(struct h248_rt *rt, const char *buf,
			  const struct sockaddr_in *src)
{
	if (rt->cfg.debug)
		hlog(LOG_DEBUG, "SIP RX <- %s:%u:\n%s",
		     inet_ntoa(src->sin_addr), ntohs(src->sin_port), buf);

	char via[256], from[192], to[192], cid[128], cseq[64];
	extract_sip_hdr(buf, "Via", via, sizeof(via));
	extract_sip_hdr(buf, "From", from, sizeof(from));
	extract_sip_hdr(buf, "To", to, sizeof(to));
	extract_sip_hdr(buf, "Call-ID", cid, sizeof(cid));
	extract_sip_hdr(buf, "CSeq", cseq, sizeof(cseq));

	/* REGISTER -> 200 OK & learn LAN SIP phone endpoint */
	if (strncmp(buf, "REGISTER ", 9) == 0) {
		inet_ntop(AF_INET, &src->sin_addr, rt->cfg.sip_peer_ip,
			  sizeof(rt->cfg.sip_peer_ip));
		rt->cfg.sip_peer_port = ntohs(src->sin_port);
		const char *u = strcasestr(from, "sip:");
		if (u) {
			u += 4;
			const char *at = strchr(u, '@');
			if (at && (size_t)(at - u) < sizeof(rt->cfg.sip_peer_user)) {
				memcpy(rt->cfg.sip_peer_user, u, (size_t)(at - u));
				rt->cfg.sip_peer_user[at - u] = '\0';
			}
		}
		char resp[1024];
		snprintf(resp, sizeof(resp),
			 "SIP/2.0 200 OK\r\n"
			 "Via: %s\r\n"
			 "From: %s\r\n"
			 "To: %s;tag=h248reg\r\n"
			 "Call-ID: %s\r\n"
			 "CSeq: %s\r\n"
			 "Expires: 120\r\n"
			 "Content-Length: 0\r\n\r\n",
			 via, from, to, cid, cseq);
		sip_send(rt, resp, src);
		hlog(LOG_INFO, "LAN SIP phone registered: %s @ %s:%u",
		     rt->cfg.sip_peer_user, rt->cfg.sip_peer_ip,
		     (unsigned)rt->cfg.sip_peer_port);
		write_status(rt);
		return;
	}

	/* OPTIONS -> 200 OK */
	if (strncmp(buf, "OPTIONS ", 8) == 0) {
		char resp[1024];
		snprintf(resp, sizeof(resp),
			 "SIP/2.0 200 OK\r\n"
			 "Via: %s\r\nFrom: %s\r\nTo: %s;tag=h248opt\r\n"
			 "Call-ID: %s\r\nCSeq: %s\r\nContent-Length: 0\r\n\r\n",
			 via, from, to, cid, cseq);
		sip_send(rt, resp, src);
		return;
	}

	/* Outbound INVITE from LAN SIP phone -> H.248 off-hook + dial */
	if (strncmp(buf, "INVITE ", 7) == 0) {
		char digits[64] = "";
		const char *u = strcasestr(buf + 7, "sip:");
		if (u) {
			u += 4;
			size_t i = 0;
			while (u[i] && u[i] != '@' && u[i] != ';' &&
			       !isspace((unsigned char)u[i]) && i + 1 < sizeof(digits)) {
				digits[i] = u[i];
				i++;
			}
			digits[i] = '\0';
		}

		char lip[64] = "";
		uint16_t lport = 0;
		int lpt = 8;
		if (parse_sdp(buf, lip, sizeof(lip), &lport, &lpt)) {
			memset(&rt->rtp_lan_peer, 0, sizeof(rt->rtp_lan_peer));
			rt->rtp_lan_peer.sin_family = AF_INET;
			inet_pton(AF_INET, lip, &rt->rtp_lan_peer.sin_addr);
			rt->rtp_lan_peer.sin_port = htons(lport);
			rt->rtp_lan_ready = true;
			rt->rtp_pt = lpt;
		}

		rt->sip_dialog_addr = *src;
		snprintf(rt->sip_call_id, sizeof(rt->sip_call_id), "%s", cid);
		snprintf(rt->sip_from, sizeof(rt->sip_from), "%s", from);
		snprintf(rt->sip_to, sizeof(rt->sip_to), "%s", to);
		snprintf(rt->sip_via, sizeof(rt->sip_via), "%s", via);
		snprintf(rt->sip_cseq, sizeof(rt->sip_cseq), "%s", cseq);
		snprintf(rt->dialed_digits, sizeof(rt->dialed_digits), "%s", digits);
		rt->digits_sent = false;
		rt->state = CALL_OUT_OFFHOOK;
		rt->state_ts = time(NULL);

		char trying[1024];
		snprintf(trying, sizeof(trying),
			 "SIP/2.0 100 Trying\r\n"
			 "Via: %s\r\nFrom: %s\r\nTo: %s\r\n"
			 "Call-ID: %s\r\nCSeq: %s\r\nContent-Length: 0\r\n\r\n",
			 via, from, to, cid, cseq);
		sip_send(rt, trying, src);

		hlog(LOG_INFO, "Outbound SIP INVITE -> dial '%s' via H.248", digits);
		h248_send_notify(rt, "al/of");
		write_status(rt);
		return;
	}

	/* Response to our inbound SIP INVITE (e.g. 200 OK from LAN phone) */
	if (strncmp(buf, "SIP/2.0 200 ", 12) == 0 && rt->state == CALL_IN_RINGING) {
		char lip[64] = "";
		uint16_t lport = 0;
		int lpt = 8;
		if (parse_sdp(buf, lip, sizeof(lip), &lport, &lpt)) {
			memset(&rt->rtp_lan_peer, 0, sizeof(rt->rtp_lan_peer));
			rt->rtp_lan_peer.sin_family = AF_INET;
			inet_pton(AF_INET, lip, &rt->rtp_lan_peer.sin_addr);
			rt->rtp_lan_peer.sin_port = htons(lport);
			rt->rtp_lan_ready = true;
			rt->rtp_pt = lpt;
		}
		/* Send SIP ACK */
		char ack[1024];
		const char *user = rt->cfg.sip_peer_user[0] ? rt->cfg.sip_peer_user : "1001";
		snprintf(ack, sizeof(ack),
			 "ACK sip:%s@%s:%u SIP/2.0\r\n"
			 "Via: SIP/2.0/UDP %s:%u;branch=z9hG4bKh248-ack-%u\r\n"
			 "Max-Forwards: 70\r\n"
			 "From: %s\r\nTo: %s\r\nCall-ID: %s\r\n"
			 "CSeq: %u ACK\r\nContent-Length: 0\r\n\r\n",
			 user, inet_ntoa(src->sin_addr), ntohs(src->sin_port),
			 rt->lan_ip, (unsigned)rt->cfg.sip_port, rt->local_cseq,
			 from, to, cid, rt->local_cseq);
		sip_send(rt, ack, src);

		/* Tell MGC phone answered (off-hook) */
		rt->state = CALL_ACTIVE;
		rt->state_ts = time(NULL);
		hlog(LOG_INFO, "Inbound call answered by LAN SIP phone -> H.248 al/of");
		h248_send_notify(rt, "al/of");
		write_status(rt);
		return;
	}

	/* BYE or CANCEL from LAN SIP phone -> H.248 on-hook */
	if (strncmp(buf, "BYE ", 4) == 0 || strncmp(buf, "CANCEL ", 7) == 0) {
		char resp[1024];
		snprintf(resp, sizeof(resp),
			 "SIP/2.0 200 OK\r\n"
			 "Via: %s\r\nFrom: %s\r\nTo: %s\r\n"
			 "Call-ID: %s\r\nCSeq: %s\r\nContent-Length: 0\r\n\r\n",
			 via, from, to, cid, cseq);
		sip_send(rt, resp, src);
		hlog(LOG_INFO, "SIP hangup -> H.248 al/on");
		h248_send_notify(rt, "al/on");
		reset_call(rt);
		return;
	}
}

static void usage(void)
{
	fprintf(stderr,
		"Usage: h248-sipd --mgc <ip> [options]\n"
		"  --ifname <dev>          VoIP WAN interface (default: pon_voip)\n"
		"  --lan-ifname <dev>      LAN interface (default: br-lan)\n"
		"  --mgc <ip>              Primary H.248 MGC IP\n"
		"  --mgc-port <port>       Primary MGC port (default: 2944)\n"
		"  --mgc-backup <ip>       Backup H.248 MGC IP\n"
		"  --mgc-backup-port <p>   Backup MGC port (default: 2944)\n"
		"  --mid <id>              Local MG MID (default: [<wan_ip>]:2944)\n"
		"  --local-port <port>     Local H.248 UDP port (default: 2944)\n"
		"  --term <id>             Physical termination ID (default: A0)\n"
		"  --rtp-prefix <pfx>      Ephemeral RTP prefix (default: RTP/)\n"
		"  --sip-port <port>       Local SIP listen port (default: 5060)\n"
		"  --rtp-wan-port <port>   Local WAN RTP port (default: 16000)\n"
		"  --rtp-lan-port <port>   Local LAN RTP port (default: 16002)\n"
		"  --short-fmt             Send Megaco short tokens (!/1)\n"
		"  --status-json <path>    Status JSON path\n"
		"  --debug                 Verbose protocol logging\n");
}

int main(int argc, char **argv)
{
	struct h248_rt rt;
	memset(&rt, 0, sizeof(rt));
	snprintf(rt.cfg.ifname, sizeof(rt.cfg.ifname), "pon_voip");
	snprintf(rt.cfg.lan_ifname, sizeof(rt.cfg.lan_ifname), "br-lan");
	rt.cfg.mgc_port = 2944;
	rt.cfg.mgc_bak_port = 2944;
	rt.cfg.local_port = 2944;
	snprintf(rt.cfg.term_id, sizeof(rt.cfg.term_id), "A0");
	snprintf(rt.cfg.rtp_prefix, sizeof(rt.cfg.rtp_prefix), "RTP/");
	rt.cfg.sip_port = 5060;
	rt.cfg.rtp_wan_port = 16000;
	rt.cfg.rtp_lan_port = 16002;
	snprintf(rt.cfg.status_json, sizeof(rt.cfg.status_json), "%s", DEFAULT_STATUS);
	rt.h248_fd = rt.sip_fd = rt.rtp_wan_fd = rt.rtp_lan_fd = -1;
	rt.rtp_pt = 8;

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--ifname") == 0 && i + 1 < argc)
			snprintf(rt.cfg.ifname, sizeof(rt.cfg.ifname), "%s", argv[++i]);
		else if (strcmp(argv[i], "--lan-ifname") == 0 && i + 1 < argc)
			snprintf(rt.cfg.lan_ifname, sizeof(rt.cfg.lan_ifname), "%s", argv[++i]);
		else if (strcmp(argv[i], "--mgc") == 0 && i + 1 < argc)
			snprintf(rt.cfg.mgc_ip, sizeof(rt.cfg.mgc_ip), "%s", argv[++i]);
		else if (strcmp(argv[i], "--mgc-port") == 0 && i + 1 < argc)
			rt.cfg.mgc_port = (uint16_t)atoi(argv[++i]);
		else if (strcmp(argv[i], "--mgc-backup") == 0 && i + 1 < argc)
			snprintf(rt.cfg.mgc_bak_ip, sizeof(rt.cfg.mgc_bak_ip), "%s", argv[++i]);
		else if (strcmp(argv[i], "--mgc-backup-port") == 0 && i + 1 < argc)
			rt.cfg.mgc_bak_port = (uint16_t)atoi(argv[++i]);
		else if (strcmp(argv[i], "--mid") == 0 && i + 1 < argc)
			snprintf(rt.cfg.mid, sizeof(rt.cfg.mid), "%s", argv[++i]);
		else if (strcmp(argv[i], "--local-port") == 0 && i + 1 < argc)
			rt.cfg.local_port = (uint16_t)atoi(argv[++i]);
		else if (strcmp(argv[i], "--term") == 0 && i + 1 < argc)
			snprintf(rt.cfg.term_id, sizeof(rt.cfg.term_id), "%s", argv[++i]);
		else if (strcmp(argv[i], "--rtp-prefix") == 0 && i + 1 < argc)
			snprintf(rt.cfg.rtp_prefix, sizeof(rt.cfg.rtp_prefix), "%s", argv[++i]);
		else if (strcmp(argv[i], "--sip-port") == 0 && i + 1 < argc)
			rt.cfg.sip_port = (uint16_t)atoi(argv[++i]);
		else if (strcmp(argv[i], "--rtp-wan-port") == 0 && i + 1 < argc)
			rt.cfg.rtp_wan_port = (uint16_t)atoi(argv[++i]);
		else if (strcmp(argv[i], "--rtp-lan-port") == 0 && i + 1 < argc)
			rt.cfg.rtp_lan_port = (uint16_t)atoi(argv[++i]);
		else if (strcmp(argv[i], "--short-fmt") == 0)
			rt.cfg.short_fmt = true;
		else if (strcmp(argv[i], "--status-json") == 0 && i + 1 < argc)
			snprintf(rt.cfg.status_json, sizeof(rt.cfg.status_json), "%s", argv[++i]);
		else if (strcmp(argv[i], "--debug") == 0)
			rt.cfg.debug = true;
		else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
			usage();
			return 0;
		}
	}

	if (!rt.cfg.mgc_ip[0]) {
		usage();
		return 1;
	}

	openlog("h248-sipd", LOG_PID, LOG_DAEMON);
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGPIPE, SIG_IGN);

	if (!get_if_ipv4(rt.cfg.ifname, rt.wan_ip, sizeof(rt.wan_ip)))
		snprintf(rt.wan_ip, sizeof(rt.wan_ip), "127.0.0.1");
	if (!get_if_ipv4(rt.cfg.lan_ifname, rt.lan_ip, sizeof(rt.lan_ip)))
		snprintf(rt.lan_ip, sizeof(rt.lan_ip), "127.0.0.1");
	if (!rt.cfg.mid[0])
		snprintf(rt.cfg.mid, sizeof(rt.cfg.mid), "[%s]:%u",
			 rt.wan_ip, (unsigned)rt.cfg.local_port);

	const char *bind_wan = (strcmp(rt.cfg.ifname, "none") == 0) ? "" : rt.cfg.ifname;
	rt.h248_fd = open_udp_sock(bind_wan, rt.cfg.local_port);
	rt.sip_fd = open_udp_sock(rt.cfg.lan_ifname, rt.cfg.sip_port);
	rt.rtp_wan_fd = open_udp_sock(bind_wan, rt.cfg.rtp_wan_port);
	rt.rtp_lan_fd = open_udp_sock(rt.cfg.lan_ifname, rt.cfg.rtp_lan_port);
	if (rt.h248_fd < 0 || rt.sip_fd < 0 || rt.rtp_wan_fd < 0 || rt.rtp_lan_fd < 0) {
		hlog(LOG_ERR, "Failed to open required UDP sockets");
		return 1;
	}

	hlog(LOG_INFO, "Starting h248-sipd: MGC=%s:%u MID=%s term=%s SIP=:%u WAN=%s LAN=%s",
	     rt.cfg.mgc_ip, (unsigned)rt.cfg.mgc_port, rt.cfg.mid,
	     rt.cfg.term_id, (unsigned)rt.cfg.sip_port, rt.wan_ip, rt.lan_ip);

	h248_send_register(&rt);

	char hbuf[H248_BUF_SZ];
	char sbuf[SIP_BUF_SZ];
	uint8_t rbuf[RTP_BUF_SZ];

	while (!g_stop) {
		struct pollfd pfds[4] = {
			{ .fd = rt.h248_fd,    .events = POLLIN },
			{ .fd = rt.sip_fd,     .events = POLLIN },
			{ .fd = rt.rtp_wan_fd, .events = POLLIN },
			{ .fd = rt.rtp_lan_fd, .events = POLLIN },
		};
		int pr = poll(pfds, 4, 250);
		time_t now = time(NULL);

		if (pr > 0) {
			if (pfds[0].revents & POLLIN) {
				struct sockaddr_in src;
				socklen_t slen = sizeof(src);
				ssize_t n = recvfrom(rt.h248_fd, hbuf, sizeof(hbuf) - 1, 0,
						     (struct sockaddr *)&src, &slen);
				if (n > 0) {
					hbuf[n] = '\0';
					handle_h248_rx(&rt, hbuf, &src);
				}
			}
			if (pfds[1].revents & POLLIN) {
				struct sockaddr_in src;
				socklen_t slen = sizeof(src);
				ssize_t n = recvfrom(rt.sip_fd, sbuf, sizeof(sbuf) - 1, 0,
						     (struct sockaddr *)&src, &slen);
				if (n > 0) {
					sbuf[n] = '\0';
					handle_sip_rx(&rt, sbuf, &src);
				}
			}
			if (pfds[2].revents & POLLIN) {
				ssize_t n = recvfrom(rt.rtp_wan_fd, rbuf, sizeof(rbuf), 0, NULL, NULL);
				if (n > 0 && rt.rtp_lan_ready) {
					(void)sendto(rt.rtp_lan_fd, rbuf, (size_t)n, 0,
						     (struct sockaddr *)&rt.rtp_lan_peer,
						     sizeof(rt.rtp_lan_peer));
					rt.rtp_wan_pkts++;
				}
			}
			if (pfds[3].revents & POLLIN) {
				ssize_t n = recvfrom(rt.rtp_lan_fd, rbuf, sizeof(rbuf), 0, NULL, NULL);
				if (n > 0 && rt.rtp_wan_ready) {
					(void)sendto(rt.rtp_wan_fd, rbuf, (size_t)n, 0,
						     (struct sockaddr *)&rt.rtp_wan_peer,
						     sizeof(rt.rtp_wan_peer));
					rt.rtp_lan_pkts++;
				}
			}
		}

		/* Periodic registration retry / backup MGC failover */
		if (!rt.registered && now - rt.last_reg_try >= 5) {
			rt.reg_retries++;
			if (rt.reg_retries >= 3 && rt.cfg.mgc_bak_ip[0]) {
				rt.use_backup = !rt.use_backup;
				rt.reg_retries = 0;
				hlog(LOG_WARNING, "Switching H.248 MGC to %s",
				     rt.use_backup ? rt.cfg.mgc_bak_ip : rt.cfg.mgc_ip);
			}
			/* Refresh WAN IP in case pon_voip DHCP came up late */
			char cur_wan[64] = "";
			if (get_if_ipv4(rt.cfg.ifname, cur_wan, sizeof(cur_wan)) &&
			    strcmp(cur_wan, rt.wan_ip) != 0) {
				snprintf(rt.wan_ip, sizeof(rt.wan_ip), "%s", cur_wan);
			}
			h248_send_register(&rt);
		}

		/* Fallback: if outbound off-hook didn't get MGC Modify(dd/ce) within 1s, send digits */
		if (rt.state == CALL_OUT_OFFHOOK && !rt.digits_sent &&
		    rt.dialed_digits[0] && now - rt.state_ts >= 1) {
			char ev[128];
			snprintf(ev, sizeof(ev), "dd/ce { ds = \"%s\", meth = FM }",
				 rt.dialed_digits);
			h248_send_notify(&rt, ev);
			rt.digits_sent = true;
			rt.state = CALL_OUT_DIALING;
			rt.state_ts = now;
			write_status(&rt);
		}
	}

	hlog(LOG_INFO, "h248-sipd shutting down");
	close(rt.h248_fd);
	close(rt.sip_fd);
	close(rt.rtp_wan_fd);
	close(rt.rtp_lan_fd);
	closelog();
	return 0;
}
