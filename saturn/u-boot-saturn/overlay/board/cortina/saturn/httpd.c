// SPDX-License-Identifier: GPL-2.0+
/* Self-contained Web Failsafe (ARP + ICMP + DHCP Server + HTTP/1.1 Upload)
 * on 192.168.1.1/24 (DHCP pool 192.168.1.100..150) for Nokia XS-010S-Q.
 * Never touches mtd0 (ssb) or mtd9/mtd10 (mfginfo). */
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
#include <u-boot/crc.h>
#include "boot.h"

#define WEB_IP		0xc0a80101U	/* 192.168.1.1 */
#define WEB_MASK	0xffffff00U	/* 255.255.255.0 */
#define DHCP_POOL_START	0xc0a80164U	/* 192.168.1.100 */
#define DHCP_POOL_COUNT	51U		/* .100 .. .150 */
#define MAX_LEASES	8
#define MAX_UBOOT2_IMG	0x60000U
#define UPLOAD_BUF	((u8 *)CONFIG_SYS_LOAD_ADDR)
#define VERIFY_BUF	((u8 *)0xa2920000UL)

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
	/* HTTP receive state */
	u32 rx_len;
	u32 hdr_len;
	u32 content_len;
	bool hdr_done;
	bool sent_100;
	bool req_done;
	bool want_reboot;
	/* HTTP response buffer */
	char resp[4096];
	u32 resp_len;
	u32 resp_sent;
	bool fin_sent;
};
static struct tcp_conn conn;
static bool locked_in;
static bool dhcp_acked;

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
	put_unaligned_be32(WEB_IP, ip + 12);
	put_unaligned_be32(dst_ip, ip + 16);
	put_unaligned_be16(inet_csum_add(0, ip, 20), ip + 10);
	send_eth(dst_mac, 0x0800, tot);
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
	if (get_unaligned_be32(rx + 38) != WEB_IP)
		return;
	put_unaligned_be16(1, a + 0);
	put_unaligned_be16(0x0800, a + 2);
	a[4] = 6;
	a[5] = 4;
	put_unaligned_be16(2, a + 6);
	memcpy(a + 8, my_mac, 6);
	put_unaligned_be32(WEB_IP, a + 14);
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

	for (i = 0; i < MAX_LEASES; i++) {
		if (leases[i].used && !memcmp(leases[i].mac, mac, 6))
			return leases[i].ip;
		if (!leases[i].used && empty < 0)
			empty = i;
	}
	if (empty < 0)
		empty = 0;
	memcpy(leases[empty].mac, mac, 6);
	leases[empty].ip = DHCP_POOL_START + (u32)empty;
	leases[empty].used = true;
	return leases[empty].ip;
}

