/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_sys_uni.c — the UNI group's host seam for the DAEMON (SYS tier, MIPS only; never linked into the unit test).
 *
 * Installs struct omcid_uni_host (omcid_uni.h) at program start (a constructor: omcid_main.c needs no edit). Each hook is
 * the daemon-side equivalent of what stock2's omcid did itself (DATA: the stock2 VA at each hook):
 *   uci_get    — stock2 read UCI in-process (libuci + ucimap); ours: libuci in-process too (sysglue/uci_glue.c, the
 *                `uci -q get` answer: a list's items joined by a space, a section's type).
 *   net_set / net_remove — the OLT's IP-host addressing as netifd's dynamic interface (sysglue/ubus_glue.c: `network
 *                add_dynamic` / `network.interface.<name> remove`; OMCID-FIX(ip host via netifd), TASKS #675). stock2
 *                wrote it into network.host / host6 as an uncommitted UCI delta (@0x428a20..0x428af8), ran `ifup` through
 *                its usock root shell (@0x4339a0) and reverted the network package at an ME's shutdown (@0x428a88).
 *   if_hwaddr  — SIOCGIFHWADDR (0x8927) on an AF_INET datagram socket (stock2 @0x42aea0).
 *   if_addr4   — SIOCGIFADDR (0x8915) / SIOCGIFNETMASK (0x891b) (stock2 @0x41890c / @0x418868); an AF_INET6 answer is
 *                not copied (stock2's `cmpi v0,10`).
 *   if_ll6     — stock2 @0x42af08 walks getifaddrs() for an AF_INET6 fe80::/10 address whose interface name STARTS with
 *                <ifname> (strncmp over strlen(ifname): "host" also matches "host6"); ours reads /proc/net/if_inet6 with
 *                the same match (INFERENCE: the same addresses, possibly a different order when several match).
 *   read_file  — io_read_file.
 * PLUMBED, NOT EXERCISED here (no device in the test); the PURE side is tested through a recorder. */
#include "omcid_uni.h"
#include "io/io.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include <string.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/socket.h>
#include <sys/ioctl.h>

#if defined(__mips__)
#include "sysglue/omcid_glue.h"
#include "gpon/prx300.h"   /* prx300_iphost_mac, PRX300_MGMT_IFNAME (a PRX300's IP host device) */

#define AF_INET_ 2
#define SIOCGIFADDR_    0x8915u
#define SIOCGIFNETMASK_ 0x891bu
#define SIOCGIFHWADDR_  0x8927u

struct ifreq_ {           /* Linux struct ifreq on a 32-bit ABI: 16-byte name + a 16-byte union */
	char name[16];
	u8   u[16];
};

static long sys_uci_get(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	return omcid_glue_uci_get(path, out, cap);
}

static int sys_net_set(void *user, const char *name, const struct omcid_net_opt *o, u32 n)
{
	(void)user;
	if (omcid_glue_net_set(name, o, n) == 0)
		return 0;
	slog(LOG_WARNING, "[omcid] netifd: interface %s not handed over (the request queue is full)", name);
	return -1;
}

static int sys_net_remove(void *user, const char *name)
{
	(void)user;
	if (omcid_glue_net_remove(name) == 0)
		return 0;
	slog(LOG_WARNING, "[omcid] netifd: interface %s not removed (the request queue is full)", name);
	return -1;
}

static int ifreq_ioctl(const char *ifname, u32 req, struct ifreq_ *r)
{
	int fd, rc;
	memset(r, 0, sizeof *r);
	memcpy(r->name, ifname, strnlen(ifname, sizeof r->name - 1));
	fd = socket(AF_INET_, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -1;
	rc = ioctl(fd, req, r);
	close(fd);
	return rc < 0 ? -1 : 0;
}

static int sys_if_hwaddr(void *user, const char *ifname, u8 mac[6])
{
	struct ifreq_ r;
	(void)user;
	if (ifreq_ioctl(ifname, SIOCGIFHWADDR_, &r) != 0) {
		/* PRX300: THE IP host's device is pon_mgmt (omcid_me_uni.c iph_dev), which exists only with a management VLAN; with
		 * none, ME 134 / 347 read zeros — report the MAC the module's stock firmware (MaxLinear's, as 8311 builds it) reports
		 * there (prx300.h prx300_iphost_mac). A pon_mgmt that exists answers from its own MAC, as before */
		if (prx300_is_active() && strcmp(ifname, PRX300_MGMT_IFNAME) == 0 && prx300_iphost_mac(mac) == 0)
			return 0;
		return -1;
	}
	memcpy(mac, r.u + 2, 6);   /* sockaddr.sa_data */
	return 0;
}

static int sys_if_addr4(void *user, const char *ifname, int netmask, u8 out[4])
{
	struct ifreq_ r;
	u16 fam;
	(void)user;
	if (ifreq_ioctl(ifname, netmask ? SIOCGIFNETMASK_ : SIOCGIFADDR_, &r) != 0)
		return -1;
	memcpy(&fam, r.u, 2);
	if (fam == 10)
		return -1;                 /* AF_INET6: stock2 leaves the buffer as it was */
	memcpy(out, r.u + 4, 4);   /* sockaddr_in.sin_addr */
	return 0;
}


static int sys_if_ll6(void *user, const char *ifname, u8 out[16])
{
	static char file[4096];
	long n = io_read_file("/proc/net/if_inet6", file, sizeof file);
	u32 il = (u32)strlen(ifname);
	char *p = file, *end;
	(void)user;
	memset(out, 0, 16);
	if (n < 0)
		return -1;
	end = file + n;
	while (p < end) {
		char *nl = p, *name;
		u8 a[16];
		bool ok = true;
		while (nl < end && *nl != '\n')
			nl++;
		if (nl - p < 32)
			ok = false;
		for (int i = 0; ok && i < 16; i++) {
			int hi = hex_digit(p[2 * i]), lo = hex_digit(p[2 * i + 1]);
			if (hi < 0 || lo < 0)
				ok = false;
			else
				a[i] = (u8)(hi << 4 | lo);
		}
		name = nl;
		while (name > p && name[-1] != ' ')
			name--;
		if (ok && a[0] == 0xfe && (a[1] & 0xc0u) == 0x80u && (u32)(nl - name) >= il &&
		    memcmp(name, ifname, il) == 0) {
			memcpy(out, a, 16);
			return 0;
		}
		p = nl < end ? nl + 1 : end;
	}
	return 0;
}

static long sys_read_file(void *user, const char *path, char *buf, u32 cap)
{
	(void)user;
	return io_read_file(path, buf, cap);
}

__attribute__((constructor)) static void omcid_sys_uni_install(void)
{
	static const struct omcid_uni_host h = {
		.user = NULL, .uci_get = sys_uci_get, .net_set = sys_net_set, .net_remove = sys_net_remove,
		.if_hwaddr = sys_if_hwaddr,
		.if_addr4 = sys_if_addr4, .if_ll6 = sys_if_ll6, .read_file = sys_read_file,
	};
	omcid_uni_host_set(&h);
}

#endif
