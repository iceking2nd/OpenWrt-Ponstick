/* SPDX-License-Identifier: GPL-2.0-only */
#include "tr069d.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <net/if.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#ifdef HAVE_MBEDTLS
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/ssl.h>

struct tls_ctx {
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config conf;
	mbedtls_entropy_context entropy;
	mbedtls_ctr_drbg_context ctr_drbg;
	int fd;
};

static int tls_send_cb(void *ctx, const unsigned char *buf, size_t len)
{
	int fd = *(int *)ctx;
	ssize_t n = send(fd, buf, len, MSG_NOSIGNAL);
	if (n < 0)
		return (errno == EAGAIN || errno == EWOULDBLOCK) ?
			MBEDTLS_ERR_SSL_WANT_WRITE : -1;
	return (int)n;
}

static int tls_recv_cb(void *ctx, unsigned char *buf, size_t len)
{
	int fd = *(int *)ctx;
	ssize_t n = recv(fd, buf, len, 0);
	if (n < 0)
		return (errno == EAGAIN || errno == EWOULDBLOCK) ?
			MBEDTLS_ERR_SSL_WANT_READ : -1;
	return (int)n;
}
#endif

void tr069_http_init(struct tr069_http_conn *c)
{
	memset(c, 0, sizeof(*c));
	c->fd = -1;
}

void tr069_http_close(struct tr069_http_conn *c)
{
#ifdef HAVE_MBEDTLS
	if (c->tls) {
		struct tls_ctx *t = (struct tls_ctx *)c->tls;
		mbedtls_ssl_close_notify(&t->ssl);
		mbedtls_ssl_free(&t->ssl);
		mbedtls_ssl_config_free(&t->conf);
		mbedtls_ctr_drbg_free(&t->ctr_drbg);
		mbedtls_entropy_free(&t->entropy);
		free(t);
		c->tls = NULL;
	}
#endif
	if (c->fd >= 0) {
		close(c->fd);
		c->fd = -1;
	}
}

static int parse_url(const char *url, bool *is_https, char *host, size_t hsz,
		     uint16_t *port, char *path, size_t psz)
{
	const char *p = url;
	if (strncasecmp(p, "https://", 8) == 0) {
		*is_https = true;
		*port = 443;
		p += 8;
	} else if (strncasecmp(p, "http://", 7) == 0) {
		*is_https = false;
		*port = 80;
		p += 7;
	} else {
		return -1;
	}

	const char *slash = strchr(p, '/');
	const char *host_end = slash ? slash : p + strlen(p);
	if (*p == '[') {
		/* IPv6 literal: http://[2001:db8::1]:9090/path */
		const char *rb = memchr(p + 1, ']', (size_t)(host_end - (p + 1)));
		if (!rb)
			return -1;
		size_t hlen = (size_t)(rb - (p + 1));
		if (hlen == 0 || hlen >= hsz)
			return -1;
		memcpy(host, p + 1, hlen);
		host[hlen] = '\0';
		if (rb + 1 < host_end && rb[1] == ':')
			*port = (uint16_t)atoi(rb + 2);
	} else {
		const char *colon = memchr(p, ':', (size_t)(host_end - p));
		if (colon) {
			size_t hlen = (size_t)(colon - p);
			if (hlen == 0 || hlen >= hsz)
				return -1;
			memcpy(host, p, hlen);
			host[hlen] = '\0';
			*port = (uint16_t)atoi(colon + 1);
		} else {
			size_t hlen = (size_t)(host_end - p);
			if (hlen == 0 || hlen >= hsz)
				return -1;
			memcpy(host, p, hlen);
			host[hlen] = '\0';
		}
	}

	if (slash)
		snprintf(path, psz, "%s", slash);
	else
		snprintf(path, psz, "/");
	return 0;
}

/* Bind an outgoing socket to the management interface and, when known, to its
 * IPv4 address. SO_BINDTODEVICE forces the route lookup onto that interface
 * (its policy table); the explicit source bind also makes the IPv4 source
 * independent of additional addresses on the same device. */