static void handle_dhcp(const u8 *rx, const u8 *udp, u32 ulen)
{
	static const u8 bcast[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
	const u8 *d = udp + 8;
	u32 dlen, pos, req_ip = 0, srv_id = 0, yiaddr;
	u8 msg_type = 0, reply_type;
	u16 flags;
	u8 *out, *opt;
	u32 olen, tot;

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
		u8 olen_i = d[pos++];
		if (pos + olen_i > dlen)
			break;
		if (code == 53 && olen_i >= 1)
			msg_type = d[pos];
		else if (code == 50 && olen_i == 4)
			req_ip = get_unaligned_be32(d + pos);
		else if (code == 54 && olen_i == 4)
			srv_id = get_unaligned_be32(d + pos);
		pos += olen_i;
	}
	if (msg_type == 1) {
		reply_type = 2; /* DHCPOFFER */
		yiaddr = dhcp_alloc_ip(d + 28);
	} else if (msg_type == 3) {
		if (srv_id && srv_id != WEB_IP)
			return;
		yiaddr = dhcp_alloc_ip(d + 28);
		if (req_ip && req_ip >= DHCP_POOL_START &&
		    req_ip < DHCP_POOL_START + DHCP_POOL_COUNT)
			yiaddr = req_ip;
		reply_type = 5; /* DHCPACK */
		dhcp_acked = true;
	} else {
		return;
	}

	out = tx_pkt + 34 + 8;
	memset(out, 0, 300);
	out[0] = 2;		/* BOOTREPLY */
	out[1] = 1;		/* Ethernet */
	out[2] = 6;		/* HLEN */
	memcpy(out + 4, d + 4, 4); /* xid */
	flags = get_unaligned_be16(d + 10);
	put_unaligned_be16(flags, out + 10);
	put_unaligned_be32(yiaddr, out + 16);
	put_unaligned_be32(WEB_IP, out + 20); /* siaddr */
	memcpy(out + 28, d + 28, 6); /* chaddr */
	put_unaligned_be32(0x63825363U, out + 236);
	opt = out + 240;
	*opt++ = 53; *opt++ = 1; *opt++ = reply_type;
	*opt++ = 54; *opt++ = 4; put_unaligned_be32(WEB_IP, opt); opt += 4;
	*opt++ = 51; *opt++ = 4; put_unaligned_be32(3600, opt); opt += 4;
	*opt++ = 1;  *opt++ = 4; put_unaligned_be32(WEB_MASK, opt); opt += 4;
	*opt++ = 3;  *opt++ = 4; put_unaligned_be32(WEB_IP, opt); opt += 4;
	*opt++ = 6;  *opt++ = 4; put_unaligned_be32(WEB_IP, opt); opt += 4;
	*opt++ = 255;
	olen = (u32)(opt - out);
	if (olen < 300)
		olen = 300;
	tot = 8 + olen;
	put_unaligned_be16(67, tx_pkt + 34);
	put_unaligned_be16(68, tx_pkt + 36);
	put_unaligned_be16(tot, tx_pkt + 38);
	put_unaligned_be16(0, tx_pkt + 40);
	{
		bool use_bcast = (flags & 0x8000) || !get_unaligned_be32(d + 12);
		u32 dst_ip = use_bcast ? 0xffffffffU : yiaddr;
		const u8 *dst_mac = use_bcast ? bcast : (rx + 6);
		u16 csum = tcp_udp_csum(WEB_IP, dst_ip, 17, tx_pkt + 34, tot);

		put_unaligned_be16(csum ? csum : 0xffff, tx_pkt + 40);
		send_ipv4(dst_mac, dst_ip, 17, tot);
	}
}

/* ---- Firmware validation and flashing ---- */

static int parse_hex64(const char *s, u8 out[32])
{
	int i;

	for (i = 0; i < 32; i++) {
		char a = s[2 * i], b = s[2 * i + 1];
		u8 hi, lo;

		if (a >= '0' && a <= '9') hi = a - '0';
		else if (a >= 'a' && a <= 'f') hi = a - 'a' + 10;
		else return -1;
		if (b >= '0' && b <= '9') lo = b - '0';
		else if (b >= 'a' && b <= 'f') lo = b - 'a' + 10;
		else return -1;
		out[i] = (hi << 4) | lo;
	}
	return 0;
}

static inline u32 rotr32(u32 x, u32 n)
{
	return (x >> n) | (x << (32 - n));
}

static void sha256_block(u32 st[8], const u8 blk[64])
{
	static const u32 k[64] = {
		0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5,
		0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
		0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
		0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
		0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
		0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
		0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
		0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
		0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
		0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
		0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
		0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
		0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
		0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
		0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
		0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
	};
	u32 w[64], a, b, c, d, e, f, g, h;
	int i;

	for (i = 0; i < 16; i++)
		w[i] = get_unaligned_be32(blk + 4 * i);
	for (; i < 64; i++) {
		u32 s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
		u32 s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);

		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	a = st[0]; b = st[1]; c = st[2]; d = st[3];
	e = st[4]; f = st[5]; g = st[6]; h = st[7];
	for (i = 0; i < 64; i++) {
		u32 S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
		u32 ch = (e & f) ^ (~e & g);
		u32 t1 = h + S1 + ch + k[i] + w[i];
		u32 S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
		u32 maj = (a & b) ^ (a & c) ^ (b & c);
		u32 t2 = S0 + maj;

		h = g; g = f; f = e; e = d + t1;
		d = c; c = b; b = a; a = t1 + t2;
	}
	st[0] += a; st[1] += b; st[2] += c; st[3] += d;
	st[4] += e; st[5] += f; st[6] += g; st[7] += h;
}

