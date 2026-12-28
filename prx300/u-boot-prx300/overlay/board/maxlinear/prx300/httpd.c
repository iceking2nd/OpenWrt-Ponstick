// SPDX-License-Identifier: GPL-2.0+
/* Self-contained Zero-TTL Web Failsafe (ARP + GARP + ICMP + DHCP Server +
 * HTTP/1.1 Upload + modern ZH/EN UI) for MaxLinear PRX126 SFP+ PON.
 * Honors U-Boot env ipaddr / netmask / gatewayip (fallback 192.168.1.1/24).
 * Never writes mtd3 (gphyfirmware), mtd4 (calibration), or mtd7 (res). */
#include <config.h>
#include <command.h>
#include <console.h>
#include <dm.h>
#include <env.h>
#include <errno.h>
#include <net.h>
#include <stdio.h>
#include <time.h>
#include <vsprintf.h>
#include <asm/reboot.h>
#include <asm/unaligned.h>
#include <linux/ctype.h>
#include <linux/delay.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include "boot.h"
#include "xpcs.h"

#define DEFAULT_WEB_IP	0xc0a80101U	/* 192.168.1.1 */
#define DEFAULT_MASK	0xffffff00U	/* 255.255.255.0 */
#define MAX_LEASES	8
#define UPLOAD_BUF	PRX_UPLOAD_BUF

static u32 web_ip = DEFAULT_WEB_IP;
static u32 web_mask = DEFAULT_MASK;
static u32 web_gw = DEFAULT_WEB_IP;
static u32 dhcp_pool_start;
static u32 dhcp_pool_end;
static char web_ip_str[16];
static char web_mask_str[16];
static char web_gw_str[16];
static u8 my_mac[6];
static u8 tx_pkt[1600];
static u16 ip_id_seq = 1;
static struct udevice *net_dev;

struct dhcp_lease {
	u8 mac[6];
	u32 ip;
	bool used;
};
static struct dhcp_lease leases[MAX_LEASES];

enum tcp_state { TCP_LISTEN, TCP_SYN_RCVD, TCP_ESTABLISHED, TCP_FIN_WAIT };

struct tcp_conn {
	enum tcp_state state;
	u8 peer_mac[6];
	u32 peer_ip;
	u16 peer_port;
	u32 snd_nxt, snd_una;
	u32 rcv_nxt;
	ulong last_rx_ms;
	ulong last_tx_ms;
	u32 rx_len;
	u32 hdr_len;
	u32 content_len;
	bool hdr_done;
	bool sent_100;
	bool req_done;
	bool want_reboot;
	char resp[24576];
	u32 resp_len;
	u32 resp_sent;
	bool fin_sent;
};
static struct tcp_conn conn;
static bool locked_in;
static bool dhcp_acked;

static u32 parse_ipv4(const char *s)
{
	u32 ip = 0;
	int i;

	if (!s || !*s)
		return 0;
	for (i = 0; i < 4; i++) {
		char *end;
		ulong v;

		if (!isdigit(*s))
			return 0;
		v = simple_strtoul(s, &end, 10);
		if (end == s || v > 255)
			return 0;
		ip = (ip << 8) | (u32)v;
		if (i < 3) {
			if (*end != '.')
				return 0;
			s = end + 1;
		} else if (*end != '\0') {
			return 0;
		}
	}
	return ip;
}

static void fmt_ip(u32 ip, char out[16])
{
	snprintf(out, 16, "%u.%u.%u.%u",
		 (ip >> 24) & 0xff, (ip >> 16) & 0xff,
		 (ip >> 8) & 0xff, ip & 0xff);
}

static void load_net_config(void)
{
	u32 ip = parse_ipv4(env_get("ipaddr"));
	u32 mask = parse_ipv4(env_get("netmask"));
	u32 gw = parse_ipv4(env_get("gatewayip"));
	u32 net, bcast;

	web_ip = ip ? ip : DEFAULT_WEB_IP;
	web_mask = (mask && (mask & 0x80000000U) && mask != 0xffffffffU) ?
		   mask : DEFAULT_MASK;
	web_gw = (gw && (gw & web_mask) == (web_ip & web_mask)) ? gw : web_ip;

	net = web_ip & web_mask;
	bcast = net | ~web_mask;
	if (bcast > net + 200) {
		dhcp_pool_start = net + 100;
		dhcp_pool_end = net + 150;
	} else if (bcast > net + 3) {
		dhcp_pool_start = net + 2;
		dhcp_pool_end = bcast - 1;
	} else {
		dhcp_pool_start = 0;
		dhcp_pool_end = 0;
	}
	fmt_ip(web_ip, web_ip_str);
	fmt_ip(web_mask, web_mask_str);
	fmt_ip(web_gw, web_gw_str);
}

static u16 inet_csum_add(u32 sum, const void *buf, u32 len)
{
	const u8 *p = buf;

	while (len >= 2) {
		sum += ((u32)p[0] << 8) | p[1];
		p += 2;
		len -= 2;
	}
	if (len)
		sum += (u32)p[0] << 8;
	while (sum >> 16)
		sum = (sum & 0xffff) + (sum >> 16);
	return (u16)(~sum & 0xffff);
}

static u16 tcp_udp_csum(u32 src_ip, u32 dst_ip, u8 proto, const void *seg, u32 len)
{
	u32 sum = (src_ip >> 16) + (src_ip & 0xffff) +
		  (dst_ip >> 16) + (dst_ip & 0xffff) +
		  proto + len;

	return inet_csum_add(sum, seg, len);
}

static void send_eth(const u8 *dst_mac, u16 ethertype, u32 payload_len)
{
	memcpy(tx_pkt, dst_mac, 6);
	memcpy(tx_pkt + 6, my_mac, 6);
	put_unaligned_be16(ethertype, tx_pkt + 12);
	eth_get_ops(net_dev)->send(net_dev, tx_pkt, 14 + payload_len);
}

static void send_ipv4(const u8 *dst_mac, u32 dst_ip, u8 proto, u32 l4_len)
{
	u8 *ip = tx_pkt + 14;
	u16 tot = 20 + l4_len;

	ip[0] = 0x45;
	ip[1] = 0;
	put_unaligned_be16(tot, ip + 2);
	put_unaligned_be16(ip_id_seq++, ip + 4);
	put_unaligned_be16(0x4000, ip + 6);
	ip[8] = 64;
	ip[9] = proto;
	put_unaligned_be16(0, ip + 10);
	put_unaligned_be32(web_ip, ip + 12);
	put_unaligned_be32(dst_ip, ip + 16);
	put_unaligned_be16(inet_csum_add(0, ip, 20), ip + 10);
	send_eth(dst_mac, 0x0800, tot);
}

static void send_garp(void)
{
	static const u8 bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	u8 *a = tx_pkt + 14;

	put_unaligned_be16(1, a + 0);
	put_unaligned_be16(0x0800, a + 2);
	a[4] = 6;
	a[5] = 4;
	put_unaligned_be16(2, a + 6);
	memcpy(a + 8, my_mac, 6);
	put_unaligned_be32(web_ip, a + 14);
	memcpy(a + 18, bcast, 6);
	put_unaligned_be32(web_ip, a + 24);
	send_eth(bcast, 0x0806, 28);
}