static int bind_socket_to_source(int fd, const char *ifname, const char *source_ip)
{
	if (ifname && ifname[0] && strcmp(ifname, "any") != 0 &&
	    strcmp(ifname, "lo") != 0) {
		if (setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE,
			       ifname, (socklen_t)strlen(ifname) + 1) < 0) {
			tr069_log("ERR", "SO_BINDTODEVICE(%s) failed: %s",
				  ifname, strerror(errno));
			return -1;
		}
	}
	if (source_ip && source_ip[0] && strcmp(source_ip, "127.0.0.1") != 0 &&
	    strchr(source_ip, ':') == NULL) {
		struct sockaddr_in src = { 0 };
		src.sin_family = AF_INET;
		if (inet_pton(AF_INET, source_ip, &src.sin_addr) == 1) {
			if (bind(fd, (struct sockaddr *)&src, sizeof(src)) < 0) {
				tr069_log("ERR", "bind source %s failed: %s",
					  source_ip, strerror(errno));
				return -1;
			}
		}
	}
	return 0;
}

/* Minimal RFC 1035 IPv4 A-record lookup bound to the TR-069 management
 * interface, using DNS servers saved by DHCP (/var/run/omci-ng/tr069_dns).
 * Keeps global /etc/resolv.conf clean (network.mgmt.peerdns='0'). */
static int dns_query_one(const char *server_ip, const char *ifname,
			 const char *source_ip,
			 const char *host, struct in_addr *out)
{
	struct sockaddr_in dst = { 0 };
	dst.sin_family = AF_INET;
	dst.sin_port = htons(53);
	if (inet_pton(AF_INET, server_ip, &dst.sin_addr) != 1)
		return -1;

	uint8_t q[512];
	memset(q, 0, sizeof(q));
	uint16_t txid = (uint16_t)((getpid() ^ (unsigned)time(NULL)) & 0xffff);
	q[0] = (uint8_t)(txid >> 8);
	q[1] = (uint8_t)(txid & 0xff);
	q[2] = 0x01; /* RD=1 */
	q[5] = 0x01; /* QDCOUNT=1 */

	size_t off = 12;
	const char *p = host;
	while (*p) {
		const char *dot = strchr(p, '.');
		size_t llen = dot ? (size_t)(dot - p) : strlen(p);
		if (llen == 0 || llen > 63 || off + 1 + llen + 5 >= sizeof(q))
			return -1;
		q[off++] = (uint8_t)llen;
		memcpy(q + off, p, llen);
		off += llen;
		p = dot ? dot + 1 : p + llen;
	}
	q[off++] = 0x00;
	q[off++] = 0x00; q[off++] = 0x01; /* QTYPE = A */
	q[off++] = 0x00; q[off++] = 0x01; /* QCLASS = IN */

	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;
	struct timeval tv = { .tv_sec = 3, .tv_usec = 0 };
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	if (bind_socket_to_source(fd, ifname, source_ip) < 0) {
		close(fd);
		return -1;
	}

	uint8_t r[512];
	ssize_t n = -1;
	if (sendto(fd, q, off, 0, (struct sockaddr *)&dst, sizeof(dst)) == (ssize_t)off)
		n = recvfrom(fd, r, sizeof(r), 0, NULL, NULL);
	close(fd);

	if (n < 12)
		return -1;
	if (r[0] != q[0] || r[1] != q[1])
		return -1;
	if ((r[2] & 0x80) == 0 || (r[3] & 0x0f) != 0)
		return -1;

	uint16_t qd = (uint16_t)((r[4] << 8) | r[5]);
	uint16_t an = (uint16_t)((r[6] << 8) | r[7]);
	size_t pos = 12;
	for (uint16_t i = 0; i < qd; i++) {
		while (pos < (size_t)n && r[pos] != 0) {
			if ((r[pos] & 0xc0) == 0xc0) {
				pos += 2;
				goto q_done;
			}
			pos += 1u + r[pos];
		}
		if (pos >= (size_t)n)
			return -1;
		pos++;
q_done:
		pos += 4; /* QTYPE + QCLASS */
		if (pos > (size_t)n)
			return -1;
	}

	for (uint16_t i = 0; i < an && pos < (size_t)n; i++) {
		while (pos < (size_t)n && r[pos] != 0) {
			if ((r[pos] & 0xc0) == 0xc0) {
				pos += 2;
				goto rr_hdr;
			}
			pos += 1u + r[pos];
		}
		if (pos >= (size_t)n)
			return -1;
		pos++;
rr_hdr:
		if (pos + 10 > (size_t)n)
			return -1;
		uint16_t rtype = (uint16_t)((r[pos] << 8) | r[pos + 1]);
		uint16_t rclass = (uint16_t)((r[pos + 2] << 8) | r[pos + 3]);
		uint16_t rdlen = (uint16_t)((r[pos + 8] << 8) | r[pos + 9]);
		pos += 10;
		if (pos + rdlen > (size_t)n)
			return -1;
		if (rtype == 1 && rclass == 1 && rdlen == 4) {
			memcpy(&out->s_addr, r + pos, 4);
			return 0;
		}
		pos += rdlen;
	}
	return -1;
}

