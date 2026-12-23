// SPDX-License-Identifier: GPL-2.0-only
/* Retain control headers only. For non-control protocols report the
 * session length and protocol number only. Drop PAP, CHAP and EAP. */
#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <net/if.h>
#include <netpacket/packet.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

int main(void)
{
	struct sock_filter code[] = {
		BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 12),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ETH_P_PPP_SES, 0, 8),
		BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 20),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0xc021, 7, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0x8021, 6, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0x8057, 5, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0xc023, 3, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0xc223, 2, 0),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, 0xc227, 1, 0),
		BPF_STMT(BPF_RET | BPF_K, 22),
		BPF_STMT(BPF_RET | BPF_K, 0),
		BPF_STMT(BPF_RET | BPF_K, 26),
	};
	struct sock_fprog filter = { sizeof(code) / sizeof(*code), code };
#ifdef FILTER_SELFTEST
	int pair[2];
	static const unsigned int protos[] = { 0xc021, 0x8021, 0x8057, 0xc023, 0xc223, 0xc227, 0x0021, 0x0057 };
	assert(!socketpair(AF_UNIX, SOCK_DGRAM, 0, pair));
	assert(!setsockopt(pair[1], SOL_SOCKET, SO_ATTACH_FILTER, &filter, sizeof(filter)));
	for (unsigned int i = 0; i < sizeof(protos) / sizeof(*protos); i++) {
		unsigned char frame[60] = { [12] = 0x88, [13] = 0x64, [14] = 0x11 };
		frame[20] = protos[i] >> 8;
		frame[21] = protos[i] & 0xff;
		assert(send(pair[0], frame, sizeof(frame), 0) == sizeof(frame));
		ssize_t n = recv(pair[1], frame, sizeof(frame), MSG_DONTWAIT);
		if (i < 3)
			assert(n == 26);
		else if (i >= 6)
			assert(n == 22);
		else
			assert(n == -1 && errno == EAGAIN);
	}
	puts("PPP phase filter checks passed");
	return 0;
#endif
	struct sockaddr_ll addr = { .sll_family = AF_PACKET,
		.sll_protocol = htons(ETH_P_ALL), .sll_ifindex = if_nametoindex("ponwan") };
	int fd = socket(AF_PACKET, SOCK_RAW, 0);
	if (fd < 0 || !addr.sll_ifindex ||
	    setsockopt(fd, SOL_SOCKET, SO_ATTACH_FILTER, &filter, sizeof(filter)) ||
	    bind(fd, (struct sockaddr *)&addr, sizeof(addr))) {
		perror("ponwan");
		return 1;
	}
	alarm(65);
	puts("ready");
	fflush(stdout);
	for (;;) {
		unsigned char p[26];
		socklen_t n = sizeof(addr);
		ssize_t len = recvfrom(fd, p, sizeof(p), 0, (struct sockaddr *)&addr, &n);
		if (len < 0)
			return 1;
		if (len == 22) {
			printf("%s proto=%02x%02x pppoe_len=%u\n",
			       addr.sll_pkttype == PACKET_OUTGOING ? "TX" : "RX",
			       p[20], p[21], p[18] * 256 + p[19]);
			fflush(stdout);
			continue;
		}
		if (len != 26)
			continue;
		printf("%s %02x%02x code=%u id=%u length=%u\n",
		       addr.sll_pkttype == PACKET_OUTGOING ? "TX" : "RX",
		       p[20], p[21], p[22], p[23], p[24] * 256 + p[25]);
		fflush(stdout);
	}
}