static bool sha256_matches(const u8 *data, u32 len, const u8 expect[32])
{
	u32 st[8] = {
		0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
		0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
	};
	u8 tail[128], got[32];
	u32 rem, tlen, i;
	u64 bits = (u64)len * 8;

	for (i = 0; i + 64 <= len; i += 64)
		sha256_block(st, data + i);
	rem = len - i;
	memset(tail, 0, sizeof(tail));
	memcpy(tail, data + i, rem);
	tail[rem] = 0x80;
	tlen = rem < 56 ? 64 : 128;
	put_unaligned_be32((u32)(bits >> 32), tail + tlen - 8);
	put_unaligned_be32((u32)bits, tail + tlen - 4);
	sha256_block(st, tail);
	if (tlen == 128)
		sha256_block(st, tail + 64);
	for (i = 0; i < 8; i++)
		put_unaligned_be32(st[i], got + 4 * i);
	return !memcmp(got, expect, 32);
}

static int parse_octal(const u8 *p, int n, u32 *out)
{
	u32 v = 0;
	int i;

	for (i = 0; i < n && (p[i] == ' ' || p[i] == 0); i++)
		;
	if (i == n)
		return -1;
	for (; i < n && p[i] != ' ' && p[i] != 0; i++) {
		if (p[i] < '0' || p[i] > '7')
			return -1;
		if (v > (0xffffffffU >> 3))
			return -1;
		v = (v << 3) | (u32)(p[i] - '0');
	}
	*out = v;
	return 0;
}

static bool check_uboot2_uimage(const u8 *img, u32 len)
{
	u8 hdr[64];
	u32 ih_size;

	if (len <= 192 || len > MAX_UBOOT2_IMG)
		return false;
	memcpy(hdr, img, 64);
	memset(hdr + 4, 0, 4);
	if (get_unaligned_be32(hdr) != 0x27051956U ||
	    crc32(0, hdr, 64) != get_unaligned_be32(img + 4))
		return false;
	ih_size = get_unaligned_be32(img + 12);
	if (ih_size + 64 != len ||
	    get_unaligned_be32(img + 16) != 0x84000000U ||
	    get_unaligned_be32(img + 20) != 0x84000000U ||
	    get_unaligned_be32(img + 28) != 0x11050100U)
		return false;
	return crc32(0, img + 64, ih_size) == get_unaligned_be32(img + 24);
}

static int flash_uboot2_image(const u8 *img, u32 len, char *msg, size_t mlen)
{
	int ret;

	if (!check_uboot2_uimage(img, len)) {
		snprintf(msg, mlen, "Invalid bl33.uimage header, load/entry, type, or CRC32");
		return -EINVAL;
	}
	if (flash_open()) {
		snprintf(msg, mlen, "SPI-NAND open failed");
		return -EIO;
	}
	ret = flash_write_region(0x7a00000U, 0x100000U, img, len, VERIFY_BUF);
	if (!ret)
		ret = flash_write_region(0x7b00000U, 0x100000U, img, len, VERIFY_BUF);
	if (flash_close() && !ret)
		ret = -EIO;
	if (ret) {
		snprintf(msg, mlen, "Flash write/verify failed on mtd12 (%d)", ret);
		return ret;
	}
	snprintf(msg, mlen, "Updated U-Boot (mtd12 primary + backup, %u bytes). Rebooting...", len);
	return 0;
}

struct tar_member {
	const u8 *data;
	u32 size;
	u32 expect_size;
	u8 expect_sha[32];
	bool have_ctrl;
};