static int resolve_via_if_dns(const char *host, const char *ifname,
			      const char *source_ip, struct in_addr *out)
{
	if (inet_pton(AF_INET, host, out) == 1)
		return 0;

	FILE *f = fopen("/var/run/omci-ng/tr069_dns", "r");
	if (!f)
		return -1;
	char buf[256] = "";
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';

	char *save = NULL;
	for (char *tok = strtok_r(buf, " \t\r\n,", &save); tok;
	     tok = strtok_r(NULL, " \t\r\n,", &save)) {
		if (dns_query_one(tok, ifname, source_ip, host, out) == 0)
			return 0;
	}
	return -1;
}

static int http_connect(struct tr069_http_conn *c, const struct tr069_config *cfg)
{
	int fd = -1;
	struct in_addr resolved;

	if (resolve_via_if_dns(c->host, cfg->ifname, cfg->source_ip, &resolved) == 0) {
		fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (fd >= 0) {
			struct timeval tv = { .tv_sec = 15, .tv_usec = 0 };
			setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
			setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
			if (bind_socket_to_source(fd, cfg->ifname, cfg->source_ip) < 0) {
				close(fd);
				fd = -1;
			}
			if (fd >= 0) {
				struct sockaddr_in sa = { 0 };
				sa.sin_family = AF_INET;
				sa.sin_port = htons(c->port);
				sa.sin_addr = resolved;
				if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
					close(fd);
					fd = -1;
				}
			}
		}
	}

	if (fd < 0) {
		struct addrinfo hints = { 0 }, *res = NULL, *rp;
		char port_str[16];

		hints.ai_family = AF_INET;
		hints.ai_socktype = SOCK_STREAM;
		snprintf(port_str, sizeof(port_str), "%u", c->port);

		int gai = getaddrinfo(c->host, port_str, &hints, &res);
		if (gai != 0 || !res) {
			tr069_log("ERR", "DNS resolve failed for %s: %s",
				  c->host, gai_strerror(gai));
			return -1;
		}

		for (rp = res; rp; rp = rp->ai_next) {
			fd = socket(rp->ai_family, rp->ai_socktype | SOCK_CLOEXEC,
				    rp->ai_protocol);
			if (fd < 0)
				continue;

			struct timeval tv = { .tv_sec = 15, .tv_usec = 0 };
			setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
			setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

			if (bind_socket_to_source(fd, cfg->ifname, cfg->source_ip) < 0) {
				close(fd);
				fd = -1;
				continue;
			}

			if (connect(fd, rp->ai_addr, rp->ai_addrlen) == 0)
				break;
			close(fd);
			fd = -1;
		}
		freeaddrinfo(res);
	}
	if (fd < 0) {
		tr069_log("ERR", "TCP connect to %s:%u failed: %s",
			  c->host, c->port, strerror(errno));
		return -1;
	}
	c->fd = fd;

	if (c->is_https) {
#ifdef HAVE_MBEDTLS
		struct tls_ctx *t = calloc(1, sizeof(*t));
		if (!t) {
			tr069_http_close(c);
			return -1;
		}
		t->fd = fd;
		mbedtls_ssl_init(&t->ssl);
		mbedtls_ssl_config_init(&t->conf);
		mbedtls_entropy_init(&t->entropy);
		mbedtls_ctr_drbg_init(&t->ctr_drbg);

		const char *pers = "tr069d";
		if (mbedtls_ctr_drbg_seed(&t->ctr_drbg, mbedtls_entropy_func,
					  &t->entropy,
					  (const unsigned char *)pers,
					  strlen(pers)) != 0 ||
		    mbedtls_ssl_config_defaults(&t->conf,
						MBEDTLS_SSL_IS_CLIENT,
						MBEDTLS_SSL_TRANSPORT_STREAM,
						MBEDTLS_SSL_PRESET_DEFAULT) != 0) {
			free(t);
			tr069_http_close(c);
			return -1;
		}
		mbedtls_ssl_conf_authmode(&t->conf,
					  cfg->tls_insecure ?
					  MBEDTLS_SSL_VERIFY_NONE :
					  MBEDTLS_SSL_VERIFY_OPTIONAL);
		mbedtls_ssl_conf_rng(&t->conf, mbedtls_ctr_drbg_random,
				     &t->ctr_drbg);
		if (mbedtls_ssl_setup(&t->ssl, &t->conf) != 0) {
			free(t);
			tr069_http_close(c);
			return -1;
		}
		mbedtls_ssl_set_hostname(&t->ssl, c->host);
		mbedtls_ssl_set_bio(&t->ssl, &t->fd, tls_send_cb, tls_recv_cb,
				    NULL);

		int ret;
		while ((ret = mbedtls_ssl_handshake(&t->ssl)) != 0) {
			if (ret != MBEDTLS_ERR_SSL_WANT_READ &&
			    ret != MBEDTLS_ERR_SSL_WANT_WRITE) {
				tr069_log("ERR", "TLS handshake failed: -0x%x",
					  -ret);
				c->tls = t;
				tr069_http_close(c);
				return -1;
			}
		}
		c->tls = t;
#else
		tr069_log("ERR", "HTTPS requested but built without mbedTLS");
		tr069_http_close(c);
		return -1;
#endif
	}
	return 0;
}