static void handle_arp(const u8 *rx, u32 len)
{
	u8 *a = tx_pkt + 14;

	if (len < 42)
		return;
	if (get_unaligned_be16(rx + 14) != 1 ||
	    get_unaligned_be16(rx + 16) != 0x0800 ||
	    rx[18] != 6 || rx[19] != 4 ||
	    get_unaligned_be16(rx + 20) != 1)
		return;
	if (get_unaligned_be32(rx + 38) != web_ip)
		return;
	put_unaligned_be16(1, a + 0);
	put_unaligned_be16(0x0800, a + 2);
	a[4] = 6;
	a[5] = 4;
	put_unaligned_be16(2, a + 6);
	memcpy(a + 8, my_mac, 6);
	put_unaligned_be32(web_ip, a + 14);
	memcpy(a + 18, rx + 22, 6);
	memcpy(a + 24, rx + 28, 4);
	send_eth(rx + 22, 0x0806, 28);
}

static void handle_icmp(const u8 *rx, u32 ip_off, u32 ihl, u32 ip_len)
{
	const u8 *ic = rx + ip_off + ihl;
	u32 ilen;
	u8 *out = tx_pkt + 34;

	if (ip_len < ihl + 8)
		return;
	ilen = ip_len - ihl;
	if (ilen > 1472 || ic[0] != 8 || ic[1] != 0)
		return;
	memcpy(out, ic, ilen);
	out[0] = 0;
	put_unaligned_be16(0, out + 2);
	put_unaligned_be16(inet_csum_add(0, out, ilen), out + 2);
	send_ipv4(rx + 6, get_unaligned_be32(rx + ip_off + 12), 1, ilen);
}

static u32 dhcp_alloc_ip(const u8 *mac)
{
	int i, empty = -1;
	u32 cand;

	if (!dhcp_pool_start || dhcp_pool_end < dhcp_pool_start)
		return 0;
	for (i = 0; i < MAX_LEASES; i++) {
		if (leases[i].used && !memcmp(leases[i].mac, mac, 6))
			return leases[i].ip;
		if (!leases[i].used && empty < 0)
			empty = i;
	}
	if (empty < 0)
		empty = 0;
	for (cand = dhcp_pool_start; cand <= dhcp_pool_end; cand++) {
		bool taken = (cand == web_ip || cand == web_gw);

		for (i = 0; !taken && i < MAX_LEASES; i++)
			if (leases[i].used && leases[i].ip == cand)
				taken = true;
		if (!taken) {
			memcpy(leases[empty].mac, mac, 6);
			leases[empty].ip = cand;
			leases[empty].used = true;
			return cand;
		}
	}
	return 0;
}

static void handle_dhcp(const u8 *rx, const u8 *udp, u32 ulen)
{
	static const u8 bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	const u8 *d = udp + 8;
	u32 dlen, pos, req_ip = 0, srv_id = 0, yiaddr;
	u8 msg_type = 0, reply_type;
	u16 flags;
	u8 *out, *opt;
	u32 tot;

	if (ulen < 8 + 240)
		return;
	dlen = ulen - 8;
	if (d[0] != 1 || d[1] != 1 || d[2] != 6)
		return;
	if (get_unaligned_be32(d + 236) != 0x63825363U)
		return;
	pos = 240;
	while (pos < dlen) {
		u8 code = d[pos++];

		if (code == 0)
			continue;
		if (code == 255)
			break;
		if (pos >= dlen)
			break;
		{
			u8 olen = d[pos++];

			if (pos + olen > dlen)
				break;
			if (code == 53 && olen == 1)
				msg_type = d[pos];
			else if (code == 50 && olen == 4)
				req_ip = get_unaligned_be32(d + pos);
			else if (code == 54 && olen == 4)
				srv_id = get_unaligned_be32(d + pos);
			pos += olen;
		}
	}
	if (msg_type == 1) {
		reply_type = 2; /* OFFER */
	} else if (msg_type == 3) {
		if (srv_id && srv_id != web_ip)
			return;
		reply_type = 5; /* ACK */
	} else {
		return;
	}

	yiaddr = dhcp_alloc_ip(d + 28);
	if (!yiaddr)
		return;
	if (msg_type == 3 && req_ip && req_ip != yiaddr &&
	    (req_ip & web_mask) != (web_ip & web_mask))
		reply_type = 6; /* NAK */

	out = tx_pkt + 42;
	memset(out, 0, 300);
	out[0] = 2; out[1] = 1; out[2] = 6;
	memcpy(out + 4, d + 4, 4); /* xid */
	flags = get_unaligned_be16(d + 10);
	put_unaligned_be16(flags, out + 10);
	if (reply_type != 6)
		put_unaligned_be32(yiaddr, out + 16);
	put_unaligned_be32(web_ip, out + 20);
	memcpy(out + 28, d + 28, 16);
	put_unaligned_be32(0x63825363U, out + 236);

	opt = out + 240;
	*opt++ = 53; *opt++ = 1; *opt++ = reply_type;
	*opt++ = 54; *opt++ = 4; put_unaligned_be32(web_ip, opt); opt += 4;
	if (reply_type != 6) {
		*opt++ = 51; *opt++ = 4; put_unaligned_be32(3600, opt); opt += 4;
		*opt++ = 1;  *opt++ = 4; put_unaligned_be32(web_mask, opt); opt += 4;
		*opt++ = 3;  *opt++ = 4; put_unaligned_be32(web_gw, opt); opt += 4;
	}
	*opt++ = 255;

	tot = (u32)(opt - out);
	if (tot < 300)
		tot = 300;
	{
		u8 *u = tx_pkt + 34;
		u32 u_tot = 8 + tot;
		u32 dst_ip = (flags & 0x8000) || reply_type == 6 ? 0xffffffffU : yiaddr;
		const u8 *dst_mac = (flags & 0x8000) || reply_type == 6 ? bcast : (rx + 6);

		put_unaligned_be16(67, u + 0);
		put_unaligned_be16(68, u + 2);
		put_unaligned_be16(u_tot, u + 4);
		put_unaligned_be16(0, u + 6);
		put_unaligned_be16(tcp_udp_csum(web_ip, dst_ip, 17, u, u_tot), u + 6);
		send_ipv4(dst_mac, dst_ip, 17, u_tot);
	}
	if (reply_type == 5)
		dhcp_acked = true;
}

static const u8 *mem_find(const u8 *hay, u32 hlen, const char *ndl, u32 nlen)
{
	u32 i;

	if (!nlen || nlen > hlen)
		return NULL;
	for (i = 0; i <= hlen - nlen; i++)
		if (hay[i] == (u8)ndl[0] && !memcmp(hay + i, ndl, nlen))
			return hay + i;
	return NULL;
}

static void tcp_send_seg(const u8 *dst_mac, u32 dst_ip, u16 dst_port,
			 u32 seq, u32 ack, u8 flags, const void *data, u32 dlen)
{
	u8 *t = tx_pkt + 34;
	u32 tlen = 20 + dlen;

	put_unaligned_be16(80, t + 0);
	put_unaligned_be16(dst_port, t + 2);
	put_unaligned_be32(seq, t + 4);
	put_unaligned_be32(ack, t + 8);
	t[12] = 0x50;
	t[13] = flags;
	put_unaligned_be16(65535, t + 14);
	put_unaligned_be16(0, t + 16);
	put_unaligned_be16(0, t + 18);
	if (dlen)
		memcpy(t + 20, data, dlen);
	put_unaligned_be16(tcp_udp_csum(web_ip, dst_ip, 6, t, tlen), t + 16);
	send_ipv4(dst_mac, dst_ip, 6, tlen);
}