static int flash_sysupgrade_tar(const u8 *tar, u32 len, int req_slot,
				char *msg, size_t mlen)
{
	struct tar_member ctrl = {}, ka = {}, kb = {}, root = {};
	const u8 *p = tar, *end = tar + len;
	int slot = req_slot;
	const char *fs;
	const struct tar_member *k;
	u32 k_off, r_off;
	int ret;

	while (p + 512 <= end) {
		u32 fsz;
		const char *name = (const char *)p;

		if (!p[0])
			break;
		if (memcmp(p + 257, "ustar", 5) || parse_octal(p + 124, 12, &fsz)) {
			snprintf(msg, mlen, "Invalid tar archive header");
			return -EINVAL;
		}
		p += 512;
		if (fsz > (u32)(end - p)) {
			snprintf(msg, mlen, "Truncated tar member");
			return -EINVAL;
		}
		if (!strcmp(name, "sysupgrade-nokia_xs-010s-q/CONTROL")) {
			ctrl.data = p; ctrl.size = fsz;
		} else if (!strcmp(name, "sysupgrade-nokia_xs-010s-q/kernelA")) {
			ka.data = p; ka.size = fsz;
		} else if (!strcmp(name, "sysupgrade-nokia_xs-010s-q/kernelB")) {
			kb.data = p; kb.size = fsz;
		} else if (!strcmp(name, "sysupgrade-nokia_xs-010s-q/root")) {
			root.data = p; root.size = fsz;
		}
		p += ALIGN(fsz, 512);
	}
	if (!ctrl.data || !ka.data || !kb.data || !root.data || ctrl.size > 512) {
		snprintf(msg, mlen, "Missing Saturn sysupgrade tar members (CONTROL/kernelA/kernelB/root)");
		return -EINVAL;
	}
	/* Parse CONTROL lines */
	{
		char buf[516], *line = buf, *nl;
		bool ok_board = false, ok_ab = false;

		memcpy(buf, ctrl.data, ctrl.size);
		buf[ctrl.size] = 0;
		while (*line) {
			nl = strchr(line, '\n');
			if (nl)
				*nl = 0;
			if (!strcmp(line, "BOARD=nokia_xs-010s-q")) {
				ok_board = true;
			} else if (!strcmp(line, "SATURN_AB=1")) {
				ok_ab = true;
			} else {
				struct tar_member *m = NULL;
				char *s1, *s2;

				if (!strncmp(line, "kernelA ", 8)) m = &ka;
				else if (!strncmp(line, "kernelB ", 8)) m = &kb;
				else if (!strncmp(line, "root ", 5)) m = &root;
				if (m) {
					s1 = strchr(line, ' ');
					s2 = s1 ? strchr(s1 + 1, ' ') : NULL;
					if (!s2 || strlen(s2 + 1) != 64 ||
					    parse_hex64(s2 + 1, m->expect_sha)) {
						snprintf(msg, mlen, "Malformed CONTROL manifest");
						return -EINVAL;
					}
					m->expect_size = simple_strtoul(s1 + 1, NULL, 10);
					m->have_ctrl = true;
				}
			}
			if (!nl)
				break;
			line = nl + 1;
		}
		if (!ok_board || !ok_ab || !ka.have_ctrl || !kb.have_ctrl || !root.have_ctrl) {
			snprintf(msg, mlen, "Invalid Saturn BOARD/CONTROL metadata");
			return -EINVAL;
		}
	}
	/* Check sizes, alignment, magic, and SHA-256 of all 3 payloads in RAM */
	if (ka.size != ka.expect_size || kb.size != kb.expect_size || root.size != root.expect_size ||
	    !ka.size || !kb.size || !root.size ||
	    (ka.size % ERASE_SIZE) || (kb.size % ERASE_SIZE) || (root.size % ERASE_SIZE) ||
	    ka.size > 0x600000U || kb.size > 0x600000U || root.size > 0x1000000U) {
		snprintf(msg, mlen, "Size or erase-block alignment mismatch");
		return -EINVAL;
	}
	if (root.size >= 1028 && get_unaligned_le32(root.data + 1024) == 0xe0f5e1e2U)
		fs = "erofs";
	else if (root.size >= 96 && !memcmp(root.data, "hsqs", 4))
		fs = "squashfs";
	else {
		snprintf(msg, mlen, "Unknown rootfs format (expected erofs or squashfs)");
		return -EINVAL;
	}
	if (get_unaligned_be32(ka.data) != 0x27051956U ||
	    get_unaligned_be32(kb.data) != 0x27051956U ||
	    memcmp(ka.data + 32, "Saturn-A mtdblock4", 18) ||
	    memcmp(kb.data + 32, "Saturn-B mtdblock7", 18)) {
		snprintf(msg, mlen, "Invalid Saturn kernel uImage header");
		return -EINVAL;
	}
	puts("Web Failsafe: verifying SHA-256 of uploaded image...\n");
	if (!sha256_matches(ka.data, ka.size, ka.expect_sha) ||
	    !sha256_matches(kb.data, kb.size, kb.expect_sha) ||
	    !sha256_matches(root.data, root.size, root.expect_sha)) {
		snprintf(msg, mlen, "SHA-256 verification FAILED; flash untouched");
		return -EINVAL;
	}
	if (slot < 0) {
		int cur = -1;

		if (!flash_open_quiet()) {
			cur = saturn_selected_slot();
			flash_close_quiet();
		}
		slot = cur == 0 ? 1 : 0;
	}
	k = slot ? &kb : &ka;
	k_off = slot ? 0x3500000U : 0x0600000U;
	r_off = slot ? 0x3b00000U : 0x0c00000U;
	printf("Web Failsafe: flashing Slot %c (%s, kernel=%u root=%u)...\n",
	       'A' + slot, fs, k->size, root.size);
	if (flash_open()) {
		snprintf(msg, mlen, "SPI-NAND open failed");
		return -EIO;
	}
	ret = flash_write_region(r_off, 0x2800000U, root.data, root.size, VERIFY_BUF);
	if (!ret)
		ret = flash_write_region(k_off, 0x600000U, k->data, k->size, VERIFY_BUF);
	if (flash_close() && !ret)
		ret = -EIO;
	if (ret) {
		snprintf(msg, mlen, "NAND write/verify failed on Slot %c (%d)", 'A' + slot, ret);
		return ret;
	}
	if (saturn_commit_slot(slot, fs, true)) {
		snprintf(msg, mlen, "Flashed Slot %c, but saving U-Boot env failed", 'A' + slot);
		return -EIO;
	}
	snprintf(msg, mlen, "Flashed Slot %c (%s, SHA-256 verified, bootcount armed). Rebooting...",
		 'A' + slot, fs);
	return 0;
}