static ssize_t io_write_all(struct tr069_http_conn *c, const void *buf,
			    size_t len)
{
	const uint8_t *p = (const uint8_t *)buf;
	size_t sent = 0;
	while (sent < len) {
		ssize_t n;
#ifdef HAVE_MBEDTLS
		if (c->tls) {
			struct tls_ctx *t = (struct tls_ctx *)c->tls;
			int r = mbedtls_ssl_write(&t->ssl, p + sent, len - sent);
			if (r == MBEDTLS_ERR_SSL_WANT_WRITE ||
			    r == MBEDTLS_ERR_SSL_WANT_READ)
				continue;
			n = r;
		} else
#endif
		{
			n = send(c->fd, p + sent, len - sent, MSG_NOSIGNAL);
		}
		if (n <= 0)
			return -1;
		sent += (size_t)n;
	}
	return (ssize_t)sent;
}

static ssize_t io_read_some(struct tr069_http_conn *c, void *buf, size_t cap)
{
#ifdef HAVE_MBEDTLS
	if (c->tls) {
		struct tls_ctx *t = (struct tls_ctx *)c->tls;
		for (;;) {
			int r = mbedtls_ssl_read(&t->ssl, buf, cap);
			if (r == MBEDTLS_ERR_SSL_WANT_READ ||
			    r == MBEDTLS_ERR_SSL_WANT_WRITE)
				continue;
			if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY)
				return 0;
			return r;
		}
	}
#endif
	return recv(c->fd, buf, cap, 0);
}

static void base64_encode(const char *in, char *out, size_t out_sz)
{
	static const char tbl[] =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t len = strlen(in), o = 0;
	for (size_t i = 0; i < len && o + 4 < out_sz; i += 3) {
		uint32_t v = ((uint32_t)(uint8_t)in[i]) << 16;
		if (i + 1 < len)
			v |= ((uint32_t)(uint8_t)in[i + 1]) << 8;
		if (i + 2 < len)
			v |= (uint32_t)(uint8_t)in[i + 2];
		out[o++] = tbl[(v >> 18) & 63];
		out[o++] = tbl[(v >> 12) & 63];
		out[o++] = (i + 1 < len) ? tbl[(v >> 6) & 63] : '=';
		out[o++] = (i + 2 < len) ? tbl[v & 63] : '=';
	}
	out[o] = '\0';
}

