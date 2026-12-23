/* SPDX-License-Identifier: GPL-2.0-only */
#include "tr069d.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

int tr069_conn_req_open(const char *ifname, uint16_t port)
{
	int one = 1, zero = 0;
	/* Prefer dual-stack AF_INET6 (accepts both IPv4 & IPv6), fallback to AF_INET */
	int fd = socket(AF_INET6, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd >= 0) {
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
		setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &zero, sizeof(zero));
		if (ifname && ifname[0] && strcmp(ifname, "lo") != 0 && strcmp(ifname, "any") != 0) {
			if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE,
				       ifname, (socklen_t)strlen(ifname) + 1) < 0) {
				tr069_log("WARN", "conn_req SO_BINDTODEVICE(%s) failed: %s",
					  ifname, strerror(errno));
				close(fd);
				fd = -1;
			}
		}
		if (fd >= 0) {
			struct sockaddr_in6 sa6 = { 0 };
			sa6.sin6_family = AF_INET6;
			sa6.sin6_port = htons(port);
			sa6.sin6_addr = (ifname && strcmp(ifname, "lo") == 0) ? in6addr_loopback : in6addr_any;
			if (bind(fd, (struct sockaddr *)&sa6, sizeof(sa6)) == 0 && listen(fd, 4) == 0)
				return fd;
			close(fd);
		}
	}

	fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;

	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

	struct sockaddr_in sa = { 0 };
	sa.sin_family = AF_INET;
	sa.sin_port = htons(port);
	if (ifname && strcmp(ifname, "lo") == 0) {
		inet_pton(AF_INET, "127.0.0.1", &sa.sin_addr);
	} else {
		sa.sin_addr.s_addr = htonl(INADDR_ANY);
		if (ifname && ifname[0] && strcmp(ifname, "any") != 0) {
			if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE,
				       ifname, (socklen_t)strlen(ifname) + 1) < 0) {
				tr069_log("WARN", "conn_req SO_BINDTODEVICE(%s) failed: %s",
					  ifname, strerror(errno));
				close(fd);
				return -1;
			}
		}
	}

	if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		tr069_log("WARN", "conn_req bind %s:%u failed: %s",
			  (ifname && ifname[0]) ? ifname : "0.0.0.0", port, strerror(errno));
		close(fd);
		return -1;
	}
	if (listen(fd, 4) < 0) {
		close(fd);
		return -1;
	}
	return fd;
}

static bool extract_kv(const char *s, const char *key, char *out, size_t sz)
{
	size_t kl = strlen(key);
	const char *p = s;
	while (*p) {
		while (*p == ' ' || *p == ',' || *p == '\t')
			p++;
		if (strncasecmp(p, key, kl) == 0 && p[kl] == '=') {
			p += kl + 1;
			if (*p == '"') {
				p++;
				const char *e = strchr(p, '"');
				if (!e)
					return false;
				size_t n = (size_t)(e - p);
				if (n >= sz)
					n = sz - 1;
				memcpy(out, p, n);
				out[n] = '\0';
				return true;
			}
			const char *e = p;
			while (*e && *e != ',' && *e != ' ' && *e != '\r' && *e != '\n')
				e++;
			size_t n = (size_t)(e - p);
			if (n >= sz)
				n = sz - 1;
			memcpy(out, p, n);
			out[n] = '\0';
			return true;
		}
		bool q = false;
		while (*p && (q || *p != ',')) {
			if (*p == '"')
				q = !q;
			p++;
		}
	}
	return false;
}