static const u8 *mem_find(const u8 *hay, u32 hlen, const char *needle, u32 nlen)
{
	u32 i;

	if (!nlen || nlen > hlen)
		return NULL;
	for (i = 0; i + nlen <= hlen; i++) {
		if (hay[i] == (u8)needle[0] && !memcmp(hay + i, needle, nlen))
			return hay + i;
	}
	return NULL;
}

static int parse_and_flash_upload(const u8 *req, u32 hdr_len, u32 body_len,
				  char *msg, size_t mlen)
{
	char bnd_str[96], marker[100];
	const char *ct;
	const u8 *body = req + hdr_len;
	const u8 *p, *body_end = body + body_len;
	const u8 *fw_data = NULL;
	u32 fw_len = 0;
	int req_slot = -1;
	bool force_uboot2 = false;
	u32 mlen_b;

	/* Locate boundary= in headers */
	ct = (const char *)mem_find(req, hdr_len, "boundary=", 9);
	if (!ct) {
		snprintf(msg, mlen, "Missing multipart boundary");
		return -EINVAL;
	}
	ct += 9;
	if (*ct == '"')
		ct++;
	{
		size_t i = 0;

		while (i + 1 < sizeof(bnd_str) && ct[i] && ct[i] != '\r' &&
		       ct[i] != '\n' && ct[i] != ';' && ct[i] != '"') {
			bnd_str[i] = ct[i];
			i++;
		}
		bnd_str[i] = 0;
	}
	snprintf(marker, sizeof(marker), "--%s", bnd_str);
	mlen_b = strlen(marker);
	p = mem_find(body, body_len, marker, mlen_b);
	while (p) {
		const u8 *part_hdr, *part_data, *next;
		u32 part_hlen, part_dlen;

		p += mlen_b;
		if (p + 2 > body_end || (p[0] == '-' && p[1] == '-'))
			break;
		if (p[0] == '\r' && p[1] == '\n')
			p += 2;
		part_hdr = p;
		part_data = mem_find(part_hdr, (u32)(body_end - part_hdr), "\r\n\r\n", 4);
		if (!part_data)
			break;
		part_hlen = (u32)(part_data - part_hdr);
		part_data += 4;
		next = mem_find(part_data, (u32)(body_end - part_data), marker, mlen_b);
		if (!next)
			break;
		part_dlen = (u32)(next - part_data);
		if (part_dlen >= 2 && part_data[part_dlen - 2] == '\r' &&
		    part_data[part_dlen - 1] == '\n')
			part_dlen -= 2;
		if (mem_find(part_hdr, part_hlen, "name=\"target\"", 13)) {
			if (part_dlen == 1 && part_data[0] == 'A')
				req_slot = 0;
			else if (part_dlen == 1 && part_data[0] == 'B')
				req_slot = 1;
			else if (part_dlen == 6 && !memcmp(part_data, "uboot2", 6))
				force_uboot2 = true;
		} else if (mem_find(part_hdr, part_hlen, "name=\"firmware\"", 15)) {
			fw_data = part_data;
			fw_len = part_dlen;
		}
		p = next;
	}
	if (!fw_data || fw_len < 192) {
		snprintf(msg, mlen, "No firmware file received");
		return -EINVAL;
	}
	if (force_uboot2 || get_unaligned_be32(fw_data) == 0x27051956U)
		return flash_uboot2_image(fw_data, fw_len, msg, mlen);
	return flash_sysupgrade_tar(fw_data, fw_len, req_slot, msg, mlen);
}