static bool extract_auth_kv(const char *hdr, const char *key, char *out,
			    size_t out_sz)
{
	size_t klen = strlen(key);
	const char *p = hdr;
	while (*p) {
		while (*p && (*p == ' ' || *p == ',' || *p == '\t'))
			p++;
		if (strncasecmp(p, key, klen) == 0 && p[klen] == '=') {
			p += klen + 1;
			if (*p == '"') {
				p++;
				const char *e = strchr(p, '"');
				if (!e)
					return false;
				size_t n = (size_t)(e - p);
				if (n >= out_sz)
					n = out_sz - 1;
				memcpy(out, p, n);
				out[n] = '\0';
				return true;
			} else {
				const char *e = p;
				while (*e && *e != ',' && *e != ' ' &&
				       *e != '\r' && *e != '\n')
					e++;
				size_t n = (size_t)(e - p);
				if (n >= out_sz)
					n = out_sz - 1;
				memcpy(out, p, n);
				out[n] = '\0';
				return true;
			}
		}
		/* skip to next comma */
		bool in_q = false;
		while (*p && (in_q || *p != ',')) {
			if (*p == '"')
				in_q = !in_q;
			p++;
		}
	}
	return false;
}

static void build_auth_header(struct tr069_http_conn *c,
			      const struct tr069_config *cfg,
			      char *out, size_t out_sz)
{
	out[0] = '\0';
	if (!cfg->acs_user[0])
		return;

	if (c->digest_valid) {
		char ha1_in[256], ha1[33], ha2_in[300], ha2[33];
		char resp_in[512], resp[33];
		char cnonce[17];
		c->nc++;
		snprintf(cnonce, sizeof(cnonce), "%08x%08x",
			 (unsigned)time(NULL), (unsigned)c->nc);

		snprintf(ha1_in, sizeof(ha1_in), "%s:%s:%s",
			 cfg->acs_user, c->realm, cfg->acs_pass);
		tr069_md5_hex(ha1_in, strlen(ha1_in), ha1);

		snprintf(ha2_in, sizeof(ha2_in), "POST:%s", c->path);
		tr069_md5_hex(ha2_in, strlen(ha2_in), ha2);

		if (c->qop[0]) {
			snprintf(resp_in, sizeof(resp_in),
				 "%s:%s:%08x:%s:auth:%s",
				 ha1, c->nonce, c->nc, cnonce, ha2);
			tr069_md5_hex(resp_in, strlen(resp_in), resp);
			snprintf(out, out_sz,
				 "Authorization: Digest username=\"%s\", "
				 "realm=\"%s\", nonce=\"%s\", uri=\"%s\", "
				 "qop=auth, nc=%08x, cnonce=\"%s\", "
				 "response=\"%s\"%s%s%s\r\n",
				 cfg->acs_user, c->realm, c->nonce, c->path,
				 c->nc, cnonce, resp,
				 c->opaque[0] ? ", opaque=\"" : "",
				 c->opaque[0] ? c->opaque : "",
				 c->opaque[0] ? "\"" : "");
		} else {
			snprintf(resp_in, sizeof(resp_in), "%s:%s:%s",
				 ha1, c->nonce, ha2);
			tr069_md5_hex(resp_in, strlen(resp_in), resp);
			snprintf(out, out_sz,
				 "Authorization: Digest username=\"%s\", "
				 "realm=\"%s\", nonce=\"%s\", uri=\"%s\", "
				 "response=\"%s\"\r\n",
				 cfg->acs_user, c->realm, c->nonce, c->path,
				 resp);
		}
	} else if (c->use_basic) {
		char up[160], b64[256];
		snprintf(up, sizeof(up), "%s:%s", cfg->acs_user, cfg->acs_pass);
		base64_encode(up, b64, sizeof(b64));
		snprintf(out, out_sz, "Authorization: Basic %s\r\n", b64);
	}
}

static int decode_chunked(const char *src, size_t src_len,
			  char *dst, size_t dst_cap, size_t *out_len)
{
	size_t pos = 0, out = 0;
	while (pos < src_len) {
		const char *crlf = strstr(src + pos, "\r\n");
		if (!crlf)
			return -1;
		size_t chunk_sz = (size_t)strtoul(src + pos, NULL, 16);
		pos = (size_t)(crlf - src) + 2;
		if (chunk_sz == 0) {
			dst[out] = '\0';
			*out_len = out;
			return 0;
		}
		if (pos + chunk_sz + 2 > src_len)
			return -1;
		if (out + chunk_sz >= dst_cap)
			chunk_sz = dst_cap - 1 - out;
		memcpy(dst + out, src + pos, chunk_sz);
		out += chunk_sz;
		pos += chunk_sz + 2;
	}
	return -1;
}