static void build_http_resp(int code, const char *status, const char *body)
{
	u32 blen = body ? strlen(body) : 0;

	conn.resp_len = snprintf(conn.resp, sizeof(conn.resp),
				 "HTTP/1.1 %d %s\r\n"
				 "Content-Type: text/html; charset=utf-8\r\n"
				 "Content-Length: %u\r\n"
				 "Cache-Control: no-store\r\n"
				 "Connection: close\r\n\r\n%s",
				 code, status, blen, body ? body : "");
	conn.resp_sent = 0;
	conn.fin_sent = false;
}

static const char prx_ui_head[] =
	"<!doctype html><html lang=zh-CN><head><meta charset=utf-8>"
	"<meta name=viewport content='width=device-width,initial-scale=1'>"
	"<title>MaxLinear PRX126 &middot; U-Boot Web Failsafe</title><style>"
	":root{--bg:#f1f5f9;--card:#fff;--bd:#e2e8f0;--tx:#0f172a;--mu:#64748b;--ac:#2563eb;--ac2:#0ea5e9;--ok:#16a34a;--warn:#d97706;--err:#dc2626;--sh:0 4px 20px rgba(15,23,42,.06)}"
	"*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--tx);font:14px/1.5 -apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,sans-serif}"
	".top{background:linear-gradient(135deg,#0f172a,#1e3a8a 60%,#0284c7);color:#fff;padding:18px 20px}"
	".top-in{max-width:740px;margin:0 auto;display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap}"
	".brand{display:flex;align-items:center;gap:12px}.logo{width:38px;height:38px;border-radius:10px;background:rgba(255,255,255,.14);display:grid;place-items:center}"
	".brand h1{margin:0;font-size:17px;font-weight:700;letter-spacing:.2px}.brand p{margin:2px 0 0;font-size:12px;opacity:.82}"
	".acts{display:flex;align-items:center;gap:8px}.pill{display:inline-flex;align-items:center;gap:6px;padding:4px 10px;border-radius:999px;font-size:12px;font-weight:600;background:rgba(22,163,74,.22);border:1px solid rgba(74,222,128,.45);color:#bbf7d0}"
	".dot{width:7px;height:7px;border-radius:50%;background:#4ade80;box-shadow:0 0 8px #4ade80}"
	".lang{background:rgba(255,255,255,.14);border:1px solid rgba(255,255,255,.28);color:#fff;border-radius:8px;padding:5px 10px;font-size:12px;font-weight:600;cursor:pointer}"
	".lang:hover{background:rgba(255,255,255,.24)}.wrap{max-width:740px;margin:18px auto 32px;padding:0 16px;display:grid;gap:16px}"
	".card{background:var(--card);border:1px solid var(--bd);border-radius:14px;padding:18px 20px;box-shadow:var(--sh)}"
	".ct{margin:0 0 14px;font-size:15px;font-weight:700;display:flex;align-items:center;gap:8px}"
	".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(155px,1fr));gap:10px}"
	".stat{background:var(--bg);border:1px solid var(--bd);border-radius:10px;padding:10px 12px}"
	".stat .k{font-size:11px;color:var(--mu);text-transform:uppercase;letter-spacing:.4px}.stat .v{margin-top:4px;font-size:14px;font-weight:700;font-family:ui-monospace,SFMono-Regular,Consolas,monospace}"
	".bdg{display:inline-block;padding:2px 8px;border-radius:6px;font-size:12px;font-weight:600}"
	".b-blue{background:rgba(37,99,235,.14);color:var(--ac)}.b-ok{background:rgba(22,163,74,.14);color:var(--ok)}.b-warn{background:rgba(217,119,6,.16);color:var(--warn)}.b-mu{background:rgba(100,116,139,.14);color:var(--mu)}"
	".net{margin-top:12px;padding-top:12px;border-top:1px dashed var(--bd);display:flex;flex-wrap:wrap;gap:10px 18px;font-size:12px;color:var(--mu)}"
	".net code{color:var(--tx);font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-weight:600}"
	".seg{display:grid;grid-template-columns:repeat(auto-fit,minmax(145px,1fr));gap:8px;margin-bottom:14px}"
	".seg label{display:flex;flex-direction:column;gap:2px;padding:10px 12px;border:1.5px solid var(--bd);border-radius:10px;cursor:pointer;transition:.15s}"
	".seg input{display:none}.seg label.on{border-color:var(--ac);background:rgba(37,99,235,.07)}"
	".seg .st{font-weight:700;font-size:13px}.seg .sd{font-size:11px;color:var(--mu)}"
	".drop{border:2px dashed var(--bd);border-radius:12px;padding:22px 16px;text-align:center;cursor:pointer;transition:.15s;background:var(--bg)}"
	".drop.over,.drop:hover{border-color:var(--ac);background:rgba(37,99,235,.05)}.drop svg{color:var(--ac);margin-bottom:6px}"
	".drop .fn{margin-top:6px;font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:12px;color:var(--ac);font-weight:600;word-break:break-all}"
	".btn{display:inline-flex;align-items:center;justify-content:center;gap:6px;padding:10px 16px;border:0;border-radius:9px;font-size:14px;font-weight:600;cursor:pointer;transition:.15s}"
	".btn:disabled{opacity:.5;cursor:not-allowed}.btn-p{background:linear-gradient(135deg,var(--ac),var(--ac2));color:#fff;width:100%;margin-top:14px}"
	".btn-p:hover:not(:disabled){filter:brightness(1.06)}.btn-s{background:var(--bg);color:var(--tx);border:1px solid var(--bd)}"
	".btn-s:hover:not(:disabled){border-color:var(--ac);color:var(--ac)}.btn-s.act{border-color:var(--ok);color:var(--ok);background:rgba(22,163,74,.08)}"
	".btn-w{background:var(--warn);color:#fff}.btn-w:hover:not(:disabled){filter:brightness(1.06)}"
	".btn-d{background:var(--err);color:#fff}.btn-d:hover:not(:disabled){filter:brightness(1.08)}"
	".pbox{display:none;margin-top:14px}.pbar{height:10px;border-radius:999px;background:var(--bd);overflow:hidden}"
	".pfill{height:100%;width:0;background:linear-gradient(90deg,var(--ac),var(--ac2));transition:width .15s}"
	".pmeta{display:flex;justify-content:space-between;font-size:12px;color:var(--mu);margin-top:6px;font-family:ui-monospace,SFMono-Regular,Consolas,monospace}"
	".alert{display:none;margin-top:12px;padding:11px 14px;border-radius:10px;font-size:13px;font-weight:500;white-space:pre-wrap}"
	".a-ok{display:block;background:rgba(22,163,74,.12);border:1px solid rgba(22,163,74,.35);color:var(--ok)}"
	".a-err{display:block;background:rgba(220,38,38,.12);border:1px solid rgba(220,38,38,.35);color:var(--err)}"
	".a-info{display:block;background:rgba(37,99,235,.1);border:1px solid rgba(37,99,235,.3);color:var(--ac)}"
	".safe{margin-top:14px;padding:10px 12px;border-radius:10px;background:var(--bg);border:1px solid var(--bd);font-size:12px;color:var(--mu);display:flex;gap:8px;align-items:flex-start}"
	".row{display:flex;flex-wrap:wrap;gap:8px;align-items:center}.row+.row{margin-top:10px;padding-top:10px;border-top:1px dashed var(--bd)}.sp{flex:1}.ft{text-align:center;font-size:12px;color:var(--mu)}"
	"</style></head><body>"
	"<header class=top><div class=top-in><div class=brand><div class=logo>"
	"<svg width=22 height=22 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=2><rect x=4 y=4 width=16 height=16 rx=2/><path d='M9 9h6v6H9zM9 1v3M15 1v3M9 20v3M15 20v3M20 9h3M20 14h3M1 9h3M1 14h3'/></svg>"
	"</div><div><h1>MaxLinear PRX126</h1><p>U-Boot 2026.10 &middot; PRX300 Web Failsafe</p></div></div>"
	"<div class=acts><span class=pill><span class=dot></span><span data-i=ready>Failsafe 就绪</span></span>"
	"<button class=lang id=lbtn type=button>EN</button></div></div></header>"
	"<main class=wrap>"
	"<section class=card><h2 class=ct data-i=s_tit>系统与分区状态</h2><div class=grid>"
	"<div class=stat><div class=k data-i=k_act>当前 / 提交槽位</div><div class=v id=v_act></div></div>"
	"<div class=stat><div class=k>Bank A (Kernel / Root)</div><div class=v id=v_a></div></div>"
	"<div class=stat><div class=k>Bank B (Kernel / Root)</div><div class=v id=v_b></div></div>"
	"<div class=stat><div class=k data-i=k_bc>启动计数 / 状态</div><div class=v id=v_bc></div></div>"
	"<div class=stat><div class=k>SFP+ XPCS Mode</div><div class=v id=v_xp></div></div>"
	"<div class=stat><div class=k>Overlay (rootfs_data)</div><div class=v id=v_ov></div></div></div>"
	"<div class=net><span>IP: <code id=v_ip></code></span><span>Mask: <code id=v_mk></code></span><span>GW: <code id=v_gw></code></span><span>MAC: <code id=v_mac></code></span></div></section>"
	"<section class=card><h2 class=ct data-i=u_tit>固件 / U-Boot 刷写</h2>"
	"<form id=f method=post action=/upload enctype=multipart/form-data>"
	"<div class=seg id=seg>"
	"<label class=on><input type=radio name=target value=auto checked><span class=st data-i=t_auto>自动切换槽位</span><span class=sd data-i=t_autod>写入非活动 A/B 槽并试启动</span></label>"
	"<label><input type=radio name=target value=A><span class=st>Bank A</span><span class=sd>kernelA + rootfsA</span></label>"
	"<label><input type=radio name=target value=B><span class=st>Bank B</span><span class=sd>kernelB + rootfsB</span></label>"
	"<label><input type=radio name=target value=uboot><span class=st>U-Boot (mtd0)</span><span class=sd data-i=t_ubd>保留本机 62 KiB SPL 安全更新</span></label></div>"
	"<div class=drop id=dz><input id=fi type=file name=firmware hidden>"
	"<svg width=30 height=30 viewBox='0 0 24 24' fill=none stroke=currentColor stroke-width=1.8><path d='M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4'/><polyline points='17 8 12 3 7 8'/><line x1=12 y1=3 x2=12 y2=15'/></svg>"
	"<div id=dh data-i=drop>点击选择或拖拽固件文件至此（*-sysupgrade.bin / *-fullimage.img / u-boot-prx300.uimg）</div><div class=fn id=fn></div></div>"
	"<button class='btn btn-p' id=ubtn type=submit data-i=btn_up>上传并校验刷写</button>"
	"<div class=pbox id=pb><div class=pbar><div class=pfill id=pf></div></div><div class=pmeta><span id=pt>0%</span><span id=ps></span></div></div>"
	"<div class=alert id=msg></div></form>"
	"<div class=safe><span>&#128737;</span><span data-i=safe>写入保护已启用：严禁触碰 gphyfirmware、calibration 与 res 分区。更新 U-Boot 自动保留本机 mtd0 前 62 KiB 原厂 SPL，所有写入均先校验 CRC32 并逐字节回读比对。</span></div></section>"
	"<section class=card><h2 class=ct data-i=c_tit>槽位切换与维护控制</h2><div class=row>"
	"<button class='btn btn-s' id=ba type=button data-i=sw_a>切换至 Bank A</button>"
	"<button class='btn btn-s' id=bb type=button data-i=sw_b>切换至 Bank B</button>"
	"<span class=sp></span>"
	"<button class='btn btn-w' id=bcl type=button data-i=btn_cl>清空配置 (rootfs_data)</button>"
	"<button class='btn btn-d' id=br type=button data-i=btn_rb>重启设备</button></div>"
	"<div class=row><span style='font-size:12px;color:var(--mu);font-weight:600' data-i=xp_l>XPCS 速率模式:</span>"
	"<button class='btn btn-s' id=x10 type=button>10G_KR</button>"
	"<button class='btn btn-s' id=x25 type=button>2.5G_SGMII</button>"
	"<button class='btn btn-s' id=x1g type=button>1G_XAUI</button></div>"
	"<div class=alert id=cmsg></div></section>"
	"<div class=ft>MaxLinear PRX300 &middot; Mirrored ENV (mtd1 / mtd2) &middot; Zero-TTL Recovery</div></main><script>";