static bool verify_digest(const char *auth, const char *user, const char *pass,
			  const char *realm, const char *expected_nonce)
{
	char u[64] = "", nonce[128] = "", uri[128] = "", resp[64] = "";
	char qop[32] = "", nc[32] = "", cnonce[64] = "";

	extract_kv(auth, "username", u, sizeof(u));
	extract_kv(auth, "nonce", nonce, sizeof(nonce));
	extract_kv(auth, "uri", uri, sizeof(uri));
	extract_kv(auth, "response", resp, sizeof(resp));
	extract_kv(auth, "qop", qop, sizeof(qop));
	extract_kv(auth, "nc", nc, sizeof(nc));
	extract_kv(auth, "cnonce", cnonce, sizeof(cnonce));

	if (strcmp(u, user) != 0 || strcmp(nonce, expected_nonce) != 0)
		return false;

	char ha1_in[256], ha1[33], ha2_in[256], ha2[33];
	char calc_in[512], calc[33];

	snprintf(ha1_in, sizeof(ha1_in), "%s:%s:%s", user, realm, pass);
	tr069_md5_hex(ha1_in, strlen(ha1_in), ha1);

	snprintf(ha2_in, sizeof(ha2_in), "GET:%s", uri[0] ? uri : "/");
	tr069_md5_hex(ha2_in, strlen(ha2_in), ha2);

	if (qop[0])
		snprintf(calc_in, sizeof(calc_in), "%s:%s:%s:%s:%s:%s",
			 ha1, nonce, nc, cnonce, qop, ha2);
	else
		snprintf(calc_in, sizeof(calc_in), "%s:%s:%s", ha1, nonce, ha2);
	tr069_md5_hex(calc_in, strlen(calc_in), calc);

	return strcasecmp(calc, resp) == 0;
}

int tr069_conn_req_handle(int listen_fd, const struct tr069_runtime *rt)
{
	static char g_nonce[33] = "tr069dnonce000000000000000000001";
	static uint32_t g_nonce_seq = 0;

	int cfd = accept(listen_fd, NULL, NULL);
	if (cfd < 0)
		return 0;

	struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
	setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

	char buf[2048];
	ssize_t n = recv(cfd, buf, sizeof(buf) - 1, 0);
	if (n <= 0) {
		close(cfd);
		return 0;
	}
	buf[n] = '\0';

	bool authed = false;
	if (!rt->cfg.conn_req_user[0]) {
		authed = true;
	} else {
		const char *auth = strcasestr(buf, "\r\nAuthorization:");
		if (auth) {
			auth += 16;
			while (*auth == ' ')
				auth++;
			char line[512];
			const char *e = strstr(auth, "\r\n");
			size_t len = e ? (size_t)(e - auth) : strlen(auth);
			if (len >= sizeof(line))
				len = sizeof(line) - 1;
			memcpy(line, auth, len);
			line[len] = '\0';
			if (strncasecmp(line, "Digest ", 7) == 0) {
				authed = verify_digest(line + 7,
						       rt->cfg.conn_req_user,
						       rt->cfg.conn_req_pass,
						       "tr069", g_nonce);
			}
		}
	}

	if (!authed) {
		char seed[64];
		snprintf(seed, sizeof(seed), "%lu-%u",
			 (unsigned long)time(NULL), ++g_nonce_seq);
		tr069_md5_hex(seed, strlen(seed), g_nonce);
		char rsp[512];
		int rlen = snprintf(rsp, sizeof(rsp),
				    "HTTP/1.1 401 Unauthorized\r\n"
				    "WWW-Authenticate: Digest realm=\"tr069\", "
				    "qop=\"auth\", nonce=\"%s\"\r\n"
				    "Content-Length: 0\r\n"
				    "Connection: close\r\n\r\n",
				    g_nonce);
		(void)send(cfd, rsp, (size_t)rlen, MSG_NOSIGNAL);
		close(cfd);
		return 0;
	}

	static const char ok[] =
		"HTTP/1.1 200 OK\r\n"
		"Content-Length: 0\r\n"
		"Connection: close\r\n\r\n";
	(void)send(cfd, ok, sizeof(ok) - 1, MSG_NOSIGNAL);
	close(cfd);
	tr069_log("INFO", "Authenticated ConnectionRequest received");
	return 1;
}