static int http_roundtrip(struct tr069_http_conn *c,
			  const struct tr069_config *cfg,
			  const char *soap_body, size_t body_len,
			  int *http_status,
			  char *resp_buf, size_t resp_cap, size_t *resp_len,
			  char *www_auth, size_t www_auth_sz,
			  bool *conn_close)
{
	char auth_hdr[768];
	char req_hdr[1536];

	*www_auth = '\0';
	*conn_close = false;
	*resp_len = 0;

	if (c->fd < 0 && http_connect(c, cfg) != 0)
		return -1;

	build_auth_header(c, cfg, auth_hdr, sizeof(auth_hdr));

	int hlen = snprintf(req_hdr, sizeof(req_hdr),
			    "POST %s HTTP/1.1\r\n"
			    "Host: %s:%u\r\n"
			    "User-Agent: tr069d/1.0\r\n"
			    "Connection: keep-alive\r\n"
			    "%s%s%s"
			    "%s"
			    "%s"
			    "Content-Length: %zu\r\n"
			    "\r\n",
			    c->path, c->host, c->port,
			    c->cookie[0] ? "Cookie: " : "",
			    c->cookie[0] ? c->cookie : "",
			    c->cookie[0] ? "\r\n" : "",
			    auth_hdr,
			    body_len ? "Content-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"\"\r\n" : "",
			    body_len);

	if (io_write_all(c, req_hdr, (size_t)hlen) < 0)
		return -2;
	if (body_len > 0 && io_write_all(c, soap_body, body_len) < 0)
		return -2;

	/* Read headers + body */
	char *raw = malloc(TR069_HTTP_BUF_MAX);
	if (!raw)
		return -1;
	size_t total = 0;
	char *hdr_end = NULL;

	while (total + 1 < TR069_HTTP_BUF_MAX) {
		ssize_t n = io_read_some(c, raw + total,
					 TR069_HTTP_BUF_MAX - 1 - total);
		if (n <= 0) {
			if (total == 0) {
				free(raw);
				return -2;
			}
			break;
		}
		total += (size_t)n;
		raw[total] = '\0';
		if (!hdr_end) {
			hdr_end = strstr(raw, "\r\n\r\n");
			if (hdr_end)
				break;
		}
	}
	if (!hdr_end) {
		free(raw);
		return -1;
	}

	size_t hdr_bytes = (size_t)(hdr_end - raw) + 4;
	*hdr_end = '\0';

	/* Parse status line */
	*http_status = 0;
	char *sp = strchr(raw, ' ');
	if (sp)
		*http_status = atoi(sp + 1);

	/* Parse headers */
	long content_len = -1;
	bool chunked = false;
	char *line = strstr(raw, "\r\n");
	while (line) {
		line += 2;
		char *next = strstr(line, "\r\n");
		if (next)
			*next = '\0';
		if (strncasecmp(line, "Content-Length:", 15) == 0) {
			content_len = strtol(line + 15, NULL, 10);
		} else if (strncasecmp(line, "Transfer-Encoding:", 18) == 0 &&
			   strstr(line + 18, "chunked")) {
			chunked = true;
		} else if (strncasecmp(line, "Connection:", 11) == 0 &&
			   strcasestr(line + 11, "close")) {
			*conn_close = true;
		} else if (strncasecmp(line, "Set-Cookie:", 11) == 0) {
			const char *v = line + 11;
			while (*v == ' ')
				v++;
			const char *semi = strchr(v, ';');
			size_t clen = semi ? (size_t)(semi - v) : strlen(v);
			if (clen > 0 && clen < sizeof(c->cookie)) {
				memcpy(c->cookie, v, clen);
				c->cookie[clen] = '\0';
			}
		} else if (strncasecmp(line, "WWW-Authenticate:", 17) == 0) {
			const char *v = line + 17;
			while (*v == ' ')
				v++;
			snprintf(www_auth, www_auth_sz, "%s", v);
		}
		line = next;
	}

	/* Read remaining body */
	size_t have_body = total - hdr_bytes;
	if (*http_status == 204 || content_len == 0) {
		resp_buf[0] = '\0';
		*resp_len = 0;
	} else if (chunked) {
		for (;;) {
			if (decode_chunked(raw + hdr_bytes, have_body,
					   resp_buf, resp_cap, resp_len) == 0)
				break;
			if (total + 1 >= TR069_HTTP_BUF_MAX)
				break;
			ssize_t n = io_read_some(c, raw + total,
						 TR069_HTTP_BUF_MAX - 1 - total);
			if (n <= 0)
				break;
			total += (size_t)n;
			have_body = total - hdr_bytes;
			raw[total] = '\0';
		}
	} else if (content_len > 0) {
		while ((long)have_body < content_len &&
		       total + 1 < TR069_HTTP_BUF_MAX) {
			ssize_t n = io_read_some(c, raw + total,
						 TR069_HTTP_BUF_MAX - 1 - total);
			if (n <= 0)
				break;
			total += (size_t)n;
			have_body = total - hdr_bytes;
		}
		size_t cp = have_body;
		if (cp >= resp_cap)
			cp = resp_cap - 1;
		memcpy(resp_buf, raw + hdr_bytes, cp);
		resp_buf[cp] = '\0';
		*resp_len = cp;
	} else {
		/* Read until EOF */
		while (total + 1 < TR069_HTTP_BUF_MAX) {
			ssize_t n = io_read_some(c, raw + total,
						 TR069_HTTP_BUF_MAX - 1 - total);
			if (n <= 0)
				break;
			total += (size_t)n;
			have_body = total - hdr_bytes;
		}
		size_t cp = have_body;
		if (cp >= resp_cap)
			cp = resp_cap - 1;
		memcpy(resp_buf, raw + hdr_bytes, cp);
		resp_buf[cp] = '\0';
		*resp_len = cp;
		*conn_close = true;
	}

	free(raw);
	return 0;
}