static const char prx_ui_tail[] =
	"var L='zh',T={"
	"zh:{ready:'Failsafe 就绪',s_tit:'系统与分区状态',k_act:'当前 / 提交槽位',k_bc:'启动计数 / 状态',u_tit:'固件 / U-Boot 刷写',"
	"t_auto:'自动切换槽位',t_autod:'写入非活动 A/B 槽并试启动',t_ubd:'保留本机 62 KiB SPL 安全更新',"
	"drop:'点击选择或拖拽固件文件至此（*-sysupgrade.bin / *-fullimage.img / u-boot-prx300.uimg）',"
	"btn_up:'上传并校验刷写',safe:'写入保护已启用：严禁触碰 gphyfirmware、calibration 与 res 分区。更新 U-Boot 自动保留本机 mtd0 前 62 KiB 原厂 SPL，所有写入均先校验 CRC32 并逐字节回读比对。',"
	"c_tit:'槽位切换与维护控制',sw_a:'切换至 Bank A',sw_b:'切换至 Bank B',btn_cl:'清空配置 (rootfs_data)',btn_rb:'重启设备',xp_l:'XPCS 速率模式:',"
	"norm:'已确认',test:'试启动中',empty:'空',pick:'请先选择要刷写的文件',up:'正在上传',fl:'上传完成，正在校验 CRC32 并写入 SPI-NAND，请勿断电...',ok:'刷写成功，设备正在重启...',"
	"rbc:'确认立即重启设备？',rbm:'设备正在重启，请稍候重新连接...',clc:'确认清空 rootfs_data 恢复出厂配置？',swm:'正在保存配置...'},"
	"en:{ready:'Failsafe Ready',s_tit:'System & Partition Status',k_act:'Active / Committed',k_bc:'Bootcount / State',u_tit:'Firmware / U-Boot Flash',"
	"t_auto:'Auto A/B Bank',t_autod:'Flash inactive bank & trial-boot',t_ubd:'Preserve 62 KiB SPL in mtd0',"
	"drop:'Click or drag image here (*-sysupgrade.bin / *-fullimage.img / u-boot-prx300.uimg)',"
	"btn_up:'Upload, Verify & Flash',safe:'Write protection active: gphyfirmware, calibration and res are strictly read-only. U-Boot updates preserve this stick\\x27s 62 KiB SPL and verify every byte after write.',"
	"c_tit:'Bank Control & Maintenance',sw_a:'Switch to Bank A',sw_b:'Switch to Bank B',btn_cl:'Reset rootfs_data',btn_rb:'Reboot',xp_l:'XPCS Mode:',"
	"norm:'Committed',test:'Trial-Boot',empty:'empty',pick:'Please select a file first',up:'Uploading',fl:'Upload complete. Verifying CRC32 & flashing SPI-NAND, do not power off...',ok:'Flash succeeded. Device is rebooting...',"
	"rbc:'Reboot the device now?',rbm:'Device is rebooting, please wait...',clc:'Reset rootfs_data overlay to factory defaults?',swm:'Applying setting...'}};"
	"function $(i){return document.getElementById(i)}"
	"function fsz(n){return n>=1048576?(n/1048576).toFixed(2)+' MiB':(n/1024).toFixed(1)+' KiB'}"
	"function render(){var t=T[L];document.querySelectorAll('[data-i]').forEach(function(e){var k=e.getAttribute('data-i');if(t[k])e.textContent=t[k]});"
	"$('lbtn').textContent=L==='zh'?'EN':'中文';"
	"$('v_act').innerHTML='<span class=\"bdg b-blue\">Bank '+S.act+'</span> / Bank '+S.com;"
	"$('v_a').innerHTML=S.ka?'<span class=\"bdg b-ok\">'+S.ka+'K / '+S.ra+'K</span>':'<span class=\"bdg b-mu\">'+t.empty+'</span>';"
	"$('v_b').innerHTML=S.kb?'<span class=\"bdg b-ok\">'+S.kb+'K / '+S.rb+'K</span>':'<span class=\"bdg b-mu\">'+t.empty+'</span>';"
	"$('v_bc').innerHTML=S.bc+' / '+S.bl+' <span class=\"bdg '+(S.ua?'b-warn':'b-ok')+'\">'+(S.ua?t.test:t.norm)+'</span>';"
	"$('v_xp').innerHTML='<span class=\"bdg b-blue\">'+S.xp+'</span>';"
	"$('v_ov').innerHTML='<span class=\"bdg '+(S.ov?'b-ok':'b-mu')+'\">'+(S.ov?S.ov+'K':t.empty)+'</span>';"
	"$('v_ip').textContent=S.ip;$('v_mk').textContent=S.mask;$('v_gw').textContent=S.gw;$('v_mac').textContent=S.mac;"
	"$('ba').classList.toggle('act',S.com==='A');$('bb').classList.toggle('act',S.com==='B');"
	"$('x10').classList.toggle('act',S.xp==='10G_KR_MODE');$('x25').classList.toggle('act',S.xp==='2P5G_SGMII_MODE');$('x1g').classList.toggle('act',S.xp==='1G_XAUI_MODE');}"
	"$('lbtn').onclick=function(){L=L==='zh'?'en':'zh';render()};"
	"document.querySelectorAll('#seg input').forEach(function(r){r.onchange=function(){document.querySelectorAll('#seg label').forEach(function(l){l.classList.toggle('on',l.firstChild.checked)})}});"
	"var fi=$('fi'),dz=$('dz');dz.onclick=function(){fi.click()};"
	"function setFile(f){if(!f)return;$('fn').textContent=f.name+' ('+fsz(f.size)+')';"
	"if(/uimg|uboot|mtd0/i.test(f.name)){var u=document.querySelector('#seg input[value=uboot]');u.checked=true;u.onchange();}}"
	"fi.onchange=function(){setFile(fi.files[0])};"
	"dz.ondragover=function(e){e.preventDefault();dz.classList.add('over')};"
	"dz.ondragleave=function(){dz.classList.remove('over')};"
	"dz.ondrop=function(e){e.preventDefault();dz.classList.remove('over');if(e.dataTransfer.files.length){fi.files=e.dataTransfer.files;setFile(fi.files[0]);}};"
	"function show(el,cls,txt){el.className='alert '+cls;el.textContent=txt}"
	"$('f').onsubmit=function(e){e.preventDefault();var t=T[L];if(!fi.files.length){show($('msg'),'a-err',t.pick);return}"
	"var x=new XMLHttpRequest(),t0=Date.now();$('ubtn').disabled=true;$('pb').style.display='block';$('pf').style.width='0%';show($('msg'),'a-info',t.up+'...');"
	"x.upload.onprogress=function(v){if(!v.lengthComputable)return;var pc=Math.round(v.loaded*100/v.total),dt=(Date.now()-t0)/1000,sp=dt>0.1?(v.loaded/1048576/dt).toFixed(2)+' MB/s':'';"
	"$('pf').style.width=pc+'%';$('pt').textContent=pc+'% ('+fsz(v.loaded)+' / '+fsz(v.total)+')';$('ps').textContent=sp;"
	"if(v.loaded>=v.total)show($('msg'),'a-info',t.fl);};"
	"x.onload=function(){var txt=x.responseText.replace(/<[^>]+>/g,' ').replace(/\\s+/g,' ').trim();"
	"if(x.status===200){$('pf').style.width='100%';show($('msg'),'a-ok',txt+' — '+t.ok);}else{show($('msg'),'a-err',txt);$('ubtn').disabled=false;}};"
	"x.onerror=function(){show($('msg'),'a-err','Network error');$('ubtn').disabled=false;};"
	"x.open('POST','/upload');x.send(new FormData($('f')));};"
	"function post(u,d,cb){var x=new XMLHttpRequest();x.onload=function(){cb(x.status,x.responseText.replace(/<[^>]+>/g,' ').replace(/\\s+/g,' ').trim())};"
	"x.onerror=function(){cb(0,'Network error')};x.open('POST',u);x.setRequestHeader('Content-Type','application/x-www-form-urlencoded');x.send(d)}"
	"function sw(b){show($('cmsg'),'a-info',T[L].swm);post('/slot?bank='+b,'bank='+b,function(c,m){show($('cmsg'),c===200?'a-ok':'a-err',m);if(c===200){S.com=b;S.act=b;S.ua=0;S.bc=0;render();}})}"
	"function xp(m){show($('cmsg'),'a-info',T[L].swm);post('/xpcs?mode='+m,'mode='+m,function(c,t){show($('cmsg'),c===200?'a-ok':'a-err',t);if(c===200){S.xp=m;render();}})}"
	"$('ba').onclick=function(){sw('A')};$('bb').onclick=function(){sw('B')};"
	"$('x10').onclick=function(){xp('10G_KR_MODE')};$('x25').onclick=function(){xp('2P5G_SGMII_MODE')};$('x1g').onclick=function(){xp('1G_XAUI_MODE')};"
	"$('bcl').onclick=function(){if(!confirm(T[L].clc))return;show($('cmsg'),'a-info',T[L].swm);post('/resetdata','',function(c,m){show($('cmsg'),c===200?'a-ok':'a-err',m)})};"
	"$('br').onclick=function(){if(!confirm(T[L].rbc))return;show($('cmsg'),'a-info',T[L].rbm);post('/reboot','',function(c,m){show($('cmsg'),c===200?'a-ok':'a-err',m+' — '+T[L].rbm)})};"
	"render();</script></body></html>";

