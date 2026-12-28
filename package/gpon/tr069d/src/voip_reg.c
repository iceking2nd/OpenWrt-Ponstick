/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Query the Asterisk remote console socket for the IMS PJSIP outbound
 * registration state and print it as one JSON object.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#define CTL_PATH "/var/run/asterisk/asterisk.ctl"
#define REQUEST  "cli quit after pjsip show registrations"
#define RESP_MAX (64u * 1024u)

static void json_escape(FILE *f, const char *s)
{
	unsigned char c;

	fputc('"', f);
	while (s && (c = (unsigned char)*s++) != '\0') {
		switch (c) {
		case '"': fputs("\\\"", f); break;
		case '\\': fputs("\\\\", f); break;
		case '\b': fputs("\\b", f); break;
		case '\f': fputs("\\f", f); break;
		case '\n': fputs("\\n", f); break;
		case '\r': fputs("\\r", f); break;
		case '\t': fputs("\\t", f); break;
		default:
			if (c < 0x20)
				fprintf(f, "\\u%04x", c);
			else
				fputc(c, f);
			break;
		}
	}
	fputc('"', f);
}

static void emit_error(const char *msg)
{
	fputs("{\"available\":false,\"registered\":false,\"status\":\"\",\"error\":", stdout);
	json_escape(stdout, msg);
	fputs("}\n", stdout);
}

/* Remove NULs, CRs and ANSI terminal control sequences from the CLI reply. */
static void clean_reply(const unsigned char *in, size_t in_len, char *out, size_t out_cap)
{
	size_t i = 0, o = 0;

	while (i < in_len && o + 1 < out_cap) {
		unsigned char c = in[i++];

		if (c == '\0' || c == '\r')
			continue;
		if (c == 0x1b) {
			if (i < in_len && in[i] == '[') {
				i++;
				while (i < in_len) {
					unsigned char e = in[i++];
					if (e >= 0x40 && e <= 0x7e)
						break;
				}
			} else if (i < in_len) {
				i++;
			}
			continue;
		}
		out[o++] = (char)c;
	}
	out[o] = '\0';
}

static int parse_ims_registration(const char *text, char *server, size_t server_sz,
				  char *auth, size_t auth_sz, char *status, size_t status_sz)
{
	char *copy = strdup(text);
	char *line, *save = NULL;
	int found = 0;

	if (!copy)
		return 0;
	server[0] = auth[0] = status[0] = '\0';
	for (line = strtok_r(copy, "\n", &save); line;
	     line = strtok_r(NULL, "\n", &save)) {
		char *tok, *tsave = NULL;
		const char *mark = strstr(line, "ims-reg/");

		if (!mark)
			continue;
		tok = strtok_r(line, " \t", &tsave);
		while (tok) {
			if (strncmp(tok, "ims-reg/", 8) == 0) {
				size_t off = 0;

				snprintf(server, server_sz, "%s", tok + 8);
				tok = strtok_r(NULL, " \t", &tsave);
				if (tok) {
					snprintf(auth, auth_sz, "%s", tok);
					tok = strtok_r(NULL, " \t", &tsave);
				}
				while (tok) {
					int n = snprintf(status + off,
							 off < status_sz ? status_sz - off : 0,
							 "%s%s", off ? " " : "", tok);
					if (n < 0 || off + (size_t)n >= status_sz)
						break;
					off += (size_t)n;
					tok = strtok_r(NULL, " \t", &tsave);
				}
				found = 1;
				break;
			}
			tok = strtok_r(NULL, " \t", &tsave);
		}
		if (found)
			break;
	}
	free(copy);
	return found;
}

static int connect_ctl(const char *path)
{
	struct sockaddr_un sa;
	struct timeval tv = { .tv_sec = 2, .tv_usec = 0 };
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

	if (fd < 0)
		return -1;
	memset(&sa, 0, sizeof(sa));
	sa.sun_family = AF_UNIX;
	if (snprintf(sa.sun_path, sizeof(sa.sun_path), "%s", path) >= (int)sizeof(sa.sun_path)) {
		close(fd);
		errno = ENAMETOOLONG;
		return -1;
	}
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
		int e = errno;
		close(fd);
		errno = e;
		return -1;
	}
	return fd;
}

int main(int argc, char **argv)
{
	const char *path = (argc > 1 && argv[1][0]) ? argv[1] : CTL_PATH;
	char greeting[512];
	size_t glen = 0;
	unsigned char *raw = NULL;
	char *text = NULL;
	size_t rlen = 0;
	int fd = connect_ctl(path);

	if (fd < 0) {
		char err[160];

		snprintf(err, sizeof(err), "connect %s: %s", path, strerror(errno));
		emit_error(err);
		return 0;
	}

	/* Read the server greeting line ("host/pid/version\n"). */
	while (glen < sizeof(greeting) - 1) {
		ssize_t n = recv(fd, greeting + glen, 1, 0);
		if (n <= 0)
			break;
		if (greeting[glen++] == '\n')
			break;
	}
	if (write(fd, REQUEST, sizeof(REQUEST)) != (ssize_t)sizeof(REQUEST)) {
		char err[160];

		snprintf(err, sizeof(err), "write %s: %s", path, strerror(errno));
		close(fd);
		emit_error(err);
		return 0;
	}

	raw = malloc(RESP_MAX);
	text = malloc(RESP_MAX);
	if (!raw || !text) {
		close(fd);
		free(raw);
		free(text);
		emit_error("out of memory");
		return 0;
	}
	while (rlen < RESP_MAX - 1) {
		ssize_t n = recv(fd, raw + rlen, RESP_MAX - 1 - rlen, 0);
		if (n > 0) {
			rlen += (size_t)n;
			continue;
		}
		if (n < 0 && errno == EINTR)
			continue;
		break;
	}
	close(fd);
	clean_reply(raw, rlen, text, RESP_MAX);
	free(raw);

	{
		char server[128] = "", auth[64] = "", status[160] = "";
		int found = parse_ims_registration(text, server, sizeof(server),
						   auth, sizeof(auth), status, sizeof(status));
		int registered = found && strncasecmp(status, "Registered", 10) == 0 &&
				 (status[10] == '\0' || status[10] == ' ' || status[10] == '(');

		printf("{\"available\":true,\"registered\":%s,\"name\":\"ims-reg\",\"server\":",
		       registered ? "true" : "false");
		json_escape(stdout, found ? server : "");
		fputs(",\"auth\":", stdout);
		json_escape(stdout, found ? auth : "");
		fputs(",\"status\":", stdout);
		json_escape(stdout, found ? status : "");
		fputs("}\n", stdout);
	}
	free(text);
	return 0;
}