int tr069_http_post_soap(struct tr069_http_conn *c,
			 const struct tr069_config *cfg,
			 const char *soap_body, size_t body_len,
			 int *http_status,
			 char *resp_buf, size_t resp_cap, size_t *resp_len)
{
	if (!c->host[0]) {
		if (parse_url(cfg->acs_url, &c->is_https, c->host,
			      sizeof(c->host), &c->port, c->path,
			      sizeof(c->path)) != 0) {
			tr069_log("ERR", "Invalid ACS URL: %s", cfg->acs_url);
			return -1;
		}
	}

	for (int attempt = 0; attempt < 3; attempt++) {
		char www_auth[512];
		bool conn_close = false;
		int rc = http_roundtrip(c, cfg, soap_body, body_len,
					http_status, resp_buf, resp_cap,
					resp_len, www_auth, sizeof(www_auth),
					&conn_close);
		if (rc == -2) {
			/* Stale keep-alive socket: reconnect once */
			tr069_http_close(c);
			continue;
		}
		if (rc < 0) {
			tr069_http_close(c);
			return -1;
		}
		if (conn_close)
			tr069_http_close(c);

		if (*http_status == 401 && www_auth[0] && attempt < 2) {
			if (strncasecmp(www_auth, "Digest", 6) == 0) {
				c->digest_valid = true;
				c->use_basic = false;
				c->nc = 0;
				c->realm[0] = c->nonce[0] = c->qop[0] =
					c->opaque[0] = '\0';
				extract_auth_kv(www_auth + 6, "realm",
						c->realm, sizeof(c->realm));
				extract_auth_kv(www_auth + 6, "nonce",
						c->nonce, sizeof(c->nonce));
				extract_auth_kv(www_auth + 6, "qop",
						c->qop, sizeof(c->qop));
				extract_auth_kv(www_auth + 6, "opaque",
						c->opaque, sizeof(c->opaque));
				continue;
			} else if (strncasecmp(www_auth, "Basic", 5) == 0) {
				c->use_basic = true;
				c->digest_valid = false;
				continue;
			}
		}
		return 0;
	}
	return -1;
}