static void render_index(void)
{
	static char html[20480];
	char state_js[320];
	struct prx_ubi_vol_stat ka, ra, kb, rb, rd;
	char commit = prx_get_commit_bank();
	char active = prx_get_active_bank();
	ulong bc = env_get_ulong("bootcount", 10, 0);
	ulong bl = env_get_ulong("bootlimit", 10, 3);
	ulong upg = env_get_ulong("upgrade_available", 10, 0);
	const char *xpcs = env_get("lan1-xpcs-mode") ?: "10G_KR_MODE";

	prx_ubi_get_vol_stat("kernelA", &ka);
	prx_ubi_get_vol_stat("rootfsA", &ra);
	prx_ubi_get_vol_stat("kernelB", &kb);
	prx_ubi_get_vol_stat("rootfsB", &rb);
	prx_ubi_get_vol_stat("rootfs_data", &rd);

	snprintf(state_js, sizeof(state_js),
		 "var S={act:'%c',com:'%c',ka:%u,ra:%u,kb:%u,rb:%u,ov:%u,"
		 "bc:%lu,bl:%lu,ua:%lu,xp:'%s',ip:'%s',mask:'%s',gw:'%s',"
		 "mac:'%02x:%02x:%02x:%02x:%02x:%02x'};",
		 active, commit,
		 ka.data_bytes / 1024, ra.data_bytes / 1024,
		 kb.data_bytes / 1024, rb.data_bytes / 1024,
		 rd.present ? rd.reserved_bytes / 1024 : 0,
		 bc, bl ? bl : 3, upg, xpcs,
		 web_ip_str, web_mask_str, web_gw_str,
		 my_mac[0], my_mac[1], my_mac[2], my_mac[3], my_mac[4], my_mac[5]);

	snprintf(html, sizeof(html), "%s%s%s", prx_ui_head, state_js, prx_ui_tail);
	build_http_resp(200, "OK", html);
}