/* ---- HTTP response builders ---- */

static void build_http_resp(int code, const char *status, const char *body)
{
	u32 blen = strlen(body);

	conn.resp_len = snprintf(conn.resp, sizeof(conn.resp),
				 "HTTP/1.1 %d %s\r\n"
				 "Content-Type: text/html; charset=utf-8\r\n"
				 "Content-Length: %u\r\n"
				 "Connection: close\r\n\r\n%s",
				 code, status, blen, body);
	conn.resp_sent = 0;
}

static void handle_http_request(void)
{
	static char html[3600];
	char msg[200];
	const char *req = (const char *)UPLOAD_BUF;

	if (!strncmp(req, "GET / ", 6) || !strncmp(req, "GET /index", 10)) {
		int cur = -1;
		const char *fs_a = "none", *fs_b = "none";
		ulong ua = env_get_ulong("upgrade_available", 10, 0);
		ulong bc = env_get_ulong("bootcount", 10, 0);
		ulong bl = env_get_ulong("bootlimit", 10, 3);

		if (!flash_open_quiet()) {
			cur = saturn_selected_slot();
			fs_a = saturn_root_type(0) ?: "none";
			fs_b = saturn_root_type(1) ?: "none";
			flash_close_quiet();
		}
		snprintf(html, sizeof(html),
			 "<!doctype html><html><head><meta charset=utf-8>"
			 "<meta name=viewport content='width=device-width,initial-scale=1'>"
			 "<title>Saturn U-Boot Web Failsafe</title>"
			 "<style>body{font-family:sans-serif;max-width:560px;margin:24px auto;padding:0 12px;color:#222}"
			 ".c{border:1px solid #ddd;border-radius:8px;padding:16px;margin:12px 0}"
			 "button,select,input{font-size:14px;padding:6px 10px;margin:4px 0}"
			 "button{background:#1677ff;color:#fff;border:0;border-radius:4px;cursor:pointer}"
			 "#p{width:100%%;height:14px;display:none}</style></head><body>"
			 "<h2>Nokia XS-010S-Q &middot; U-Boot 2026.10 Web Failsafe</h2>"
			 "<div class=c><b>Active Slot:</b> %s &nbsp;|&nbsp; <b>Slot A:</b> %s &nbsp;|&nbsp; <b>Slot B:</b> %s<br>"
			 "<b>Bootcount:</b> %lu / %lu (upgrade_available=%lu)<br>"
			 "<b>MAC:</b> %02x:%02x:%02x:%02x:%02x:%02x</div>"
			 "<div class=c><h3>Firmware / U-Boot Upload</h3>"
			 "<form id=f method=post action=/upload enctype=multipart/form-data>"
			 "Target: <select name=target><option value=auto>Auto (inactive A/B slot)</option>"
			 "<option value=A>Slot A</option><option value=B>Slot B</option>"
			 "<option value=uboot2>U-Boot (mtd12 uboot2)</option></select><br>"
			 "<input type=file name=firmware required><br>"
			 "<button type=submit>Upload &amp; Flash</button></form>"
			 "<progress id=p max=100 value=0></progress><pre id=s></pre></div>"
			 "<div class=c><h3>Slot Control</h3>"
			 "<form style=display:inline method=post action=/slot><input type=hidden name=slot value=A><button>Switch to A</button></form> "
			 "<form style=display:inline method=post action=/slot><input type=hidden name=slot value=B><button>Switch to B</button></form> "
			 "<form style=display:inline method=post action=/reboot><button style=background:#d9534f>Reboot</button></form></div>"
			 "<script>f.onsubmit=function(e){e.preventDefault();var x=new XMLHttpRequest();p.style.display='block';"
			 "x.upload.onprogress=function(v){if(v.lengthComputable){p.value=v.loaded*100/v.total;s.textContent='Uploading '+Math.round(p.value)+'%%...';}};"
			 "x.onload=function(){s.textContent=x.responseText.replace(/<[^>]+>/g,' ');};"
			 "x.open('POST','/upload');x.send(new FormData(f));};</script></body></html>",
			 cur == 0 ? "A" : cur == 1 ? "B" : "unknown",
			 fs_a, fs_b, bc, bl ? bl : 3, ua,
			 my_mac[0], my_mac[1], my_mac[2], my_mac[3], my_mac[4], my_mac[5]);
		build_http_resp(200, "OK", html);
	} else if (!strncmp(req, "POST /upload ", 13)) {
		int ret = parse_and_flash_upload(UPLOAD_BUF, conn.hdr_len,
						 conn.rx_len - conn.hdr_len,
						 msg, sizeof(msg));
		snprintf(html, sizeof(html), "<html><body><h3>%s</h3><p>%s</p><a href=/>Back</a></body></html>",
			 ret ? "Flash Error" : "Flash Success", msg);
		build_http_resp(ret ? 400 : 200, ret ? "Bad Request" : "OK", html);
		if (!ret)
			conn.want_reboot = true;
	} else if (!strncmp(req, "POST /slot ", 11)) {
		const u8 *body = UPLOAD_BUF + conn.hdr_len;
		u32 blen = conn.rx_len - conn.hdr_len;
		int slot = mem_find(body, blen, "slot=B", 6) ? 1 :
			   mem_find(body, blen, "slot=A", 6) ? 0 : -1;
		const char *fs = NULL;

		if (slot >= 0 && !flash_open_quiet()) {
			fs = saturn_root_type(slot);
			flash_close_quiet();
		}
		if (slot >= 0 && fs && !saturn_commit_slot(slot, fs, false)) {
			snprintf(html, sizeof(html),
				 "<html><body><h3>Switched next boot to Slot %c (%s)</h3><a href=/>Back</a></body></html>",
				 'A' + slot, fs);
			build_http_resp(200, "OK", html);
		} else {
			build_http_resp(400, "Bad Request",
					"<html><body><h3>Invalid slot or missing rootfs</h3><a href=/>Back</a></body></html>");
		}
	} else if (!strncmp(req, "POST /reboot ", 13)) {
		build_http_resp(200, "OK", "<html><body><h3>Rebooting...</h3></body></html>");
		conn.want_reboot = true;
	} else {
		build_http_resp(404, "Not Found", "<html><body><h3>404 Not Found</h3></body></html>");
	}
}

