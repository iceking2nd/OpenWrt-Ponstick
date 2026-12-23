// SPDX-License-Identifier: GPL-2.0+
// Read-only userspace replay of a specific downstream test, never installs flows.
#include <arpa/inet.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <net/if.h>
#include <unistd.h>
#include "ca_saturn_hl_pair.h"

static int tuple(char *s, struct saturn_hl_tuple4 *t)
{
	char src[16], dst[16];
	unsigned int sport, dport;
	struct in_addr a, b;

	if (sscanf(s, "src=%15s dst=%15s sport=%u dport=%u",
		   src, dst, &sport, &dport) != 4 ||
	    sport > 65535 || dport > 65535 ||
	    inet_pton(AF_INET, src, &a) != 1 || inet_pton(AF_INET, dst, &b) != 1)
		return -1;
	*t = (struct saturn_hl_tuple4){ ntohl(a.s_addr), ntohl(b.s_addr), sport, dport };
	return 0;
}

static int mac(const char *s, __u8 *a)
{
	return sscanf(s, "%2hhx:%2hhx:%2hhx:%2hhx:%2hhx:%2hhx",
		      a, a+1, a+2, a+3, a+4, a+5) == 6 && saturn_hl_unicast(a);
}

static int read_path(struct saturn_hl_path *path)
{
	unsigned int gem, tcont, vid;
	char line[256], addr[18], dev[16];
	const char *files[] = { "/sys/class/net/ponwan/address", "/sys/class/net/eth0/address" };
	FILE *fp = fopen("/sys/class/saturn-pon/pon0/l3fe", "r");

	if (!fp)
		return 0;
	int n = fscanf(fp, "ponwan=cpu gem_slot=%u tcont=%u vid=%u", &gem, &tcont, &vid);
	fclose(fp);
	if (n != 3 || !gem || gem >= 128 || !tcont || tcont > 15 || vid != 111)
		return 0;
	path->gem = gem;
	path->tcont = tcont;
	path->vid = vid;
	for (unsigned int i = 0; i < 2; i++) {
		fp = fopen(files[i], "r");
		if (!fp)
			return 0;
		n = fgets(line, sizeof(line), fp) && mac(line, path->hop[i].src);
		fclose(fp);
		if (!n)
			return 0;
		path->hop[i].if_id = 62 + i;
	}
	fp = fopen("/proc/net/arp", "r");
	if (!fp)
		return 0;
	while (fgets(line, sizeof(line), fp)) {
		unsigned int flags;

		if (sscanf(line, "192.168.11.1 %*s %x %17s %*s %15s", &flags, addr, dev) == 3 &&
		    (flags & 2) && !strcmp(dev, "eth0") && mac(addr, path->hop[1].dst)) {
			fclose(fp);
			return 1;
		}
	}
	fclose(fp);
	return 0;
}

int main(void)
{
	struct ifreq req = { .ifr_name = "ppp-test" };
	struct sockaddr_in sa;
	struct saturn_hl_path path = { .ttl_cmd = 1, .pol_en = 3, .tpid = 1 };
	struct saturn_nat4 ct = { .lan_port = 6, .wan_port = 24, .path = &path };
	unsigned int sid, tcp = 0, udp = 0;
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	char line[1024], dev[16], peer[18];
	FILE *fp;

	if (!read_path(&path) || fd < 0 || ioctl(fd, SIOCGIFADDR, &req))
		return 2;
	memcpy(&sa, &req.ifr_addr, sizeof(sa));
	close(fd);
	fp = fopen("/proc/net/pppoe", "r");
	if (!fp)
		return 2;
	while (fgets(line, sizeof(line), fp)) {
		if (sscanf(line, "%x %17s %15s", &sid, peer, dev) != 3 || strcmp(dev, "ponwan"))
			continue;
		if (!sid || sid >= 65535 || ct.sid || !mac(peer, path.hop[0].dst))
			return 2;
		ct.sid = ntohs(sid);
	}
	fclose(fp);
	if (!ct.sid || !(fp = fopen("/proc/net/nf_conntrack", "r")))
		return 2;
	while (fgets(line, sizeof(line), fp)) {
		struct saturn_hl_pair p = {0};
		char *s = strstr(line, "src=192.168.11.1 dst=223.5.5.5 ");
		char *r;

		if (!s || s != strstr(line, "src=") || strstr(line, "UNREPLIED"))
			continue;
		ct.proto = strstr(line, " tcp ") ? 6 : strstr(line, " udp ") ? 17 : 0;
		if (!ct.proto || !(r = strstr(s + 4, "src=")) ||
		    tuple(s, &ct.original) || tuple(r, &ct.reply) ||
		    ct.reply.dst != ntohl(sa.sin_addr.s_addr))
			continue;
		if (saturn_nat4_build(&p, &ct) || !p.dir[0].match.tag || !p.dir[1].match.tag ||
		    p.action_mask != SATURN_HL_NAPT4 || !(p.dir[0].action.word[2] & 8) || !(p.dir[1].action.word[1] & 4))
			return 3;
		if (ct.proto == 6)
			tcp++;
		else
			udp++;
	}
	fclose(fp);
	printf("PPPoE NAPT4 + L3E replay (candidate ports, no hardware writes): tcp=%u udp=%u\n", tcp, udp);
	return !(tcp && udp);
}