static void render_action_resp(int ret, const char *msg)
{
	char body[512];

	snprintf(body, sizeof(body),
		 "<html><body><h3>%s</h3><p>%s</p><a href=/>Back</a></body></html>",
		 ret ? "Error" : "OK", msg ? msg : "");
	build_http_resp(ret ? 400 : 200, ret ? "Bad Request" : "OK", body);
}

static bool extract_multipart_field(const u8 *body, u32 blen, const char *boundary,
				    const char *field_name, const u8 **out_ptr, u32 *out_len)
{
	char bmark[96];
	u32 bmlen;
	const u8 *p = body, *end = body + blen;

	bmlen = snprintf(bmark, sizeof(bmark), "--%s", boundary);
	while (p < end) {
		const u8 *part = mem_find(p, (u32)(end - p), bmark, bmlen);
		const u8 *hdr_end, *next, *data;
		char needle[64];

		if (!part)
			break;
		part += bmlen;
		if (part + 2 <= end && part[0] == '-' && part[1] == '-')
			break;
		if (part + 2 <= end && part[0] == '\r' && part[1] == '\n')
			part += 2;
		hdr_end = mem_find(part, (u32)(end - part), "\r\n\r\n", 4);
		if (!hdr_end)
			break;
		data = hdr_end + 4;
		next = mem_find(data, (u32)(end - data), bmark, bmlen);
		if (!next)
			next = end;
		snprintf(needle, sizeof(needle), "name=\"%s\"", field_name);
		if (mem_find(part, (u32)(hdr_end - part), needle, strlen(needle))) {
			u32 dlen = (u32)(next - data);

			if (dlen >= 2 && data[dlen - 2] == '\r' && data[dlen - 1] == '\n')
				dlen -= 2;
			*out_ptr = data;
			*out_len = dlen;
			return true;
		}
		p = next;
	}
	return false;
}