/* ---- Minimal TCP state machine (port 80) ---- */

static void tcp_send_seg(const u8 *dst_mac, u32 dst_ip, u16 dst_port,
			 u32 seq, u32 ack, u8 flags, const void *data, u32 dlen)
{
	u8 *t = tx_pkt + 34;
	u32 hdr = (flags & 0x02) ? 24 : 20;

	put_unaligned_be16(80, t + 0);
	put_unaligned_be16(dst_port, t + 2);
	put_unaligned_be32(seq, t + 4);
	put_unaligned_be32(ack, t + 8);
	t[12] = (u8)((hdr / 4) << 4);
	t[13] = flags;
	put_unaligned_be16(65535, t + 14);
	put_unaligned_be16(0, t + 16);
	put_unaligned_be16(0, t + 18);
	if (flags & 0x02) {
		t[20] = 2; t[21] = 4; put_unaligned_be16(1460, t + 22);
	}
	if (dlen)
		memcpy(t + hdr, data, dlen);
	put_unaligned_be16(tcp_udp_csum(WEB_IP, dst_ip, 6, t, hdr + dlen), t + 16);
	send_ipv4(dst_mac, dst_ip, 6, hdr + dlen);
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

	if (flags & 0x04) { /* RST */
		if (conn.state != TCP_LISTEN && sip == conn.peer_ip && sport == conn.peer_port)
			conn.state = TCP_LISTEN;
		return;
	}
	if (flags & 0x02) { /* SYN */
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
		if (conn.rx_len + dlen > SATURN_RESCUE_SIZE) {
			build_http_resp(413, "Payload Too Large",
					"<html><body><h3>Upload exceeds 24 MiB limit</h3></body></html>");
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
		if (proto == 1 && dip == WEB_IP) {
			handle_icmp(rx, 14, ihl, ip_len);
		} else if (proto == 17 && (dip == WEB_IP || dip == 0xffffffffU) &&
			   ip_len >= ihl + 8) {
			const u8 *udp = rx + 14 + ihl;

			if (get_unaligned_be16(udp + 2) == 67)
				handle_dhcp(rx, udp, ip_len - ihl);
		} else if (proto == 6 && dip == WEB_IP) {
			handle_tcp(rx, 14, ihl, ip_len);
		}
	}
}

static int bring_up_link(bool probe_only)
{
	static const char *const speeds[] = { "10000", "2500", "1000" };
	const char *orig = env_get("xfi_speed");
	char saved[16] = {0};
	int round, i, ret = -ENETDOWN;

	if (orig)
		strlcpy(saved, orig, sizeof(saved));
	saturn_set_link_timeout(probe_only ? 800 : 1500);
	for (round = 0; probe_only ? (round < 1) : !ctrlc(); round++) {
		if (saved[0]) {
			env_set("xfi_speed", saved);
			eth_halt();
			if (!eth_init()) {
				ret = 0;
				break;
			}
		}
		for (i = 0; i < ARRAY_SIZE(speeds); i++) {
			if (saved[0] && !strcmp(saved, speeds[i]))
				continue;
			env_set("xfi_speed", speeds[i]);
			eth_halt();
			if (!eth_init()) {
				printf("Web Failsafe: XFI1 link up at %s Mbps\n", speeds[i]);
				ret = 0;
				goto done;
			}
			if (ctrlc())
				goto done;
		}
	}
done:
	env_set("xfi_speed", saved[0] ? saved : NULL);
	saturn_set_link_timeout(5000);
	return ret;
}

int saturn_httpd(int probe_ms)
{
	struct eth_pdata *plat;
	ulong start_ms;
	bool dhcp_extended = false;

	memset(&conn, 0, sizeof(conn));
	memset(leases, 0, sizeof(leases));
	locked_in = (probe_ms <= 0);
	dhcp_acked = false;

	if (probe_ms > 0)
		printf("Web Failsafe window (%d s) on 192.168.1.1 (DHCP .100-.150)...\n",
		       probe_ms / 1000);
	else
		puts("Web Failsafe active: http://192.168.1.1 (DHCP 192.168.1.100-150, Ctrl-C to exit)\n");

	if (bring_up_link(probe_ms > 0)) {
		saturn_quiesce();
		return -ENETDOWN;
	}
	net_dev = eth_get_dev();
	plat = dev_get_plat(net_dev);
	memcpy(my_mac, plat->enetaddr, 6);

	start_ms = get_timer(0);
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
			if (!locked_in && dhcp_acked && !dhcp_extended) {
				dhcp_extended = true;
				probe_ms += 10000;
				puts("Web Failsafe: DHCP lease issued, extending window +10 s for http://192.168.1.1\n");
			}
			if (!was_locked && locked_in)
				puts("Web Failsafe triggered! Serving http://192.168.1.1\n");
		}
		if (conn.state == TCP_FIN_WAIT && conn.want_reboot &&
		    get_timer(conn.last_tx_ms) > 1000) {
			_machine_restart();
		}
		if (conn.state != TCP_LISTEN && get_timer(conn.last_rx_ms) > 15000)
			conn.state = TCP_LISTEN;
		if (!locked_in && get_timer(start_ms) >= (ulong)probe_ms)
			break;
	}
	eth_halt();
	saturn_quiesce();
	return 0;
}

static int do_httpd(struct cmd_tbl *cmd, int flag, int argc, char *const argv[])
{
	return saturn_httpd(0) ? CMD_RET_FAILURE : 0;
}

U_BOOT_CMD(httpd, 1, 0, do_httpd,
	   "start DHCP + HTTP Web Failsafe server on 192.168.1.1", "");