/* Lightweight RFC 5389 STUN client + TR-069 Annex G UDPConnectionRequest */
int tr069_stun_open(const char *ifname, const char *source_ip)
{
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;
	int one = 1;
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (ifname && ifname[0] && strcmp(ifname, "lo") != 0 && strcmp(ifname, "any") != 0) {
		if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE,
			       ifname, (socklen_t)strlen(ifname) + 1) < 0) {
			tr069_log("WARN", "stun SO_BINDTODEVICE(%s) failed: %s",
				  ifname, strerror(errno));
			close(fd);
			return -1;
		}
	}
	struct sockaddr_in sa = { 0 };
	sa.sin_family = AF_INET;
	sa.sin_addr.s_addr = htonl(INADDR_ANY);
	if (source_ip && source_ip[0] && strcmp(source_ip, "127.0.0.1") != 0 &&
	    strchr(source_ip, ':') == NULL)
		(void)inet_pton(AF_INET, source_ip, &sa.sin_addr);
	sa.sin_port = htons(0);
	if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		close(fd);
		return -1;
	}
	return fd;
}

void tr069_stun_send_bind(int fd, const struct tr069_config *cfg)
{
	if (fd < 0 || !cfg->stun_enable || !cfg->stun_server[0])
		return;
	struct sockaddr_in dst = { 0 };
	dst.sin_family = AF_INET;
	dst.sin_port = htons(cfg->stun_port ? cfg->stun_port : 3478);
	if (inet_pton(AF_INET, cfg->stun_server, &dst.sin_addr) != 1)
		return;
	/* RFC 5389 20-byte Binding Request */
	uint8_t req[20] = {
		0x00, 0x01, 0x00, 0x00,
		0x21, 0x12, 0xa4, 0x42, /* Magic Cookie */
		0x54, 0x52, 0x30, 0x36, 0x39, 0x53, 0x54, 0x55,
		0x4e, 0x00, 0x00, 0x01,
	};
	(void)sendto(fd, req, sizeof(req), 0, (struct sockaddr *)&dst, sizeof(dst));
}

int tr069_stun_handle(int fd, struct tr069_runtime *rt)
{
	uint8_t buf[1024];
	ssize_t n = recvfrom(fd, buf, sizeof(buf) - 1, 0, NULL, NULL);
	if (n <= 0)
		return 0;
	buf[n] = '\0';

	/* TR-069 Annex G UDPConnectionRequest: HTTP GET over UDP */
	if (n >= 16 && strncmp((const char *)buf, "GET ", 4) == 0 &&
	    strstr((const char *)buf, "HTTP/1.1")) {
		tr069_log("INFO", "TR-069 UDPConnectionRequest received");
		return 1;
	}

	/* RFC 5389 STUN Binding Response (0x0101) */
	if (n >= 20 && buf[0] == 0x01 && buf[1] == 0x01) {
		size_t off = 20;
		while (off + 4 <= (size_t)n) {
			uint16_t atype = (uint16_t)((buf[off] << 8) | buf[off + 1]);
			uint16_t alen = (uint16_t)((buf[off + 2] << 8) | buf[off + 3]);
			off += 4;
			if (off + alen > (size_t)n)
				break;
			if ((atype == 0x0020 || atype == 0x0001) && alen >= 8 && buf[off + 1] == 0x01) {
				uint16_t port = (uint16_t)((buf[off + 2] << 8) | buf[off + 3]);
				uint8_t ip[4];
				memcpy(ip, buf + off + 4, 4);
				if (atype == 0x0020) { /* XOR-MAPPED-ADDRESS */
					port ^= 0x2112;
					ip[0] ^= 0x21; ip[1] ^= 0x12;
					ip[2] ^= 0xa4; ip[3] ^= 0x42;
				}
				char ipstr[32];
				snprintf(ipstr, sizeof(ipstr), "%u.%u.%u.%u",
					 ip[0], ip[1], ip[2], ip[3]);
				snprintf(rt->udp_cr_addr, sizeof(rt->udp_cr_addr),
					 "%s:%u", ipstr, (unsigned)port);
				rt->nat_detected = (strcmp(ipstr, rt->local_ip) != 0);
				tr069_log("INFO", "STUN mapped UDPConnectionRequestAddress=%s (NAT=%d)",
					  rt->udp_cr_addr, rt->nat_detected ? 1 : 0);
				break;
			}
			off += (size_t)((alen + 3) & ~3);
		}
	}
	return 0;
}