static void handle_http_request(void)
{
	char req_line[128];
	const u8 *eol = mem_find(UPLOAD_BUF, conn.hdr_len, "\r\n", 2);
	u32 rlen = eol ? min((u32)(eol - UPLOAD_BUF), (u32)(sizeof(req_line) - 1)) : 0;
	char msg[256] = { 0 };

	memcpy(req_line, UPLOAD_BUF, rlen);
	req_line[rlen] = '\0';

	if (!strncmp(req_line, "GET /favicon.ico", 16) || !strncmp(req_line, "HEAD /favicon.ico", 17)) {
		conn.resp_len = snprintf(conn.resp, sizeof(conn.resp),
					 "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n");
		conn.resp_sent = 0;
		conn.fin_sent = false;
		return;
	}

	if (!strncmp(req_line, "GET ", 4)) {
		render_index();
		return;
	}

	if (!strncmp(req_line, "POST /reboot", 12)) {
		render_action_resp(0, "Rebooting...");
		conn.want_reboot = true;
		return;
	}

	if (!strncmp(req_line, "POST /slot", 10)) {
		const u8 *body = UPLOAD_BUF + conn.hdr_len;
		u32 blen = conn.rx_len > conn.hdr_len ? conn.rx_len - conn.hdr_len : 0;
		char bank = 0;
		int ret;

		if (strstr(req_line, "bank=A") || mem_find(body, blen, "bank=A", 6) ||
		    mem_find(body, blen, "slot=A", 6))
			bank = 'A';
		else if (strstr(req_line, "bank=B") || mem_find(body, blen, "bank=B", 6) ||
			 mem_find(body, blen, "slot=B", 6))
			bank = 'B';
		if (!bank) {
			render_action_resp(-EINVAL, "Invalid target bank");
			return;
		}
		ret = prx_set_active_bank(bank);
		snprintf(msg, sizeof(msg),
			 ret ? "切换 Bank %c 失败 (saveenv error)" :
			       "已切换并提交至 Bank %c（重启后生效）。", bank);
		render_action_resp(ret, msg);
		return;
	}

	if (!strncmp(req_line, "POST /xpcs?mode=", 16)) {
		const char *m = req_line + 16;
		const char *sp = strchr(m, ' ');
		char mode_str[32];
		size_t ml = sp ? min((size_t)(sp - m), sizeof(mode_str) - 1) : 0;

		memcpy(mode_str, m, ml);
		mode_str[ml] = '\0';
		env_set("lan1-xpcs-mode", prx300_xpcs_mode_name(prx300_xpcs_parse_mode(mode_str)));
		if (env_save()) {
			render_action_resp(-EIO, "保存 lan1-xpcs-mode 失败");
		} else {
			snprintf(msg, sizeof(msg),
				 "已设置 lan1-xpcs-mode=%s（下次启动生效）。",
				 env_get("lan1-xpcs-mode"));
			render_action_resp(0, msg);
		}
		return;
	}

	if (!strncmp(req_line, "POST /resetdata", 15)) {
		int ret = prx_reset_rootfs_data(msg, sizeof(msg));

		render_action_resp(ret, msg);
		return;
	}

	if (!strncmp(req_line, "POST /upload", 12) || !strncmp(req_line, "POST /flash", 11) ||
	    !strncmp(req_line, "POST /uboot", 11)) {
		const u8 *b = mem_find(UPLOAD_BUF, conn.hdr_len, "boundary=", 9);
		char boundary[80] = { 0 };
		const u8 *body = UPLOAD_BUF + conn.hdr_len;
		u32 blen = conn.rx_len > conn.hdr_len ? conn.rx_len - conn.hdr_len : 0;
		const u8 *fdata = NULL, *tptr = NULL;
		u32 flen = 0, tsz = 0;
		bool is_uboot = !strncmp(req_line, "POST /uboot", 11);
		char bank = 0;
		int ret;

		if (!b) {
			render_action_resp(-EINVAL, "Missing multipart boundary");
			return;
		}
		b += 9;
		{
			size_t i = 0;

			while (i < sizeof(boundary) - 1 && (const u8 *)(b + i) < UPLOAD_BUF + conn.hdr_len &&
			       b[i] != '\r' && b[i] != '\n' && b[i] != ';' && b[i] != ' ') {
				boundary[i] = (char)b[i];
				i++;
			}
			boundary[i] = '\0';
		}

		if (extract_multipart_field(body, blen, boundary, "target", &tptr, &tsz) && tsz > 0) {
			if (tsz == 5 && !memcmp(tptr, "uboot", 5))
				is_uboot = true;
			else if (tsz == 1 && (tptr[0] == 'A' || tptr[0] == 'B'))
				bank = (char)tptr[0];
		} else if (extract_multipart_field(body, blen, boundary, "bank", &tptr, &tsz) && tsz == 1) {
			if (tptr[0] == 'A' || tptr[0] == 'B')
				bank = (char)tptr[0];
		}

		if (is_uboot) {
			if ((!extract_multipart_field(body, blen, boundary, "firmware", &fdata, &flen) &&
			     !extract_multipart_field(body, blen, boundary, "uboot", &fdata, &flen)) || !flen) {
				render_action_resp(-EINVAL, "未收到有效的 U-Boot 上传数据");
				return;
			}
			ret = prx_flash_uboot(fdata, flen, msg, sizeof(msg));
			render_action_resp(ret, msg);
			if (!ret)
				conn.want_reboot = true;
			return;
		}

		if (!extract_multipart_field(body, blen, boundary, "firmware", &fdata, &flen) || flen < 512) {
			render_action_resp(-EINVAL, "未收到有效的固件上传数据");
			return;
		}

		/* Auto-detect fullimage.img (uImage IH_TYPE_MULTI) vs OpenWrt sysupgrade.bin (tar) */
		if (get_unaligned_be32(fdata) == 0x27051956U && fdata[30] == 4)
			ret = prx_flash_fullimage(fdata, flen, bank, msg, sizeof(msg));
		else
			ret = prx_flash_sysupgrade(fdata, flen, bank, msg, sizeof(msg));

		render_action_resp(ret, msg);
		if (!ret)
			conn.want_reboot = true;
		return;
	}

	build_http_resp(404, "Not Found", "<html><body><h3>404 Not Found</h3></body></html>");
}

static void tcp_pump_resp(void)
{
	while (conn.resp_sent < conn.resp_len) {
		u32 chunk = min(conn.resp_len - conn.resp_sent, 1400U);
		u8 fl = 0x18; /* PSH+ACK */

		if (conn.resp_sent + chunk == conn.resp_len) {
			fl |= 0x01; /* FIN */
			conn.fin_sent = true;
			conn.state = TCP_FIN_WAIT;
		}
		tcp_send_seg(conn.peer_mac, conn.peer_ip, conn.peer_port,
			     conn.snd_nxt, conn.rcv_nxt, fl,
			     conn.resp + conn.resp_sent, chunk);
		conn.resp_sent += chunk;
		conn.snd_nxt += chunk + (fl & 1);
		conn.last_tx_ms = get_timer(0);
	}
}

static void handle_tcp(const u8 *rx, u32 ip_off, u32 ihl, u32 ip_len)
{
	const u8 *t = rx + ip_off + ihl;
	u32 tlen, thl, dlen;
	u16 sport, dport;
	u32 seq, ack, sip;
	u8 flags;

	if (ip_len < ihl + 20)
		return;
	tlen = ip_len - ihl;
	thl = (u32)(t[12] >> 4) * 4;
	if (thl < 20 || thl > tlen)
		return;
	dlen = tlen - thl;
	sport = get_unaligned_be16(t + 0);
	dport = get_unaligned_be16(t + 2);
	seq = get_unaligned_be32(t + 4);
	ack = get_unaligned_be32(t + 8);
	flags = t[13];
	sip = get_unaligned_be32(rx + ip_off + 12);
	if (dport != 80)
		return;

	if (flags & 0x04) {
		if (conn.state != TCP_LISTEN && sip == conn.peer_ip && sport == conn.peer_port)
			conn.state = TCP_LISTEN;
		return;
	}
	if (flags & 0x02) {
		locked_in = true;
		memset(&conn, 0, sizeof(conn));
		conn.state = TCP_SYN_RCVD;
		memcpy(conn.peer_mac, rx + 6, 6);
		conn.peer_ip = sip;
		conn.peer_port = sport;
		conn.rcv_nxt = seq + 1;
		conn.snd_una = 0x10000000U + (u32)get_timer(0);
		conn.snd_nxt = conn.snd_una + 1;
		conn.last_rx_ms = get_timer(0);
		conn.last_tx_ms = conn.last_rx_ms;
		tcp_send_seg(conn.peer_mac, conn.peer_ip, conn.peer_port,
			     conn.snd_una, conn.rcv_nxt, 0x12, NULL, 0);
		return;
	}
	if (conn.state == TCP_LISTEN || sip != conn.peer_ip || sport != conn.peer_port) {
		tcp_send_seg(rx + 6, sip, sport, ack, seq + dlen + (flags & 1), 0x04, NULL, 0);
		return;
	}
	conn.last_rx_ms = get_timer(0);
	if (flags & 0x10)
		conn.snd_una = ack;

	if (conn.state == TCP_SYN_RCVD && (flags & 0x10) && ack == conn.snd_nxt)
		conn.state = TCP_ESTABLISHED;

	if (conn.state == TCP_FIN_WAIT) {
		if (flags & 0x01) {
			conn.rcv_nxt = seq + dlen + 1;
			tcp_send_seg(conn.peer_mac, conn.peer_ip, conn.peer_port,
				     conn.snd_nxt, conn.rcv_nxt, 0x10, NULL, 0);
			if (conn.want_reboot) {
				mdelay(100);
				_machine_restart();
			}
			conn.state = TCP_LISTEN;
		} else if (conn.snd_una == conn.snd_nxt && conn.want_reboot) {
			mdelay(100);
			_machine_restart();
		}
		return;
	}
	if (conn.state != TCP_ESTABLISHED)
		return;

	if (dlen) {
		if (seq != conn.rcv_nxt) {
			tcp_send_seg(conn.peer_mac, conn.peer_ip, conn.peer_port,
				     conn.snd_nxt, conn.rcv_nxt, 0x10, NULL, 0);
			return;
		}
		if (conn.rx_len + dlen > PRX_MAX_UPLOAD) {
			build_http_resp(413, "Payload Too Large",
					"<html><body><h3>Upload exceeds 48 MiB limit</h3></body></html>");
			conn.req_done = true;
			tcp_pump_resp();
			return;
		}
		memcpy(UPLOAD_BUF + conn.rx_len, t + thl, dlen);
		conn.rx_len += dlen;
		conn.rcv_nxt += dlen;
		if (!conn.hdr_done) {
			const u8 *eoh = mem_find(UPLOAD_BUF, conn.rx_len, "\r\n\r\n", 4);

			if (eoh) {
				const u8 *cl;

				conn.hdr_done = true;
				conn.hdr_len = (u32)(eoh - UPLOAD_BUF) + 4;
				cl = mem_find(UPLOAD_BUF, conn.hdr_len, "Content-Length:", 15);
				if (!cl)
					cl = mem_find(UPLOAD_BUF, conn.hdr_len, "content-length:", 15);
				if (cl) {
					const char *v = (const char *)cl + 15;

					while (*v == ' ' || *v == '\t')
						v++;
					conn.content_len = simple_strtoul(v, NULL, 10);
				}
				if (!conn.sent_100 &&
				    (mem_find(UPLOAD_BUF, conn.hdr_len, "100-continue", 12) ||
				     mem_find(UPLOAD_BUF, conn.hdr_len, "100-Continue", 12))) {
					static const char cont[] = "HTTP/1.1 100 Continue\r\n\r\n";

					conn.sent_100 = true;
					tcp_send_seg(conn.peer_mac, conn.peer_ip, conn.peer_port,
						     conn.snd_nxt, conn.rcv_nxt, 0x18,
						     cont, sizeof(cont) - 1);
					conn.snd_nxt += sizeof(cont) - 1;
				}
			}
		}
		if (conn.hdr_done && !conn.req_done &&
		    conn.rx_len >= conn.hdr_len + conn.content_len) {
			conn.req_done = true;
			tcp_send_seg(conn.peer_mac, conn.peer_ip, conn.peer_port,
				     conn.snd_nxt, conn.rcv_nxt, 0x10, NULL, 0);
			handle_http_request();
			tcp_pump_resp();
			return;
		}
		tcp_send_seg(conn.peer_mac, conn.peer_ip, conn.peer_port,
			     conn.snd_nxt, conn.rcv_nxt, 0x10, NULL, 0);
	}
	if (flags & 0x01) {
		conn.rcv_nxt++;
		if (conn.hdr_done && !conn.req_done) {
			conn.req_done = true;
			handle_http_request();
			tcp_pump_resp();
		} else {
			tcp_send_seg(conn.peer_mac, conn.peer_ip, conn.peer_port,
				     conn.snd_nxt, conn.rcv_nxt, 0x11, NULL, 0);
			conn.state = TCP_LISTEN;
		}
	}
}

static void process_frame(const u8 *rx, u32 len)
{
	u16 etype;

	if (len < 14)
		return;
	etype = get_unaligned_be16(rx + 12);
	if (etype == 0x0806) {
		handle_arp(rx, len);
		return;
	}
	if (etype != 0x0800 || len < 34)
		return;
	{
		u32 ihl = (u32)(rx[14] & 0x0f) * 4;
		u32 ip_len = get_unaligned_be16(rx + 16);
		u32 dip = get_unaligned_be32(rx + 30);
		u8 proto = rx[23];

		if ((rx[14] >> 4) != 4 || ihl < 20 || ip_len < ihl || 14 + ip_len > len)
			return;
		if (proto == 1 && dip == web_ip) {
			handle_icmp(rx, 14, ihl, ip_len);
		} else if (proto == 17 && (dip == web_ip || dip == 0xffffffffU) &&
			   ip_len >= ihl + 8) {
			const u8 *udp = rx + 14 + ihl;

			if (get_unaligned_be16(udp + 2) == 67)
				handle_dhcp(rx, udp, ip_len - ihl);
		} else if (proto == 6 && dip == web_ip) {
			handle_tcp(rx, 14, ihl, ip_len);
		}
	}
}

int prx_httpd_serve(u32 window_ms)
{
	struct eth_pdata *plat;
	ulong start_ms, last_garp_ms;
	bool dhcp_extended = false;

	prx300_wdt_stop();
	memset(&conn, 0, sizeof(conn));
	memset(leases, 0, sizeof(leases));
	locked_in = (window_ms == 0);
	dhcp_acked = false;
	load_net_config();

	if (eth_init()) {
		puts("PRX300: eth_init failed\n");
		return -ENETDOWN;
	}
	net_dev = eth_get_dev();
	if (!net_dev)
		return -ENODEV;
	plat = dev_get_plat(net_dev);
	memcpy(my_mac, plat->enetaddr, 6);

	if (window_ms > 0)
		printf("PRX126 Web Failsafe window (%u s) on http://%s (mask %s, gw %s)...\n",
		       window_ms / 1000, web_ip_str, web_mask_str, web_gw_str);
	else
		printf("PRX126 Web Failsafe active: http://%s (mask %s, gw %s, Ctrl-C to exit)\n",
		       web_ip_str, web_mask_str, web_gw_str);

	send_garp();
	start_ms = get_timer(0);
	last_garp_ms = start_ms;

	for (;;) {
		uchar *rx = NULL;
		int len;

		if (ctrlc()) {
			puts("\nWeb Failsafe aborted\n");
			break;
		}
		len = eth_get_ops(net_dev)->recv(net_dev, 0, &rx);
		if (len > 0 && rx) {
			bool was_locked = locked_in;

			process_frame(rx, (u32)len);
			if (eth_get_ops(net_dev)->free_pkt)
				eth_get_ops(net_dev)->free_pkt(net_dev, rx, len);
			if (!locked_in && dhcp_acked && !dhcp_extended) {
				dhcp_extended = true;
				window_ms += 10000;
				printf("Web Failsafe: DHCP lease issued, extending window +10 s for http://%s\n",
				       web_ip_str);
			}
			if (!was_locked && locked_in)
				printf("Web Failsafe triggered! Serving http://%s\n", web_ip_str);
		}
		if (get_timer(last_garp_ms) >= 3000) {
			send_garp();
			last_garp_ms = get_timer(0);
		}
		if (conn.state == TCP_FIN_WAIT && conn.want_reboot &&
		    get_timer(conn.last_tx_ms) > 1000)
			_machine_restart();
		if (conn.state != TCP_LISTEN && get_timer(conn.last_rx_ms) > 15000)
			conn.state = TCP_LISTEN;
		if (!locked_in && get_timer(start_ms) >= (ulong)window_ms)
			break;
	}
	eth_halt();
	return locked_in ? 1 : 0;
}

static int do_httpd(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	return prx_httpd_serve(0) < 0 ? CMD_RET_FAILURE : CMD_RET_SUCCESS;
}

U_BOOT_CMD(
	httpd, 1, 0, do_httpd,
	"Start Zero-TTL DHCP + HTTP Web Failsafe server",
	""
);
