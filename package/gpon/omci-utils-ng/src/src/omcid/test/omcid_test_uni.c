/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_test_uni.c — the UNI / VEIP / IP-host group's unit tests. Each test builds its own ctx + MIB.
 *
 * The driver: cap_issue (omcid_test.c) records every ioctl and keeps the GPE table rows (cap.fake); uni_issue (below) wraps
 * it and answers the LAN-port ioctls from a fake LAN-port state (lanfake), the GPE config and the portmap. The host: a
 * recorder installed with omcid_uni_host_set — every UCI store / revert and ifup is logged as one line per libuci call, UCI reads and
 * interface/proc reads answer from fixtures. The expected ioctl ORDER of a PPTP Ethernet UNI creation is stock2's own,
 * from the omcid_exec_diff harness (WHARNESS1 final_pptp ioctl.log #28-#47, the GTC read #39 of another thread excluded). */ /*@ TASKS #375 */
#include "omcid_test.h"
#include "omcid_qos.h"
#include "omcid_uni.h"
#include "omcid_equip.h"
#include "omcid_alarm.h"   /* the ARC timer (omcid_alarm_tick / _next_deadline) */
#include "omcid_cli.h"     /*@ omcid_ifevent (W866: the ifup listener vs an ip_hosts instance) */
#include "omcid_reload.h"  /* omcid_rereg_teardown (r684 part IH2: the re-registration's teardown of ME 134) */
#include "../../config_onu/boot/cb_pure.h"   /*@ cb_lanpcs_host: the boot's LAN port 0 words (W1441 LP, t_uni_boot_lane) */
#include "base/base.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>
#include <unistd.h>

/* ============================================================================================ the fake LAN == */
struct lanfake {
	struct lan_port_cfg_751 cfg[8];
	struct lan_port_capability_cfg cap[8];
	struct lan_loop_cfg loop[8];
	struct lan_port_status st[8];
	struct gpe_cfg gpe;
	struct lan_port_802_1x_auth_cfg auth;
	u32 fail_cmd;     /* this ioctl answers fail_rc (0 = none) */
	int fail_rc;
	/*@ W1441 LP (t_uni_boot_lane), counted on every ioctl: what mod_onu does with it, by the driver's own rules */
	u32 reprog;       /*@ CFG_SETs whose record differs from the stored one outside max_frame_size: lan_port_cfg_set's
			   * memcmp (7.5.1 @0x44df0, drv_onu_lan.c) fails -> the interface set-up runs, which DISABLES the port */
	u32 lan_init;     /* FIO_LAN_INIT (magic 7 nr 0) / FIO_LAN_CFG_SET (nr 1): the LAN block re-initialised */
	u32 enables, disables;   /* FIO_LAN_PORT_ENABLE / _DISABLE */
};
static struct lanfake g_lf;

static int uni_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	u32 i;
	(void)cap_issue(ctx, cmd, data, size);
	if (((cmd >> 8) & 0xffu) == 7u && (cmd & 0xffu) <= 1u)
		g_lf.lan_init++;
	if (g_lf.fail_cmd == cmd)
		return g_lf.fail_rc;
	if (!data || size < 4)
		return 0;
	i = *(u32 *)data & 7u;
	switch (cmd) {
	case OMCID_IOC_LAN_PORT_CFG_GET:    memcpy(data, &g_lf.cfg[i], sizeof g_lf.cfg[i]); break;
	case OMCID_IOC_LAN_PORT_CFG_SET: {
		struct lan_port_cfg_751 was = g_lf.cfg[i];
		was.max_frame_size = ((const struct lan_port_cfg_751 *)data)->max_frame_size;
		if (memcmp(&was, data, sizeof was) != 0)
			g_lf.reprog++;
		memcpy(&g_lf.cfg[i], data, sizeof g_lf.cfg[i]);
		g_lf.st[i].uni_port_en = g_lf.cfg[i].uni_port_en;
		break;
	}
	case OMCID_IOC_LAN_PORT_CAP_GET:    memcpy(data, &g_lf.cap[i], sizeof g_lf.cap[i]); break;
	case OMCID_IOC_LAN_PORT_CAP_SET:    memcpy(&g_lf.cap[i], data, sizeof g_lf.cap[i]); break;
	case OMCID_IOC_LAN_LOOP_CFG_GET:    memcpy(data, &g_lf.loop[i], sizeof g_lf.loop[i]); break;
	case OMCID_IOC_LAN_LOOP_CFG_SET:    memcpy(&g_lf.loop[i], data, sizeof g_lf.loop[i]); break;
	case OMCID_IOC_LAN_PORT_STATUS_GET: memcpy(data, &g_lf.st[i], sizeof g_lf.st[i]); break;
	case OMCID_IOC_LAN_PORT_ENABLE:     g_lf.st[i].uni_port_en = g_lf.cfg[i].uni_port_en = 1; g_lf.enables++; break;
	case OMCID_IOC_LAN_PORT_DISABLE:    g_lf.st[i].uni_port_en = g_lf.cfg[i].uni_port_en = 0; g_lf.disables++; break;
	case OMCID_IOC_GPE_CFG_GET:         memcpy(data, &g_lf.gpe, sizeof g_lf.gpe); break;
	case OMCID_IOC_GPE_CFG_SET:         memcpy(&g_lf.gpe, data, sizeof g_lf.gpe); break;
	case OMCID_IOC_LAN_802_1X_AUTH_SET: memcpy(&g_lf.auth, data, sizeof g_lf.auth); break;
	case OMCID_IOC_ONU_PORTMAP_GET: {
		struct onu_portmap pm = { 4, { 0, 1, 2, 3 } };
		memcpy(data, &pm, sizeof pm);
		break;
	}
	default: break;
	}
	return 0;
}

/* ============================================================================================ the fake host == */
struct hostrec {
	char cmd[64][160];
	u32 n;
	const char *uci_path[16];
	const char *uci_val[16];
	u32 nuci;
	u8 mac[6];
	u8 addr[4], mask[4];
	int addr_rc;
	u8 ll6[16];
	const char *resolv;
	const char *route;
	u32 net_opts, net_bad;   /* r684 IH3: options handed, and those not of the form omcid_net_ops.h's table gives their key */
};
static struct hostrec g_hr;

/*@ the host's netifd requests (OMCID-FIX(ip host via netifd), TASKS #675), one recorded line each: `dynamic <name> k=v k=[a,b]…`
 * in the order the options were handed over (= add_dynamic's message), `remove <name>` */
static void rec(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void rec(const char *fmt, ...)
{
	va_list ap;
	if (g_hr.n >= ARRAY_LEN(g_hr.cmd))
		return;
	va_start(ap, fmt);
	vsnprintf(g_hr.cmd[g_hr.n], sizeof g_hr.cmd[0], fmt, ap);
	va_end(ap);
	g_hr.n++;
}
/* r684 IH3: each option checked against omcid_net_ops.h's table — a key of the table, its value count right for its kind
 * (STR one, LIST one or two), and the request's proto among the ones the key rides (test/netifd_box/netifd_box.py --policy checks the
 * table itself against netifd's own policies) */
static bool proto_listed(const char *protos, const char *proto)
{
	u32 n = (u32)strlen(proto);
	if (str_eq(protos, "*"))
		return true;
	for (const char *p = protos; *p; ) {
		const char *e = strchr(p, ' ');
		u32 l = e ? (u32)(e - p) : (u32)strlen(p);
		if (l == n && memcmp(p, proto, n) == 0)
			return true;
		p += l + (e ? 1u : 0u);
	}
	return false;
}
static int h_net_set(void *user, const char *name, const struct omcid_net_opt *o, u32 n)
{
	char line[160];
	strbuf sb;
	const char *proto = "";
	(void)user;
	for (u32 i = 0; i < n; i++)
		if (o[i].key == OMCID_NK_PROTO && o[i].n == 1 && o[i].v[0])
			proto = o[i].v[0];
	sb_init(&sb, line, sizeof line);
	sb_printf(&sb, "dynamic %s", name);
	for (u32 i = 0; i < n; i++) {
		g_hr.net_opts++;
		if (o[i].key >= OMCID_NK_N) {
			g_hr.net_bad++;
			sb_printf(&sb, " ?%u", o[i].key);
			continue;
		}
		const struct omcid_net_keydef *d = &omcid_net_keys[o[i].key];
		if ((d->kind == OMCID_NET_LIST ? (o[i].n < 1 || o[i].n > 2) : o[i].n != 1) || !proto_listed(d->protos, proto))
			g_hr.net_bad++;
		if (d->kind == OMCID_NET_LIST) {
			sb_printf(&sb, " %s=[", d->name);
			for (u32 k = 0; k < o[i].n && k < 2u; k++)
				sb_printf(&sb, "%s%s", k ? "," : "", o[i].v[k]);
			sb_putc(&sb, ']');
		} else {
			sb_printf(&sb, " %s=%s", d->name, o[i].v[0]);
		}
	}
	rec("%s", line);
	return 0;
}
static int h_net_remove(void *user, const char *name)
{
	(void)user;
	rec("remove %s", name);
	return 0;
}
static long h_uci_get(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	for (u32 i = 0; i < g_hr.nuci; i++)
		if (strcmp(g_hr.uci_path[i], path) == 0) {
			u32 n = (u32)strnlen(g_hr.uci_val[i], cap - 1);
			memcpy(out, g_hr.uci_val[i], n);
			out[n] = 0;
			return n;
		}
	out[0] = 0;
	return -1;
}
static int h_hwaddr(void *user, const char *ifname, u8 mac[6])
{
	(void)user; (void)ifname;
	memcpy(mac, g_hr.mac, 6);
	return 0;
}
static int h_addr4(void *user, const char *ifname, int netmask, u8 out[4])
{
	(void)user; (void)ifname;
	memcpy(out, netmask ? g_hr.mask : g_hr.addr, 4);
	return g_hr.addr_rc;
}
static int h_ll6(void *user, const char *ifname, u8 out[16])
{
	(void)user; (void)ifname;
	memcpy(out, g_hr.ll6, 16);
	return 0;
}
static long h_read(void *user, const char *path, char *buf, u32 cap)
{
	const char *s = strcmp(path, "/etc/resolv.conf") == 0 ? g_hr.resolv :
			strcmp(path, "/proc/net/route") == 0 ? g_hr.route : NULL;
	u32 n;
	(void)user;
	if (!s)
		return -1;
	n = (u32)strnlen(s, cap - 1);
	memcpy(buf, s, n);
	buf[n] = 0;
	return n;
}
/* features: the OMCC-version bit the test wants (0x300 bits -> version 0xA1 = bit 0x100, else the launch default 0xA0 =
 * bit 0x80) — ME 347's init reads the ONE OMCC store since the framework merge */
static void host_install(u32 features)
{
	struct omcid_uni_host h = {
		.user = NULL, .uci_get = h_uci_get, .net_set = h_net_set, .net_remove = h_net_remove,
		.if_hwaddr = h_hwaddr, .if_addr4 = h_addr4, .if_ll6 = h_ll6, .read_file = h_read,
	};
	memset(&g_hr, 0, sizeof g_hr);
	omcid_uni_host_set(&h);
	omcid_omcc_version_set((features & 0x300u) ? 0xA1u : OMCID_OMCC_DEFAULT);
}
static void uci_fixture(const char *path, const char *val)
{
	g_hr.uci_path[g_hr.nuci] = path;
	g_hr.uci_val[g_hr.nuci] = val;
	g_hr.nuci++;
}
static bool cmd_is(u32 i, const char *want)
{
	return i < g_hr.n && strcmp(g_hr.cmd[i], want) == 0;
}

/* ============================================================================================ the setup == */
static struct cap g_cap;

/* one LAN port 0 configured like the bench unit (SGMII TBI-PHY 2.5G: mode 15, speed 5), ports 1-3 OFF; portmap 0 1 2 3 */
/* the MIB template's way to make an ONU-created ME — the daemon's only one (mib_me_create_ex: the class's template-path init
 * with the image, THEN linked; a failed init runs the shutdown and frees it): len bytes of data, the rest zero (NULL = no
 * image); hidden = the template's '?' row. Answers in omci_result terms: OK, INSTANCE_EXISTS, UNKNOWN_ME, else PROC_ERR.
 * the tests used the test-only omcid_uni_create until then, which linked the ME first and ran its init after. */ /*@ W906 (W901 F5) */
static enum omci_result tmpl_create(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, const u8 *data, u32 len,
				    bool hidden, struct me **out)
{
	u8 img[OMCID_ME_DATA_MAX];
	struct me *me;
	int err = 0;
	memset(img, 0, sizeof img);
	if (data)
		memcpy(img, data, len < sizeof img ? len : (u32)sizeof img);
	me = mib_me_create_ex(ctx, mib, cls, inst, OMCID_MECREATE_ACTIVE | (hidden ? OMCID_MECREATE_HIDDEN : 0u),
			      data ? img : NULL, &err);
	if (out)
		*out = me;
	return me ? OMCI_MR_OK : err == -10 ? OMCI_MR_INSTANCE_EXISTS : err == -8 ? OMCI_MR_UNKNOWN_ME : OMCI_MR_PROC_ERR;
}

static void env(struct omci_ctx *ctx, struct mib *mib)
{
	memset(mib, 0, sizeof *mib);
	cap_ctx(ctx, mib, &g_cap);
	g_cap.fake = true;
	ctx->dev_issue = uni_issue;
	mib_init(mib);
	memset(&g_lf, 0, sizeof g_lf);
	for (u32 i = 0; i < 8; i++) {
		g_lf.cfg[i].index = g_lf.cap[i].index = g_lf.loop[i].index = g_lf.st[i].index = i;
		g_lf.cfg[i].mdio_dev_addr = -1;
	}
	g_lf.cfg[0].mode = 15;
	g_lf.cfg[0].speed_mode = 5;
	g_lf.cfg[0].duplex_mode = 1;
	g_lf.st[0].mode = 15;
	expect(omci_api_uni_portmap_init(ctx) == 0, "uni env: FIO_ONU_PORTMAP_GET answered");
	host_install(0);
	g_cap.n = 0;
	g_cap.total = 0;
}

/* the PPTP Ethernet UNI template row of stock2's data_1g_8q.ini l.53: "11 0x0101 0 0 0 0x00 0 1 0 2000 0 0xffff 0 0 0 0 0" */
static void pptp_tmpl(u8 *d)
{
	memset(d, 0, 17);
	d[5] = 1;                  /* oper state 1 */
	set_be16(d + 7, 2000);     /* max frame size */
	set_be16(d + 10, 0xffff);  /* pause time */
}

static bool cmds_are(u32 from, const u32 *want, u32 n)
{
	if (g_cap.n < from + n)
		return false;
	for (u32 i = 0; i < n; i++)
		if (g_cap.ev[from + i].cmd != want[i])
			return false;
	return true;
}

static u32 lp_row(u32 lan, u32 w, u32 shift, u32 mask) { return rowget(&g_cap, OMCID_GPE_TBL_LAN_PORT, lan, w, shift, mask); }
static bool all_zero_t(const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (p[i])
			return false;
	return true;
}

/* ================================================================================ 11 PPTP Ethernet UNI === */
/* the creation: stock2's exact ioctl order (harness ioctl.log #28-#47) and the bytes of every SET */
static void t_uni_pptp_create(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct me *me = NULL;
	u8 d[17];
	u32 idx = 99;
	static const u32 want[] = {
		OMCID_IOC_LAN_PORT_CFG_GET,                                   /* lan_is_available (init) */
		OMCID_IOC_LAN_PORT_CAP_GET, OMCID_IOC_LAN_PORT_CFG_GET, OMCID_IOC_LAN_LOOP_CFG_GET, OMCID_IOC_GPE_CFG_GET,
		OMCID_IOC_GPE_TABLE_ENTRY_GET, OMCID_IOC_GPE_TABLE_ENTRY_SET, /* PPPoE filter (LAN-port row) */
		OMCID_IOC_LAN_PORT_CFG_SET, OMCID_IOC_LAN_PORT_CAP_SET, OMCID_IOC_GPE_CFG_SET, OMCID_IOC_LAN_LOOP_CFG_SET,
		OMCID_IOC_LAN_PORT_CFG_GET, OMCID_IOC_LAN_PORT_STATUS_GET, OMCID_IOC_LAN_PORT_ENABLE,     /* _enabled */
		OMCID_IOC_GPE_TABLE_ENTRY_GET, OMCID_IOC_GPE_TABLE_ENTRY_SET, OMCID_IOC_GPE_TABLE_ENTRY_GET,
		OMCID_IOC_GPE_TABLE_ENTRY_SET,
		OMCID_IOC_LAN_802_1X_AUTH_SET,                                /* dot1x OPEN */
	};
	env(&ctx, &mib);
	pptp_tmpl(d);
	expect(tmpl_create(&ctx, &mib, 11, 0x0101, d, sizeof d, false, &me) == OMCI_MR_OK && me,
	       "11 create (template row) -> OK");
	expect(g_cap.n == ARRAY_LEN(want) && cmds_are(0, want, ARRAY_LEN(want)),
	       "11 create: the 19 ioctls in stock2's order (harness #28-#47)");
	expect(omci_map_index_get(&ctx, OMCI_MAP_PPTPETHUNI, 0x0101, &idx) == OMCI_API_SUCCESS && idx == 0,
	       "11 create: map 27 0x0101 -> LAN 0");
	{
		const struct lan_port_cfg_751 *c = (const struct lan_port_cfg_751 *)g_cap.ev[7].buf;
		const struct lan_port_capability_cfg *k = (const struct lan_port_capability_cfg *)g_cap.ev[8].buf;
		const struct gpe_cfg *g = (const struct gpe_cfg *)g_cap.ev[9].buf;
		const struct lan_loop_cfg *l = (const struct lan_loop_cfg *)g_cap.ev[10].buf;
		const struct lan_port_802_1x_auth_cfg *a = (const struct lan_port_802_1x_auth_cfg *)g_cap.ev[18].buf;
		expect(c->index == 0 && c->gmux_mode == 4 && c->mode == 15 && c->duplex_mode == 1 && c->flow_control_mode == 4 &&
		       c->speed_mode == 5 && c->max_frame_size == 2000 && c->autoneg_mode == 3 && c->mdio_dev_addr == -1,
		       "11 create: CFG_SET = auto-detect 0 (TBI-PHY 2.5G full, autoneg 3), max frame 2000 (harness #35)");
		expect(k->full_duplex == 1 && k->half_duplex == 1 && k->mbit_10 == 1 && k->mbit_100 == 1 && k->mbit_1000 == 1,
		       "11 create: CAP_SET 1/1/1/1/1 (harness #36)");
		expect(g->pdu_size_max_eth == 2000, "11 create: GPE_CFG_SET pdu_size_max_eth = max frame (harness #37)");
		expect(l->index == 0 && l->phy_egress_loop_en == 0 && l->mac_swap_en == 0, "11 create: LOOP_SET loop off");
		expect(a->lport == 0 && a->state == 0, "11 create: 802.1x {lport 0, state 0} (harness #47)");
		expect(g_cap.ev[11].size == 52 && ((const struct lan_port_index *)g_cap.ev[13].buf)->index == 0,
		       "11 create: LAN_PORT_ENABLE port 0");
	}
	expect(lp_row(0, LP_VALID) == 1 && lp_row(0, LP_W5_B27) == 0 && lp_row(0, LP_PPPOE_FILTER) == 0,
	       "11 create: LAN-port row 0 valid, word-5 bit 27 clear, PPPoE filter off");
	expect(!(me->flags & OMCID_ME_F_HIDDEN), "11 create: visible, unlocked");
	expect(memcmp(me->data, d, 17) == 0, "11 create: the template stored");
	/* a second create of the same instance: the MIB refuses it (instance exists) */
	expect(tmpl_create(&ctx, &mib, 11, 0x0101, d, sizeof d, false, NULL) == OMCI_MR_INSTANCE_EXISTS,
	       "11 create twice -> INSTANCE_EXISTS");
}
OMCID_UTEST(t_uni_pptp_create);

/* LAN not configured (mode OFF): hidden from the upload, the config stops after CFG_GET, nothing enabled */
static void t_uni_pptp_hidden(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct me *me = NULL;
	u8 d[17];
	static const u32 want[] = {
		OMCID_IOC_LAN_PORT_CFG_GET, OMCID_IOC_LAN_PORT_CAP_GET, OMCID_IOC_LAN_PORT_CFG_GET,
		OMCID_IOC_LAN_PORT_CFG_GET, OMCID_IOC_LAN_802_1X_AUTH_SET,
	};
	env(&ctx, &mib);
	g_lf.cfg[0].mode = 0;
	pptp_tmpl(d);
	expect(tmpl_create(&ctx, &mib, 11, 0x0101, d, sizeof d, false, &me) == OMCI_MR_OK && me,
	       "11 create on an OFF port -> OK");
	expect(me && (me->flags & OMCID_ME_F_HIDDEN), "11 OFF port: hidden (stock2 @0x421eec)");
	expect(g_cap.n == ARRAY_LEN(want) && cmds_are(0, want, ARRAY_LEN(want)),
	       "11 OFF port: avail, CAP/CFG read, 'not configured' stop, _enabled's avail=0 stop, dot1x");
	/* no init data -> -3: the ME is removed */
	expect(tmpl_create(&ctx, &mib, 11, 0x0102, NULL, 0, false, NULL) == OMCI_MR_PROC_ERR &&
	       !mib_me_find(&mib, 11, 0x0102), "11 create without init data -> refused, no ME (stock2 @0x421eb6)");
	/* the template "?" prefix */
	expect(tmpl_create(&ctx, &mib, 11, 0x0103, d, sizeof d, true, &me) == OMCI_MR_OK && me &&
	       (me->flags & OMCID_ME_F_HIDDEN), "11 '?' template row -> hidden");
}
OMCID_UTEST(t_uni_pptp_hidden);

static int set11(struct omci_ctx *ctx, struct mib *mib, u16 tci, u16 mask, const u8 *vals, u32 n, struct omci_msg *r)
{
	static u8 rsp[OMCI_FRAME_MAX];   /* r->content points into it after the return */
	u8 c[32];
	set_be16(c, mask);
	memcpy(c + 2, vals, n);
	if (xfer(ctx, mib, tci, OMCI_ACT_SET, 11, 0x0101, c, 2 + n, rsp, r) != 0)
		return -1;
	return r->content[0];
}

/* Set: lock / unlock, the expected-type CHECK, loopback, auto-detect, PPPoE, validate, unchanged data */
static void t_uni_pptp_set(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *me = NULL;
	u8 d[17], v[2];
	u8 sync;
	env(&ctx, &mib);
	pptp_tmpl(d);
	tmpl_create(&ctx, &mib, 11, 0x0101, d, sizeof d, false, &me);
	/* lock: the full config again, then _disabled: CFG_GET (avail), STATUS (enabled), DISABLE, valid = 0 */
	g_cap.n = 0;
	sync = mib_data_sync_get(&mib);
	v[0] = 1;
	expect(set11(&ctx, &mib, 1, 0x0800, v, 1, &r) == OMCI_MR_OK, "11 Set admin 1 -> OK");
	{
		static const u32 tail[] = {
			OMCID_IOC_LAN_PORT_CFG_GET, OMCID_IOC_LAN_PORT_STATUS_GET, OMCID_IOC_LAN_PORT_DISABLE,
			OMCID_IOC_GPE_TABLE_ENTRY_GET, OMCID_IOC_GPE_TABLE_ENTRY_SET,
		};
		expect(g_cap.n == 10 + 5 && g_cap.ev[0].cmd == OMCID_IOC_LAN_PORT_CAP_GET && cmds_are(10, tail, 5),
		       "11 lock: config (10 ioctls) then CFG_GET/STATUS/DISABLE/valid RMW");
	}
	expect(me->data[4] == 1 && lp_row(0, LP_VALID) == 0 &&
	       g_lf.st[0].uni_port_en == 0, "11 lock: flag, stored, LAN row invalid, port disabled");
	expect(mib_data_sync_get(&mib) != sync, "11 Set bumps the MIB data sync");
	/* the same value again: is_data_updated false -> no ioctl at all */
	g_cap.n = 0;
	expect(set11(&ctx, &mib, 2, 0x0800, v, 1, &r) == OMCI_MR_OK && g_cap.n == 0, "11 Set unchanged -> OK, no ioctl");
	/* unlock with the UNI-G of the same instance LOCKED: config, but no enable */
	expect(tmpl_create(&ctx, &mib, 264, 0x0101, NULL, 0, false, NULL) == OMCI_MR_OK, "264 create");
	mib_me_find(&mib, 264, 0x0101)->data[2] = 1;
	g_cap.n = 0;
	v[0] = 0;
	expect(set11(&ctx, &mib, 3, 0x0800, v, 1, &r) == OMCI_MR_OK && g_cap.n == 10 &&
	       g_lf.st[0].uni_port_en == 0,
	       "11 unlock under a locked UNI-G: config only, port stays down (stock2 @0x421d04)");
	/* the expected type is CHECKED against the configured speed (5): 22 needs speed 1 -> -1 -> the update fails -> 3 + mask,
	 * nothing stored */
	v[0] = 22;
	g_cap.n = 0;
	expect(set11(&ctx, &mib, 4, 0x8000, v, 1, &r) == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x8000 &&
	       me->data[0] == 0 && g_cap.ev[g_cap.n - 1].cmd == OMCID_IOC_GPE_CFG_GET,
	       "11 Set expected 22 on a 2.5G port -> 3 + exec 0x8000 (an update failure, TASKS #630), no SET, not stored");
	v[0] = 47;
	expect(set11(&ctx, &mib, 5, 0x8000, v, 1, &r) == OMCI_MR_OK && me->data[0] == 47, "11 Set expected 47 -> OK");
	/* loopback 3 on a non-RGMII port: phy_egress + mac_swap */
	v[0] = 3;
	expect(set11(&ctx, &mib, 6, 0x1000, v, 1, &r) == OMCI_MR_OK && g_lf.loop[0].phy_egress_loop_en == 1 &&
	       g_lf.loop[0].mac_swap_en == 1 && g_lf.loop[0].phy_ingress_loop_en == 0, "11 loopback 3 -> phy egress + MAC swap");
	/*@ auto-detect 0x03 on LAN 0 (the host lane): stored and answered, capability 1000 full only, and NO lane change —
	 * OMCID-FIX(host lane own); stock2 forced TBI-MAC 1G (mode 14, speed 4, autoneg 0) and a 2.5G router lost its link */
	{
		struct lan_port_cfg_751 before;
		const struct lan_port_cfg_751 *c = NULL;
		g_lf.cfg[0].gmux_mode = 4; g_lf.cfg[0].autoneg_mode = 3; g_lf.cfg[0].flow_control_mode = 4;   /* 2.5G auto */
		before = g_lf.cfg[0];
		g_cap.n = 0;
		v[0] = 3;
		expect(set11(&ctx, &mib, 7, 0x2000, v, 1, &r) == OMCI_MR_OK, "11 auto-detect 0x03 -> OK");
		for (u32 i = 0; i < g_cap.n; i++)
			if (g_cap.ev[i].cmd == OMCID_IOC_LAN_PORT_CFG_SET)
				c = (const struct lan_port_cfg_751 *)g_cap.ev[i].buf;
		expect(me->data[2] == 3 && c && c->index == 0 &&
		       c->gmux_mode == before.gmux_mode && c->mode == before.mode &&
		       c->speed_mode == before.speed_mode && c->autoneg_mode == before.autoneg_mode &&
		       c->duplex_mode == before.duplex_mode && c->flow_control_mode == before.flow_control_mode &&
		       g_lf.cap[0].mbit_1000 == 1 && g_lf.cap[0].mbit_100 == 0 && g_lf.cap[0].half_duplex == 0,
		       "11 auto-detect 0x03 on the host lane -> stored, cap 1000/full, the lane unchanged (2.5G auto kept)");
	}
	/* an auto-detect value outside the code points (5) -> PARAM_ERR, exec mask = attr 3 */
	v[0] = 5;
	expect(set11(&ctx, &mib, 8, 0x2000, v, 1, &r) == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x2000,
	       "11 auto-detect 5 -> PARAM_ERR exec 0x2000");
	/* PPPoE filter 1 -> the LAN-port row's bit 26 */
	v[0] = 1;
	expect(set11(&ctx, &mib, 9, 0x0004, v, 1, &r) == OMCI_MR_OK && lp_row(0, LP_PPPOE_FILTER) == 1, "11 PPPoE filter -> row bit");
	/* max frame size 1536 -> port config + GPE */
	set_be16(v, 1536);
	expect(set11(&ctx, &mib, 10, 0x0100, v, 2, &r) == OMCI_MR_OK && g_lf.cfg[0].max_frame_size == 1536 &&
	       g_lf.gpe.pdu_size_max_eth == 1536, "11 max frame 1536 -> CFG + GPE");
	{
		/*@ W1451 QQ3 (OMCID-FIX(owner outer tag size)): the owner's outer tag placed -> the port's limit is the OLT's + 4 (a
		 * CFG_SET whose record differs in max_frame_size alone: mod_onu skips the port set-up), the GPE's and the stored /
		 * answered value unchanged; a Set while it is placed keeps the + 4; removed -> the OLT's value again */
		u32 rp = g_lf.reprog;
		expect(omci_api_lan_frame_extra_set(&ctx, 0, OMCID_OUTER_TAG_BYTES) == 0 && g_lf.cfg[0].max_frame_size == 1540 &&
		       g_lf.gpe.pdu_size_max_eth == 1536 && g_lf.reprog == rp && get_be16(me->data + 7) == 1536,
		       "11 outer tag placed -> LAN limit 1540, GPE 1536, attribute 8 holds 1536, no port set-up");
		set_be16(v, 1522);
		expect(set11(&ctx, &mib, 10, 0x0100, v, 2, &r) == OMCI_MR_OK && g_lf.cfg[0].max_frame_size == 1526 &&
		       g_lf.gpe.pdu_size_max_eth == 1522 && get_be16(me->data + 7) == 1522,
		       "11 max frame 1522 while the outer tag is placed -> LAN 1526, GPE 1522, attribute 8 1522");
		expect(omci_api_lan_frame_extra_set(&ctx, 0, 0) == 0 && g_lf.cfg[0].max_frame_size == 1522 && g_lf.reprog == rp,
		       "11 outer tag removed -> LAN limit 1522 again, no port set-up");
		set_be16(v, 1536);
		expect(set11(&ctx, &mib, 10, 0x0100, v, 2, &r) == OMCI_MR_OK && g_lf.cfg[0].max_frame_size == 1536,
		       "11 max frame 1536 again");
	}
	/* a read-only attribute in a Set -> ATTR_FAILED */
	v[0] = 1;
	expect(set11(&ctx, &mib, 11, 0x4000, v, 1, &r) == OMCI_MR_ATTR_FAILED, "11 Set sensed type (RO) -> ATTR_FAILED");
	/* CAPABILITY_SET answering -6006 (not supported) carries on */
	g_lf.fail_cmd = OMCID_IOC_LAN_PORT_CAP_SET;
	g_lf.fail_rc = -6006;
	set_be16(v, 1600);
	expect(set11(&ctx, &mib, 12, 0x0100, v, 2, &r) == OMCI_MR_OK && g_lf.gpe.pdu_size_max_eth == 1600,
	       "11 CAP_SET -6006 is tolerated");
	/* a failing GPE_CFG_SET restores GPE, CAP, CFG, LOOP (in that order) and fails the Set */
	g_lf.fail_cmd = OMCID_IOC_GPE_CFG_SET;
	g_lf.fail_rc = -1;
	g_cap.n = 0;
	set_be16(v, 1700);
	expect(set11(&ctx, &mib, 13, 0x0100, v, 2, &r) == OMCI_MR_PARAM_ERR && get_be16(r.content + 3) == 0x0100 &&
	       get_be16(me->data + 7) == 1600, "11 GPE_CFG_SET failing -> 3 + exec 0x0100 (TASKS #630), max frame not stored");
	{
		static const u32 rest[] = { OMCID_IOC_GPE_CFG_SET, OMCID_IOC_GPE_CFG_SET, OMCID_IOC_LAN_PORT_CAP_SET,
					    OMCID_IOC_LAN_PORT_CFG_SET, OMCID_IOC_LAN_LOOP_CFG_SET };
		expect(g_cap.n >= 5 && cmds_are(g_cap.n - 5, rest, 5), "11 GPE failure: restore GPE, CAP, CFG, LOOP");
	}
	g_lf.fail_cmd = 0;
}
OMCID_UTEST(t_uni_pptp_set);

/*@ OMCID-FIX(host lane own): on the host lane omcid programs the template-0x00 lane (TBI auto-detect 2.5G) under EVERY value of
 * attribute 3 — here 0x04, which has no lane arm, on lan.sh's auto lane (mux 4 15, duplex / flow / speed 0, autoneg 3; speed AUTO
 * alone would be a 1G lane mod_onu never hunts — the boot's lane for sgmii_mode auto until W1441 LP, now THE host lane) */
static void t_uni_host_lane_default(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct me *me = NULL;
	u8 d[17];
	env(&ctx, &mib);
	g_lf.cfg[0].gmux_mode = 4; g_lf.cfg[0].mode = 15; g_lf.cfg[0].duplex_mode = 0; g_lf.cfg[0].flow_control_mode = 0;
	g_lf.cfg[0].speed_mode = 0; g_lf.cfg[0].autoneg_mode = 3;
	pptp_tmpl(d);
	d[2] = 0x04;
	expect(tmpl_create(&ctx, &mib, 11, 0x0101, d, sizeof d, false, &me) == OMCI_MR_OK && me, "11 create, auto-detect 0x04");
	expect(g_lf.cfg[0].gmux_mode == 4 && g_lf.cfg[0].mode == 15 && g_lf.cfg[0].duplex_mode == 1 &&
	       g_lf.cfg[0].flow_control_mode == 4 && g_lf.cfg[0].speed_mode == 5 && g_lf.cfg[0].autoneg_mode == 3,
	       "host lane: the 0x00 lane (mode 15, speed 5, autoneg 3) under auto-detect 0x04");
}
OMCID_UTEST(t_uni_host_lane_default);

/*@ W1441 LP (TASKS #868): THE BOOT'S LANE AND OMCID'S ARE ONE. The bring-up's `lanpcs` for LAN port 0 (cb_lanpcs_host — the very
 * function the lan step calls, its words parsed as mod_onu's CLI scans them: 15 tokens in wire order, drv_onu_cli.c
 * cli_lan_port_cfg_set) is the stored record, then `lanpe 0` (the enable stores uni_port_en = 1: 7.5.1 `sw en, P+0x28` @0x48b88,
 * drv_onu_lan.c lan_port_en). omcid's ME 11 create must then send a CFG_SET equal to that record outside max_frame_size (which
 * mod_onu skips: no set-up, no disable of the router's lane — g_lf.reprog counts the others) and no enable, no LAN init, for every
 * setting that feeds either side: sgmii_mode (auto 0 · the explicit 1-5), the .hgu clock delays, the OLT's auto-detect (every
 * code point) and the max frame size. An explicit sgmii_mode is the owner's lane, which omcid replaces as stock2 did: ONE
 * re-programming at the create, pinned here so a change shows. Then (auto) a MIB reset and a re-registration (their teardown + the
 * template's ME 11 again) and a process exit's host_link_keep: no re-programming, no disable, no LAN init either. */
static bool boot_lane(int sgm, bool hgu, struct lan_port_cfg_751 *o)
{
	static struct cb_cmd c;
	long v[15];
	cb_cmd_init(&c, GPON_ONU_CLI_DROP);
	cb_lanpcs_host(&c, sgm, hgu ? "1 1" : "0 0");
	if (sscanf(c.s, "lanpcs %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld %ld", &v[0], &v[1], &v[2], &v[3], &v[4],
		   &v[5], &v[6], &v[7], &v[8], &v[9], &v[10], &v[11], &v[12], &v[13], &v[14]) != 15)
		return false;
	memset(o, 0, sizeof *o);
	o->index = (u32)v[0]; o->uni_port_en = (u32)v[1]; o->mdio_dev_addr = (s32)v[2]; o->gmux_mode = (u32)v[3];
	o->mode = (u32)v[4]; o->duplex_mode = (u32)v[5]; o->flow_control_mode = (u32)v[6]; o->speed_mode = (u32)v[7];
	o->tx_clk_dly = (u8)v[8]; o->rx_clk_dly = (u8)v[9]; o->max_frame_size = (u16)v[10]; o->lpi_enable = (u32)v[11];
	o->autoneg_mode = (u32)v[12]; o->invtx = (u32)v[13]; o->invrx = (u32)v[14];
	return true;
}

static void t_uni_boot_lane(void)
{
	static const u8 ad[] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x10, 0x11, 0x12, 0x13, 0x14, 0x20, 0x30 };
	static const u16 mf[] = { 1518, 2000, 2200 };
	u32 runs = 0, bad = 0, parsed = 0;
	char what[160];
	for (int sgm = 0; sgm <= 5; sgm++)
		for (int hgu = 0; hgu < 2; hgu++)
			for (u32 a = 0; a < ARRAY_LEN(ad); a++) {
				struct mib mib;
				struct omci_ctx ctx;
				struct lan_port_cfg_751 boot;
				struct me *me = NULL;
				u8 d[17];
				env(&ctx, &mib);
				if (!boot_lane(sgm, hgu != 0, &boot) || boot.index != 0 || boot.uni_port_en != 0 ||
				    boot.mdio_dev_addr != -1) {
					bad++;
					continue;
				}
				parsed++;
				boot.uni_port_en = 1;                    /* `lanpe 0` */
				g_lf.cfg[0] = boot;
				g_lf.st[0].mode = boot.mode;
				g_lf.st[0].uni_port_en = 1;
				g_lf.reprog = g_lf.lan_init = g_lf.enables = g_lf.disables = 0;
				pptp_tmpl(d);
				d[2] = ad[a];
				set_be16(d + 7, mf[a % ARRAY_LEN(mf)]);
				runs++;
				if (tmpl_create(&ctx, &mib, 11, 0x0101, d, sizeof d, false, &me) != OMCI_MR_OK || !me ||
				    g_lf.reprog != (sgm == 0 ? 0u : 1u) || g_lf.enables || g_lf.disables || g_lf.lan_init ||
				    g_lf.cfg[0].uni_port_en != 1 || g_lf.cfg[0].max_frame_size != mf[a % ARRAY_LEN(mf)]) {
					snprintf(what, sizeof what, "boot lane sgmii_mode %d hgu %d auto-detect 0x%02x: reprog %u enables %u "
						 "disables %u lan_init %u", sgm, hgu, ad[a], g_lf.reprog, g_lf.enables, g_lf.disables,
						 g_lf.lan_init);
					expect(false, what);
					bad++;
					continue;
				}
				if (sgm != 0 || a % 4 != 0)
					continue;
				/* the MIB rebuilt in process: a MIB reset, then a re-registration, each with the template's ME 11 again */
				for (int k = 0; k < 2; k++) {
					if (k == 0)
						(void)mib_reset_ex(&ctx, &mib, true);
					else
						omcid_rereg_teardown(&ctx, &mib);
					if (mib_me_find(&mib, 11, 0x0101) ||
					    tmpl_create(&ctx, &mib, 11, 0x0101, d, sizeof d, false, &me) != OMCI_MR_OK) {
						snprintf(what, sizeof what, "boot lane: the %s left ME 11 or refused it again",
							 k ? "re-registration" : "MIB reset");
						expect(false, what);
						bad++;
					}
				}
				(void)omci_api_uni_host_link_keep(&ctx);    /* a process exit's: an enable of the enabled port */
				if (g_lf.reprog || g_lf.disables || g_lf.lan_init || g_lf.enables != 1 || g_lf.cfg[0].uni_port_en != 1) {
					snprintf(what, sizeof what, "boot lane: after a MIB reset, a re-registration and an exit: reprog %u "
						 "disables %u lan_init %u enables %u", g_lf.reprog, g_lf.disables, g_lf.lan_init, g_lf.enables);
					expect(false, what);
					bad++;
				}
			}
	expect(parsed == 6 * 2 * ARRAY_LEN(ad) && runs == parsed,
	       "boot lane: the lan step's lanpcs parsed as mod_onu's CLI scans it, port 0, disabled, no PHY (-1), every case");
	expect(bad == 0, "boot lane: sgmii_mode auto -> omcid's CFG_SET equals the boot's record outside max_frame_size (no "
	       "re-programming, no enable, no LAN init) for every hgu / auto-detect / frame size, and stays so across a MIB reset, a "
	       "re-registration and an exit; an explicit sgmii_mode 1-5 -> one re-programming (the owner's lane replaced, as stock2)");
}
OMCID_UTEST(t_uni_boot_lane);

/* the get hooks + destroy */
static void t_uni_pptp_get_destroy(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *me = NULL;
	u8 d[17], c[2], rsp[OMCI_FRAME_MAX];
	u32 idx;
	env(&ctx, &mib);
	pptp_tmpl(d);
	tmpl_create(&ctx, &mib, 11, 0x0101, d, sizeof d, false, &me);
	set_be16(c, 0x4600);   /* sensed type, oper state, config ind */
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_GET, 11, 0x0101, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       r.content[3] == 47 && r.content[4] == 0 && r.content[5] == 0,
	       "11 Get: sensed 47 (speed 5), oper 0 (mode on), config ind stored 0 (no hook) — the harness upload 00 2f .. 00");
	g_lf.cfg[0].speed_mode = 1;
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_GET, 11, 0x0101, c, 2, rsp, &r) == 0 && r.content[3] == 22, "11 sensed: speed 1 -> 22");
	g_lf.cfg[0].speed_mode = OMCID_LAN_SPEED_10000;
	expect(xfer(&ctx, &mib, 9, OMCI_ACT_GET, 11, 0x0101, c, 2, rsp, &r) == 0 && r.content[3] == 49 && r.content[4] == 0,
	       "11 sensed: speed 7 (10G, the PRX300 host link) -> 49, oper 0");
	g_lf.cfg[0].speed_mode = 0;
	g_lf.cfg[0].mode = 2;
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_GET, 11, 0x0101, c, 2, rsp, &r) == 0 && r.content[3] == 24, "11 sensed: auto on EPHY -> 24");
	g_lf.cfg[0].mode = 0;
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_GET, 11, 0x0101, c, 2, rsp, &r) == 0 && r.content[3] == 47 && r.content[4] == 1,
	       "11 sensed: auto on a non-xMII port -> 47; oper 1 when the port is OFF");
	me->data[0] = 23;
	expect(xfer(&ctx, &mib, 5, OMCI_ACT_GET, 11, 0x0101, c, 2, rsp, &r) == 0 && r.content[3] == 23,
	       "11 sensed = the expected type when that is set (stock2 @0x421e0e)");
	g_lf.cfg[0].mode = 15;
	g_lf.cfg[0].speed_mode = 5;
	g_lf.cfg[0].uni_port_en = 1;
	g_cap.n = 0;
	expect(mib_me_delete_ex(&ctx, &mib, me->class_id, me->instance) == OMCI_MR_OK && !mib_me_find(&mib, 11, 0x0101), "11 destroy -> removed");
	{
		/*@ OMCID-FIX(host link kept), W1023 + W1035 (W1042 F1): 0x0101 is LAN 0 = the host link's port — neither stock2's
		 * valid RMW of its GPE LAN-port row (harness #1034-#1035: the row invalid, lct0's rx frozen) nor its CFG_GET + CFG_SET
		 * uni_port_en 0 (#1036-#1037) is made, so no teardown takes the router's link or the LCT down */
		expect(g_cap.n == 0 && g_lf.cfg[0].uni_port_en == 1 && g_lf.st[0].uni_port_en == 1,
		       "host link kept: the destroy of the host link's UNI makes no driver call (its GPE row stays valid, the port enabled)");
	}
	expect(omci_map_index_get(&ctx, OMCI_MAP_PPTPETHUNI, 0x0101, &idx) == OMCI_API_NOT_FOUND, "11 destroy: map 27 emptied");
	/* any other UNI's port: stock2's teardown, unchanged (harness #1034-#1037) */
	me = NULL;
	tmpl_create(&ctx, &mib, 11, 0x0102, d, sizeof d, false, &me);
	g_lf.cfg[1].mode = 15;
	g_lf.cfg[1].uni_port_en = 1;
	g_cap.n = 0;
	expect(me && mib_me_delete_ex(&ctx, &mib, 11, 0x0102) == OMCI_MR_OK, "11 destroy of LAN 1's UNI -> removed");
	{
		static const u32 want[] = { OMCID_IOC_GPE_TABLE_ENTRY_GET, OMCID_IOC_GPE_TABLE_ENTRY_SET,
					    OMCID_IOC_LAN_PORT_CFG_GET, OMCID_IOC_LAN_PORT_CFG_SET };
		expect(g_cap.n == 4 && cmds_are(0, want, 4) &&
		       ((const struct lan_port_cfg_751 *)g_cap.ev[3].buf)->uni_port_en == 0 && g_lf.cfg[1].uni_port_en == 0,
		       "11 destroy of another port's UNI: valid RMW, CFG_GET, CFG_SET uni_port_en 0 (harness #1034-#1037)");
	}
}
OMCID_UTEST(t_uni_pptp_get_destroy);

/* ============================================================================================= 264 UNI-G == */
static void t_uni_unig(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *pptp = NULL, *g = NULL;
	u8 d[17], c[8], rsp[OMCI_FRAME_MAX];
	env(&ctx, &mib);
	pptp_tmpl(d);
	tmpl_create(&ctx, &mib, 11, 0x0101, d, sizeof d, false, &pptp);
	/* the template's UNI-G row right after the PPTP: its init runs the update with every attribute -> the PPTP's whole
	 * update again (config + enable). The harness answered STATUS with uni_port_en 0, hence its 2nd ENABLE: the same here. */
	g_lf.st[0].uni_port_en = g_lf.cfg[0].uni_port_en = 0;
	g_cap.n = 0;
	expect(tmpl_create(&ctx, &mib, 264, 0x0101, NULL, 0, false, &g) == OMCI_MR_OK && g, "264 create");
	{
		static const u32 want[] = {
			OMCID_IOC_LAN_PORT_CAP_GET, OMCID_IOC_LAN_PORT_CFG_GET, OMCID_IOC_LAN_LOOP_CFG_GET, OMCID_IOC_GPE_CFG_GET,
			OMCID_IOC_GPE_TABLE_ENTRY_GET, OMCID_IOC_GPE_TABLE_ENTRY_SET, OMCID_IOC_LAN_PORT_CFG_SET,
			OMCID_IOC_LAN_PORT_CAP_SET, OMCID_IOC_GPE_CFG_SET, OMCID_IOC_LAN_LOOP_CFG_SET, OMCID_IOC_LAN_PORT_CFG_GET,
			OMCID_IOC_LAN_PORT_STATUS_GET, OMCID_IOC_LAN_PORT_ENABLE, OMCID_IOC_GPE_TABLE_ENTRY_GET,
			OMCID_IOC_GPE_TABLE_ENTRY_SET, OMCID_IOC_GPE_TABLE_ENTRY_GET, OMCID_IOC_GPE_TABLE_ENTRY_SET,
		};
		expect(g_cap.n == ARRAY_LEN(want) && cmds_are(0, want, ARRAY_LEN(want)),
		       "264 init after the PPTP: the PPTP refresh, stock2's order (harness ioctl.log #48-#65, #58 excluded)");
	}
	/* UNI-G lock -> the PPTP's _disabled */
	g_cap.n = 0;
	set_be16(c, 0x4000);
	c[2] = 1;
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_SET, 264, 0x0101, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK, "264 lock -> OK");
	{
		static const u32 want[] = { OMCID_IOC_LAN_PORT_CFG_GET, OMCID_IOC_LAN_PORT_STATUS_GET, OMCID_IOC_LAN_PORT_DISABLE,
					    OMCID_IOC_GPE_TABLE_ENTRY_GET, OMCID_IOC_GPE_TABLE_ENTRY_SET };
		expect(g_cap.n == 5 && cmds_are(0, want, 5) && g->data[2] == 1,
		       "264 lock: the PPTP disabled (stock2 @0x4248ac)");
	}
	/* UNI-G unlock -> the PPTP re-runs its whole update: config + enable */
	g_cap.n = 0;
	c[2] = 0;
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_SET, 264, 0x0101, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK, "264 unlock -> OK");
	expect(g_cap.n == 17 && g_cap.ev[0].cmd == OMCID_IOC_LAN_PORT_CAP_GET && g_cap.ev[12].cmd == OMCID_IOC_LAN_PORT_ENABLE &&
	       g_lf.st[0].uni_port_en == 1, "264 unlock: PPTP me_refresh = config (10) + enable (7) (stock2 @0x4248d0)");
	/* attr 1 Config option status: a bit outside the 0x7000 valid mask -> PARAM_ERR (INFERENCE on the BF rule) */
	set_be16(c, 0x8000);
	set_be16(c + 2, 0x0001);
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_SET, 264, 0x0101, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "264 config option status bit 0 -> PARAM_ERR");
	set_be16(c + 2, 0x1000);
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_SET, 264, 0x0101, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK, "264 0x1000 -> OK");
}
OMCID_UTEST(t_uni_unig);

/* ============================================================================================ 329 VEIP ==== */
static void t_uni_veip(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *v = NULL;
	u8 d[31], p[17], c[4], rsp[OMCI_FRAME_MAX];
	u32 idx = 99;
	env(&ctx, &mib);
	memset(d, 0, sizeof d);
	set_be16(d + 29, 0xffff);       /* data_1v_8q.ini l.56 "329 0x0101 0 0 \0.. 0 0xffff" */
	/* without the hidden PPTP of the same instance the unlock misses map 27 -> the VEIP init fails, as stock2's would */
	expect(tmpl_create(&ctx, &mib, 329, 0x0101, d, sizeof d, false, NULL) == OMCI_MR_PROC_ERR &&
	       !mib_me_find(&mib, 329, 0x0101), "329 without '? 11 0x0101' -> init fails, no ME");
	/* the stock2 VEIP template: "? 11 0x0101 ..." first (hidden), then the VEIP */
	pptp_tmpl(p);
	expect(tmpl_create(&ctx, &mib, 11, 0x0101, p, sizeof p, true, NULL) == OMCI_MR_OK, "hidden 11 0x0101");
	g_cap.n = 0;
	expect(tmpl_create(&ctx, &mib, 329, 0x0101, d, sizeof d, false, &v) == OMCI_MR_OK && v, "329 create -> OK");
	expect(g_cap.n == 6 && g_cap.ev[0].cmd == OMCID_IOC_LAN_PORT_CFG_GET && g_cap.ev[1].cmd == OMCID_IOC_LAN_PORT_STATUS_GET &&
	       g_cap.ev[2].cmd == OMCID_IOC_GPE_TABLE_ENTRY_GET,
	       "329 create: _enabled on the already-enabled port (avail CFG_GET, STATUS, no ENABLE, two LAN-row RMWs)");
	expect(omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, 0x0101, &idx) == OMCI_API_SUCCESS && idx == 0, "329: VEIP map 30 -> 0");
	/* lock is honoured (REFUTES "always force-UNLOCK") */
	set_be16(c, 0x8000);
	c[2] = 1;
	g_cap.n = 0;
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_SET, 329, 0x0101, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       g_lf.st[0].uni_port_en == 0 &&
	       g_cap.ev[2].cmd == OMCID_IOC_LAN_PORT_DISABLE, "329 lock -> the LAN port disabled (stock2 @0x426c80)");
	c[2] = 0;
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_SET, 329, 0x0101, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       g_lf.st[0].uni_port_en == 1, "329 unlock -> enabled again");
	/* attr 4 TCP/UDP pointer is writable, attr 5 is not */
	set_be16(c, 0x1000);
	set_be16(c + 2, 0x0001);
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_SET, 329, 0x0101, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(v->data + 27) == 1, "329 Set TCP/UDP ptr -> stored (no validate: @0x426c1c is a no-op)");
	set_be16(c, 0x0800);
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_SET, 329, 0x0101, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_ATTR_FAILED,
	       "329 Set IANA port (RO) -> ATTR_FAILED");
	expect(mib_me_delete_ex(&ctx, &mib, v->class_id, v->instance) == OMCI_MR_OK &&
	       omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, 0x0101, &idx) == OMCI_API_NOT_FOUND, "329 destroy: VEIP map emptied");
	/* MIB reset empties the group's maps */
	tmpl_create(&ctx, &mib, 329, 0x0101, d, sizeof d, false, NULL);
	omcid_groups_reset(&ctx);
	expect(omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, 0x0101, &idx) == OMCI_API_NOT_FOUND, "groups reset: VEIP map emptied");
}
OMCID_UTEST(t_uni_veip);

/* ================================================================================ the bridge-port legs ===== */
static void bridge_with_port(struct omci_ctx *ctx, struct mib *mib, u8 tp_type, u16 tp_ptr, bool dir3)
{
	u8 c[20], rsp[OMCI_FRAME_MAX];
	struct omci_msg r;
	u32 bidx = 0;
	msbp_content(c, 1, 1, 0, 0, 0);
	xfer(ctx, mib, 0x70, OMCI_ACT_CREATE, 45, 1, c, 17, rsp, &r);
	if (dir3 && omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, 1, &bidx) == OMCI_API_SUCCESS)
		ctx->api.bridge[bidx].direction = 3;
	mbpcd_content(c, 1, tp_type, tp_ptr, 0);
	g_cap.n = 0;
	expect(xfer(ctx, mib, 0x71, OMCI_ACT_CREATE, 47, 2, c, 14, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "bridge leg: 47 created");
}

static void t_uni_bridge_legs(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u8 d[31];
	u32 bp = 99;
	/* tp 1: the PPTP's LAN 0 bound to the bridge port (direction 3): LAN row base queue 0x80, index = bridge port */
	env(&ctx, &mib);
	pptp_tmpl(d);
	tmpl_create(&ctx, &mib, 11, 0x0101, d, 17, false, NULL);
	ctx.api.color_marking_us[0] = 5;   /* what the priority-queue ME (QoS group) would store */
	ctx.api.color_marking_ds[0] = 2;
	bridge_with_port(&ctx, &mib, 1, 0x0101, true);
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 2, &bp) == OMCI_API_SUCCESS, "tp 1: bridge port mapped");
	expect(lp_row(0, LP_QUEUE_MARKING) == 2 && rowget(&g_cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_INGRESS_COLOR) == 5,
	       "tp 1: LAN row queue marking = DS colour, bridge-port ingress colour = US colour (stock2 @0x43c3c0 / @0x43c3ce)");
	expect(lp_row(0, LP_BASE_QUEUE) == 0x80 && lp_row(0, LP_IW_OPTION) == 0 && lp_row(0, LP_IW_INDEX) == bp,
	       "tp 1: LAN row 0 interworking (0x80, 0, port) (stock2 @0x43c2ec)");
	expect(rowget(&g_cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_TP_TYPE) == 0 &&
	       rowget(&g_cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_TP_POINTER) == 0, "tp 1: bridge port TP (0, LAN 0)");
	expect(row_egress(&g_cap, 0, 0) == bp, "tp 1: the bridge's UNI flooding slot 0 = the port");

	/* tp 1 without direction 3: no LAN-row interworking */
	env(&ctx, &mib);
	tmpl_create(&ctx, &mib, 11, 0x0101, d, 17, false, NULL);
	bridge_with_port(&ctx, &mib, 1, 0x0101, false);
	expect(lp_row(0, LP_BASE_QUEUE) == 0, "tp 1, direction != 3: LAN row not bound");

	/* tp 11: the VEIP's LAN index through map 30 */
	env(&ctx, &mib);
	tmpl_create(&ctx, &mib, 11, 0x0101, d, 17, true, NULL);
	memset(d, 0, sizeof d);
	set_be16(d + 29, 0xffff);
	expect(tmpl_create(&ctx, &mib, 329, 0x0101, d, sizeof d, false, NULL) == OMCI_MR_OK, "tp 11: VEIP");
	bridge_with_port(&ctx, &mib, 11, 0x0101, true);
	omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 2, &bp);
	expect(lp_row(0, LP_BASE_QUEUE) == 0x80 && lp_row(0, LP_IW_INDEX) == bp, "tp 11: VEIP -> LAN 0 bound like a UNI");

	/* tp 11 with an unknown VEIP: the bridge port index is mapped anyway (stock2 order), no LAN row */
	env(&ctx, &mib);
	bridge_with_port(&ctx, &mib, 11, 0x0202, true);
	expect(omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 2, &bp) == OMCI_API_SUCCESS && lp_row(0, LP_BASE_QUEUE) == 0xdeadbeefu,
	       "tp 11 miss: bridge port mapped, LAN row untouched");

	/* tp 4: LAN port 4 (the CPU port) with base queue 160, valid, dot1x state 1; bridge port TP (0, 4) */
	env(&ctx, &mib);
	bridge_with_port(&ctx, &mib, 4, 0, true);
	omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 2, &bp);
	expect(lp_row(4, LP_BASE_QUEUE) == 160 && lp_row(4, LP_IW_INDEX) == bp && lp_row(4, LP_VALID) == 1 &&
	       lp_row(4, LP_DOT1X_STATE) == 1, "tp 4: LAN row 4 = (0xa0, 0, port), valid, dot1x (stock2 @0x43c7e2-0x43c7f6)");
	expect(rowget(&g_cap, OMCID_GPE_TBL_BRIDGE_PORT, bp, BP_TP_POINTER) == 4, "tp 4: bridge port TP pointer 4");
	env(&ctx, &mib);
	bridge_with_port(&ctx, &mib, 4, 0, false);
	expect(lp_row(4, LP_VALID) == 0xdeadbeefu, "tp 4, direction != 3: LAN port 4 untouched");

	/* tp 7 (xDSL): map 31 is never filled -> nothing beyond the port itself, even with a PPTP UNI of that id (map 27) */
	env(&ctx, &mib);
	pptp_tmpl(d);
	tmpl_create(&ctx, &mib, 11, 0x0101, d, 17, false, NULL);
	bridge_with_port(&ctx, &mib, 7, 0x0101, true);
	expect(lp_row(0, LP_BASE_QUEUE) == 0, "tp 7: xDSL map miss, the PPTP's LAN row not bound");

	/* tp 11 through the VEIP map ONLY: a VEIP on the OFF port 1 inits without a PPTP (lan_is_available 0) */
	env(&ctx, &mib);
	memset(d, 0, sizeof d);
	set_be16(d + 29, 0xffff);
	expect(tmpl_create(&ctx, &mib, 329, 0x0102, d, sizeof d, false, NULL) == OMCI_MR_OK,
	       "329 on an OFF port: _enabled stops at lan_is_available, init OK without a PPTP");
	bridge_with_port(&ctx, &mib, 11, 0x0102, true);
	omci_map_index_get(&ctx, OMCI_MAP_MACBRIDGEPORT, 2, &bp);
	expect(lp_row(1, LP_BASE_QUEUE) == 0x88 && lp_row(1, LP_IW_INDEX) == bp, "tp 11: VEIP 0x0102 -> LAN 1, base queue 0x88");
}
OMCID_UTEST(t_uni_bridge_legs);

/* ============================================================================== 134 IP host config data == */
static int set134(struct omci_ctx *ctx, struct mib *mib, u16 inst, u16 mask, const u8 *vals, u32 n, struct omci_msg *r)
{
	static u8 rsp[OMCI_FRAME_MAX];   /* r->content points into it after the return */
	u8 c[32];
	set_be16(c, mask);
	memcpy(c + 2, vals, n);
	if (xfer(ctx, mib, 0x34, OMCI_ACT_SET, 134, inst, c, 2 + n, rsp, r) != 0)
		return -1;
	return r->content[0];
}

static void t_uni_iphost(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *me = NULL;
	u8 v[26], c[2], rsp[OMCI_FRAME_MAX];
	env(&ctx, &mib);
	uci_fixture("network.host.ipaddr", "10.1.2.3");
	uci_fixture("network.host.netmask", "255.255.255.0");
	uci_fixture("network.host.host_name", "this-uci-host-name-is-much-longer-than-25");
	uci_fixture("network.host.clientid", "a-client-id-of-thirty-chars-x");
	expect(tmpl_create(&ctx, &mib, 134, 0, NULL, 0, false, &me) == OMCI_MR_OK && me, "134 create -> OK");
	expect(me && me->data[32] == 10 && me->data[35] == 3 && me->data[38] == 255 &&
	       memcmp(me->data + 97, "this-uci-host-name-is-muc", 25) == 0 &&
	       memcmp(me->data + 7, "a-client-id-of-thirty-cha", 25) == 0,
	       "134 init: UCI ipaddr/netmask read; a long host_name bounded to 25 (OMCID-FIX(ip host init strcpy))");
	/*@ OMCID-FIX(ip host init no stage) + OMCID-FIX(ip host via netifd): the init hands netifd nothing and writes no UCI */
	expect(g_hr.n == 0, "134 init: nothing handed to netifd, no UCI write (the init is not the OLT's)");
	expect(g_cap.n == 0, "134: no GPON ioctl at all");
	/* DHCP: one dynamic interface on @host */
	g_hr.n = 0;
	v[0] = 1;
	expect(set134(&ctx, &mib, 0, 0x8000, v, 1, &r) == OMCI_MR_OK, "134 Set IP options 1 -> OK");
	expect(cmd_is(0, "dynamic omci_host device=@host proto=dhcp clientid=00612d636c69656e742d69642d6f662d7468697274792d636861") && g_hr.n == 1,
	       "134 DHCP: netifd's dynamic interface omci_host, proto dhcp + the ONT id as clientid (00 + its bytes as hex, "
	       "OMCID-FIX(ip host dhcp client id)); no UCI, no ifup");
	/*@ the ONT identifier with a quote, 25 characters with no NUL: all 25 handed, no more (OMCID-FIX(ip host strlen)) */
	g_hr.n = 0;
	memcpy(v, "ab'cdefghijklmnopqrstuvwxy", 25);
	expect(set134(&ctx, &mib, 0, 0x2000, v, 25, &r) == OMCI_MR_OK &&
	       cmd_is(0, "dynamic omci_host device=@host proto=dhcp clientid=00616227636465666768696a6b6c6d6e6f707172737475767778"),
	       "134 ONT id: its bytes as hex (no shell), 25 bytes taken, no over-read");
	/* r684 IH3: a byte outside ASCII and the NUL that ends the identifier: type 0 + every byte before it, as hex */
	g_hr.n = 0;
	memset(v, 0, 25);
	memcpy(v, "\xff\"\x01\0A", 5);
	expect(set134(&ctx, &mib, 0, 0x2000, v, 25, &r) == OMCI_MR_OK &&
	       cmd_is(0, "dynamic omci_host device=@host proto=dhcp clientid=00ff2201"),
	       "134 ONT id: type 0 + every byte up to its NUL as hex (a byte outside ASCII, a quote)");
	memcpy(v, "ab'cdefghijklmnopqrstuvwxy", 25);
	(void)set134(&ctx, &mib, 0, 0x2000, v, 25, &r);
	/* static with a gateway */
	g_hr.n = 0;
	{
		u8 st[13] = { 0, 192, 168, 7, 2, 255, 255, 255, 0, 192, 168, 7, 1 };
		expect(set134(&ctx, &mib, 0, 0x9c00, st, 13, &r) == OMCI_MR_OK &&
		       cmd_is(0, "dynamic omci_host device=@host proto=static ipaddr=[192.168.7.2] netmask=255.255.255.0 "
			      "gateway=192.168.7.1") && g_hr.n == 1, "134 static + gateway: the address handed to netifd");
		/* static with no address: no interface (removed), never 0.0.0.0 */
		u8 z[13] = { 0 };
		g_hr.n = 0;
		expect(set134(&ctx, &mib, 0, 0x9c00, z, 13, &r) == OMCI_MR_OK && cmd_is(0, "remove omci_host") && g_hr.n == 1,
		       "134 static with no address: the dynamic interface removed, no 0.0.0.0");
		g_hr.n = 0;
		expect(set134(&ctx, &mib, 0, 0x9c00, st, 13, &r) == OMCI_MR_OK && g_hr.n == 1, "134 static again: handed over");
	}
	/* a Set of the MAC address only: not in the update mask (0xbf06) -> stored, no request */
	g_hr.n = 0;
	memcpy(v, "\x01\x02\x03\x04\x05\x06", 6);
	expect(set134(&ctx, &mib, 0, 0x4000, v, 6, &r) == OMCI_MR_OK && g_hr.n == 0, "134 MAC-only Set: nothing to netifd");
	/* IP options with a bit outside 0x0f -> PARAM_ERR (INFERENCE on the BF rule) */
	v[0] = 0x10;
	expect(set134(&ctx, &mib, 0, 0x8000, v, 1, &r) == OMCI_MR_PARAM_ERR, "134 IP options 0x10 -> PARAM_ERR");
	/*@ a mask whose attributes need more than the 30 content bytes (1 + 25 + 4 + 4 = 34): stock2 answers 1 (its unpack
	 * @0x40a9d4 -> -2 -> result 1, measured in cli_xdiff), nothing handed over */
	{
		u8 big[30];
		memset(big, 0, sizeof big);
		big[0] = 0x39;
		g_hr.n = 0;
		expect(set134(&ctx, &mib, 0, 0xb400, big, 30, &r) == OMCI_MR_PROC_ERR && g_hr.n == 0,
		       "134 Set 0xb400 short of the gateway's 4 bytes -> PROC_ERR (1), nothing handed over");
	}
	v[0] = 1;   /* DHCP for the Get hooks below */
	(void)set134(&ctx, &mib, 0, 0x8000, v, 1, &r);
	/* host's carrier back (netifd removed the dynamic interface with the link): handed over again from the stored ME */
	g_hr.n = 0;
	expect(omcid_ifevent(&ctx, &mib, "host", true) == 0 && g_hr.n == 1 &&
	       cmd_is(0, "dynamic omci_host device=@host proto=dhcp clientid=00616227636465666768696a6b6c6d6e6f707172737475767778"),
	       "134 link up: ifup of host hands the OLT's interface over again");
	/* the get hooks, DHCP mode (options 1): the DEVICE host, and netifd's block of omci_host in resolv.conf */
	g_hr.mac[0] = 0xac; g_hr.mac[5] = 0x07;
	g_hr.addr[0] = 100; g_hr.addr[3] = 9;
	g_hr.mask[0] = 255; g_hr.mask[1] = 255;
	g_hr.route = "Iface\tDestination\tGateway\tFlags\nlan\t00000000\t0101A8C0\t0003\nhost\t00000000\t0A0A0201\t0003\n";
	g_hr.resolv = "# Interface lan\nnameserver 9.9.9.9\nsearch lan.example\n# Interface omci_host\nnameserver 8.8.8.8\n"
		      "search isp.example\n# Interface wan\nnameserver 1.1.1.1\n";
	set_be16(c, 0x40fe);
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_GET, 134, 0, c, 2, rsp, &r) == 0, "134 Get hooks");
	expect(me->data[1] == 0xac && me->data[6] == 0x07 && me->data[52] == 100 && me->data[55] == 9 && me->data[56] == 255,
	       "134 Get: MAC (SIOCGIFHWADDR), current address / mask (SIOCGIFADDR / SIOCGIFNETMASK) of device host");
	expect(me->data[60] == 0x0a && me->data[61] == 0x0a && me->data[62] == 0x02 && me->data[63] == 0x01,
	       "134 Get: current gateway = host's first /proc/net/route line, bytes in the printed order");
	expect(me->data[64] == 8 && me->data[68] == 1 && me->data[71] == 1,
	       "134 Get: DNS 1 = omci_host's nameserver; DNS 2 = the NEXT block's (stock2 does not stop at the next header)");
	expect(memcmp(me->data + 72, "isp.example", 11) == 0 && all_zero_t(me->data + 97, 25),
	       "134 Get: domain from omci_host's search line; host name all zero (@0x418228)");
	/* static mode: the current values ARE the configured ones */
	v[0] = 0;
	set134(&ctx, &mib, 0, 0x8000, v, 1, &r);
	set_be16(c, 0x00f8);
	xfer(&ctx, &mib, 3, OMCI_ACT_GET, 134, 0, c, 2, rsp, &r);
	expect(memcmp(me->data + 52, me->data + 32, 4) == 0 && memcmp(me->data + 60, me->data + 40, 4) == 0,
	       "134 Get static: current address / gateway = the IP address / Gateway attributes");
	/* Test action 18 */
	{
		u8 rq[OMCI_BASELINE_LEN];
		int n;
		mk_req(rq, 9, (u8)OMCID_UNI_ACT_TEST, 134, 0, NULL, 0);
		n = msg_handle(&ctx, &mib, rq, sizeof rq, rsp, OMCI_FRAME_MAX);
		expect(n > 0 && omci_parse(rsp, (u32)n, &r) == 0 && r.content[0] == 0, "134 Test (action 18) -> answered, result 0");
	}
	/* shutdown (a MIB reset, a Delete): the OLT's interface removed at once — no revert of the network package */
	g_hr.n = 0;
	expect(mib_me_delete_ex(&ctx, &mib, me->class_id, me->instance) == OMCI_MR_OK && cmd_is(0, "remove omci_host") && g_hr.n == 1,
	       "134 destroy: the dynamic interface removed, nothing reverted");
	expect(omcid_iphost_me(&mib) == NULL, "134 destroy: no IP host left, none bound");
	/*@ OMCID-FIX(one ip host): beside THE IP host (instance 0 again), instance 1 (stock2: network.lan) and instance 2 have no
	 * interface (OMCID-FIX(ip host via netifd), (ip host ifname assert)) */
	me = NULL;
	expect(tmpl_create(&ctx, &mib, 134, 0, NULL, 0, false, &me) == OMCI_MR_OK && me && omcid_iphost_me(&mib) == me,
	       "134 instance 0 made again: THE IP host");
	g_hr.n = 0;
	uci_fixture("network.lan.ipaddr", "10.9.9.9");
	expect(tmpl_create(&ctx, &mib, 134, 1, NULL, 0, false, &me) == OMCI_MR_OK && g_hr.n == 0 && me && me->data[32] == 0 &&
	       omcid_iphost_me(&mib) && omcid_iphost_me(&mib)->instance == 0,
	       "134 instance 1 beside 0 -> no interface: no network section read, nothing handed over, 0 stays THE IP host");
	v[0] = 1;
	expect(set134(&ctx, &mib, 1, 0x8000, v, 1, &r) == OMCI_MR_OK && g_hr.n == 0 && me->data[0] == 1,
	       "134 instance 1 Set: stored, nothing handed to netifd (the OLT never rewrites the LAN side)");
	expect(omcid_ifevent(&ctx, &mib, "lan", true) == -16, "134 instance 1: an ifup of lan reaches no ME");
	g_hr.n = 0;
	expect(tmpl_create(&ctx, &mib, 134, 2, NULL, 0, false, &me) == OMCI_MR_OK && g_hr.n == 0, "134 instance 2 -> nothing");
	set_be16(c, 0x4000);
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_GET, 134, 2, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
	       "134 instance 2 Get: answered (stock2 would abort on its assert)");
	expect(g_hr.net_opts >= 20 && g_hr.net_bad == 0,
	       "134: every option handed to netifd is a key of omcid_net_ops.h's table with its kind's value count, under a proto "
	       "the key rides (r684 IH3)");
}
OMCID_UTEST(t_uni_iphost);

/*@ r684 part IH1 (TASKS #825), OMCID-FIX(one ip host): a MIB that shows the OLT IP host 1 alone — the PTIN-family models' (the
 * operator's gateway uploads one IP host, instance 1, with its own MAC) — binds IP host 1 to the host interface: its init reads
 * network.host, its MAC is the netdev's at a Get AND in the MIB upload, the OLT's DHCP / static Set is handed to netifd, the
 * host's ifup hands it over again and an ifup of omci_host refreshes it. THE RULE ranks a shown instance before a hidden one and
 * never binds an added (NO_IF) one; the bound one's Delete passes the binding on (outside a teardown). Each "instance 0" site
 * reverted fails here (cli_mutants.py iphost_one_*) */
static void t_uni_iphost_one(void)
{
	static const u8 zero[OMCID_ME_DATA_MAX];
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *me = NULL, *h0 = NULL, *h2 = NULL;
	u8 v[26], c[2], rsp[OMCI_FRAME_MAX];
	int err = 0;
	env(&ctx, &mib);
	uci_fixture("network.host.ipaddr", "10.1.2.3");
	/* the PTIN-family template: `134 1`, its only ME 134 */
	expect(tmpl_create(&ctx, &mib, 134, 1, NULL, 0, false, &me) == OMCI_MR_OK && me && omcid_iphost_me(&mib) == me,
	       "134 only instance 1, shown: THE IP host");
	expect(me && me->data[32] == 10 && me->data[35] == 3 && g_hr.n == 0,
	       "134/1 THE IP host: its init reads network.host, hands netifd nothing");
	omcid_iphost_settle(&ctx, &mib);
	expect(omcid_iphost_me(&mib) == me && me->data[32] == 10, "134/1: the build's settle keeps it (no second read)");
	/* the MAC the OLT reads: the netdev's, at a Get and in the MIB upload */
	g_hr.mac[0] = 0xac; g_hr.mac[1] = 0x9a; g_hr.mac[5] = 0x11;
	set_be16(c, 0x4000);
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_GET, 134, 1, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       r.content[3] == 0xac && r.content[4] == 0x9a && r.content[8] == 0x11,
	       "134/1 Get attribute 2: the host netdev's MAC (SIOCGIFHWADDR host)");
	memset(me->data + 1, 0, 6);
	g_hr.mac[5] = 0x12;
	expect(mib_copy_ex(&ctx, &mib) == 0 && me->data[1] == 0xac && me->data[6] == 0x12,
	       "134/1 MIB upload: the snapshot reads the netdev's MAC into it (not the stored zero)");
	/* the OLT's addressing goes to netifd */
	g_hr.n = 0;
	v[0] = 1;
	expect(set134(&ctx, &mib, 1, 0x8000, v, 1, &r) == OMCI_MR_OK && g_hr.n == 1 &&
	       cmd_is(0, "dynamic omci_host device=@host proto=dhcp"), "134/1 Set DHCP: handed to netifd as omci_host");
	{
		u8 st[13] = { 0, 192, 168, 7, 2, 255, 255, 255, 0, 0, 0, 0, 0 };
		g_hr.n = 0;
		expect(set134(&ctx, &mib, 1, 0x9c00, st, 13, &r) == OMCI_MR_OK && g_hr.n == 1 &&
		       cmd_is(0, "dynamic omci_host device=@host proto=static ipaddr=[192.168.7.2] netmask=255.255.255.0"),
		       "134/1 Set static: the address handed to netifd");
	}
	v[0] = 1;
	(void)set134(&ctx, &mib, 1, 0x8000, v, 1, &r);
	/* the host's carrier back hands it over again; omci_host's lease refreshes IP host 1's current values */
	g_hr.n = 0;
	g_hr.addr[0] = 100; g_hr.addr[3] = 9;
	expect(omcid_ifevent(&ctx, &mib, "host", true) == 0 && g_hr.n == 1 && cmd_is(0, "dynamic omci_host device=@host proto=dhcp"),
	       "134/1 link up: ifup of host hands IP host 1's addressing over again");
	expect(me->data[52] == 100 && me->data[55] == 9, "134/1 ifup: its current address refreshed from the host device");
	g_hr.addr[3] = 10;
	expect(omcid_ifevent(&ctx, &mib, OMCID_NET_IPHOST, true) == 0 && me->data[55] == 10,
	       "134/1 ifup of omci_host: IP host 1's current address follows the lease");
	/* an added (NO_IF) instance 0 ranks nowhere; a hidden one ranks after a shown one */
	h0 = mib_me_create_ex(&ctx, &mib, 134, 0, OMCID_MECREATE_ACTIVE | OMCID_MECREATE_NO_IF, zero, &err);
	expect(h0 && omcid_iphost_me(&mib) == me && omcid_iphost_pick(&mib) == me,
	       "134/0 added by ip_hosts (NO_IF) beside 1: 1 stays THE IP host");
	expect(mib_me_delete_ex(&ctx, &mib, 134, 0) == OMCI_MR_OK, "134/0 NO_IF deleted");
	g_hr.n = 0;
	expect(tmpl_create(&ctx, &mib, 134, 0, NULL, 0, true, &h0) == OMCI_MR_OK && h0 && omcid_iphost_me(&mib) == me &&
	       g_hr.n == 0, "134/0 hidden ('?') made beside a shown 1: 1 stays THE IP host, nothing handed over");
	expect(mib_me_delete_ex(&ctx, &mib, 134, 0) == OMCI_MR_OK && g_hr.n == 0, "134/0 hidden deleted: nothing removed");
	/* the bound one's Delete (no teardown): the next by the rule is bound, the OLT's interface removed once */
	expect(tmpl_create(&ctx, &mib, 134, 2, NULL, 0, false, &h2) == OMCI_MR_OK && h2 && omcid_iphost_me(&mib) == me,
	       "134/2 made beside 1: 1 stays THE IP host");
	g_hr.n = 0;
	expect(mib_me_delete_ex(&ctx, &mib, 134, 1) == OMCI_MR_OK && g_hr.n == 1 && cmd_is(0, "remove omci_host") &&
	       omcid_iphost_me(&mib) == h2, "134/1 deleted: omci_host removed once, IP host 2 bound next");
	(void)mib_me_delete_ex(&ctx, &mib, 134, 2);
	/* the old PTIN-family template's form: a hidden 0 made first, then a shown 1 — 1 ranks first */
	me = h0 = NULL;
	expect(tmpl_create(&ctx, &mib, 134, 0, NULL, 0, true, &h0) == OMCI_MR_OK && h0 && omcid_iphost_me(&mib) == h0,
	       "hidden 134/0 alone: THE IP host by the second arm (none shown)");
	expect(tmpl_create(&ctx, &mib, 134, 1, NULL, 0, false, &me) == OMCI_MR_OK && me && omcid_iphost_me(&mib) == me &&
	       me->data[32] == 10, "then a shown 134/1: it ranks first, claims THE IP host and reads network.host");
	omcid_iphost_settle(&ctx, &mib);
	expect(omcid_iphost_me(&mib) == me, "the build's settle: IP host 1 (shown) stays bound");
}
OMCID_UTEST(t_uni_iphost_one);

/* r684 part IH2: A TEARDOWN BINDS NOTHING ANEW. Every teardown of the MIB (mib_destroy_ex: the exit, a re-registration, a MIB
 * reset's) removes the OLT's interface ONCE, as the base did for its one interface (DATA, the base c9e0c3431 measured with these
 * shapes: `[remove omci_host]` alone in each — logs/IH2_rd_probe_c9e0c3431.log; IH1's 51e2a0497 sent three: every instance took
 * the binding in turn); a single Delete of the bound instance still passes it on (t_uni_iphost_one). Shapes: the D-Link's (0, 1, 2
 * shown) made 0-1-2 and 2-1-0; teardowns: the exit's, the re-registration's, the MIB reset's, an exit after the OLT's DHCP */
static void t_uni_iphost_teardown(void)
{
	static const char *const how[] = { "exit", "re-registration", "MIB reset", "exit after an OLT DHCP" };
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	u8 v[2] = { 1, 0 };
	for (int s = 0; s < 2; s++)
		for (int t = 0; t < 4; t++) {
			char what[128];
			env(&ctx, &mib);
			for (int k = 0; k < 3; k++)
				(void)tmpl_create(&ctx, &mib, 134, (u16)(s ? 2 - k : k), NULL, 0, false, NULL);
			if (t == 3)
				(void)set134(&ctx, &mib, 0, 0x8000, v, 1, &r);
			g_hr.n = 0;
			if (t == 1)
				omcid_rereg_teardown(&ctx, &mib);
			else if (t == 2)
				(void)mib_reset_ex(&ctx, &mib, true);
			else
				(void)mib_destroy_ex(&ctx, &mib);
			snprintf(what, sizeof what, "134 teardown: three IP hosts made %s, the %s: omci_host removed once, as the base",
				 s ? "2-1-0" : "0-1-2", how[t]);
			expect(g_hr.n == 1 && cmd_is(0, "remove omci_host"), what);
			if (t != 2) {
				snprintf(what, sizeof what, "134 teardown: three IP hosts made %s, after the %s: none bound",
					 s ? "2-1-0" : "0-1-2", how[t]);
				expect(omcid_iphost_me(&mib) == NULL && !mib.iphost_bound, what);
			}
		}
	/* the MIB lives on after a teardown: a single Delete of the bound one passes it on again */
	{
		struct me *h1 = NULL;
		env(&ctx, &mib);
		for (u16 k = 0; k < 3; k++)
			(void)tmpl_create(&ctx, &mib, 134, k, NULL, 0, false, NULL);
		(void)mib_destroy_ex(&ctx, &mib);
		for (u16 k = 0; k < 3; k++)
			(void)tmpl_create(&ctx, &mib, 134, k, NULL, 0, false, k == 1 ? &h1 : NULL);
		g_hr.n = 0;
		expect(mib_me_delete_ex(&ctx, &mib, 134, 0) == OMCI_MR_OK && g_hr.n == 1 && cmd_is(0, "remove omci_host") &&
		       h1 && omcid_iphost_me(&mib) == h1, "134 teardown: after a teardown, a single Delete of the bound 0 passes it on to 1");
	}
}
OMCID_UTEST(t_uni_iphost_teardown);

/* r684 part IH2: WHEN THE IP HOST MOVES. (1) The instance it leaves holds what an unbound instance holds — its image as built with
 * no interface — at a claim (a hidden 0 that claimed first, then a shown 1: the reader's P2) and at the build's settle; a move while
 * the OLT's addressing of the left one was in force removes it from netifd. (2) A pass-on (a single Delete of the bound one) hands
 * netifd what the OLT wrote into the new IP host at once — the OLT re-sending the same value would be no update. (3) The host's
 * carrier back hands only the OLT's addressing in force, never an image the init read (the owner's network.host) */
static void t_uni_iphost_move(void)
{
	static const u8 zero[OMCID_ME_DATA_MAX];
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *h0 = NULL, *h1 = NULL;
	u8 v[2] = { 1, 0 };
	/* (1) at a claim */
	env(&ctx, &mib);
	uci_fixture("network.host.ipaddr", "10.1.2.3");
	uci_fixture("network.host.netmask", "255.255.255.0");
	uci_fixture("network.host.clientid", "owner-client-id");
	expect(tmpl_create(&ctx, &mib, 134, 0, NULL, 0, true, &h0) == OMCI_MR_OK && h0 && omcid_iphost_me(&mib) == h0 &&
	       h0->data[32] == 10 && h0->data[7] == 'o', "134 move: a hidden 0 alone claims THE IP host and reads network.host");
	g_hr.n = 0;
	expect(tmpl_create(&ctx, &mib, 134, 1, NULL, 0, false, &h1) == OMCI_MR_OK && h1 && omcid_iphost_me(&mib) == h1 &&
	       h1->data[32] == 10 && h1->data[7] == 'o', "134 move: a shown 1 then claims it, with the init's read of network.host");
	expect(h0 && memcmp(h0->data, zero, h0->cls->data_size) == 0 && g_hr.n == 0,
	       "134 move: the hidden 0 it left holds an unbound instance's image (no owner address, no client id), nothing to netifd");
	/* (1) at the settle: 0 claimed at its init, 1 beside it, 0 hidden from the upload later in the build */
	env(&ctx, &mib);
	uci_fixture("network.host.ipaddr", "10.1.2.3");
	h0 = h1 = NULL;
	(void)tmpl_create(&ctx, &mib, 134, 0, NULL, 0, false, &h0);
	(void)tmpl_create(&ctx, &mib, 134, 1, NULL, 0, false, &h1);
	expect(h0 && h1 && omcid_iphost_me(&mib) == h0 && h0->data[32] == 10 && h1->data[32] == 0,
	       "134 move: 0 and 1 shown: 0 THE IP host with the owner's read, 1 unbound");
	if (h0)
		h0->flags |= OMCI_ME_F_NO_UPLOAD;
	g_hr.n = 0;
	omcid_iphost_settle(&ctx, &mib);
	expect(h1 && omcid_iphost_me(&mib) == h1 && h1->data[32] == 10, "134 move: the settle binds the shown 1, with the owner's read");
	expect(h0 && memcmp(h0->data, zero, h0->cls->data_size) == 0 && g_hr.n == 0,
	       "134 move: the settle's left 0 holds an unbound instance's image, nothing to netifd");
	/* (1) a move while the OLT's addressing of the left one is in force (a command-pipe Create ranking first) */
	env(&ctx, &mib);
	h0 = h1 = NULL;
	(void)tmpl_create(&ctx, &mib, 134, 1, NULL, 0, false, &h1);
	(void)set134(&ctx, &mib, 1, 0x8000, v, 1, &r);
	g_hr.n = 0;
	expect(tmpl_create(&ctx, &mib, 134, 0, NULL, 0, false, &h0) == OMCI_MR_OK && h0 && omcid_iphost_me(&mib) == h0 &&
	       g_hr.n == 1 && cmd_is(0, "remove omci_host"), "134 move: a move removes the OLT's interface the left one had in force");
	g_hr.n = 0;
	expect(omcid_ifevent(&ctx, &mib, "host", true) == 0 && g_hr.n == 0,
	       "134 move: a move: the host's carrier back hands nothing for the new IP host (no OLT addressing of it)");
	/* (2) the pass-on: the OLT's DHCP stored in 1 while it was not THE IP host, then 0 (bound, addressed) deleted */
	env(&ctx, &mib);
	h0 = h1 = NULL;
	(void)tmpl_create(&ctx, &mib, 134, 0, NULL, 0, false, &h0);
	(void)tmpl_create(&ctx, &mib, 134, 1, NULL, 0, false, &h1);
	g_hr.n = 0;
	expect(set134(&ctx, &mib, 1, 0x8000, v, 1, &r) == OMCI_MR_OK && g_hr.n == 0 && h1 && h1->data[0] == 1,
	       "134 pass-on: the OLT's DHCP on unbound 1 stored, nothing to netifd");
	(void)set134(&ctx, &mib, 0, 0x8000, v, 1, &r);
	g_hr.n = 0;
	expect(mib_me_delete_ex(&ctx, &mib, 134, 0) == OMCI_MR_OK && omcid_iphost_me(&mib) == h1 && g_hr.n == 2 &&
	       cmd_is(0, "remove omci_host") && cmd_is(1, "dynamic omci_host device=@host proto=dhcp"),
	       "134 pass-on: 0 deleted, 1 bound and the DHCP the OLT wrote into it handed to netifd at once");
	g_hr.n = 0;
	expect(omcid_ifevent(&ctx, &mib, "host", true) == 0 && g_hr.n == 1 && cmd_is(0, "dynamic omci_host device=@host proto=dhcp"),
	       "134 pass-on: the host's carrier back hands IP host 1's addressing again");
	g_hr.n = 0;
	expect(set134(&ctx, &mib, 1, 0x8000, v, 1, &r) == OMCI_MR_OK && g_hr.n == 0,
	       "134 pass-on: the OLT re-sending the same DHCP is no update (why the pass-on hands it)");
	/* (3) the host's carrier back with no OLT addressing: the init's read of the owner's address is not handed */
	env(&ctx, &mib);
	uci_fixture("network.host.ipaddr", "10.1.2.3");
	uci_fixture("network.host.netmask", "255.255.255.0");
	h0 = NULL;
	(void)tmpl_create(&ctx, &mib, 134, 0, NULL, 0, false, &h0);
	g_hr.n = 0;
	expect(h0 && h0->data[32] == 10 && omcid_ifevent(&ctx, &mib, "host", true) == 0 && g_hr.n == 0,
	       "134 init image: host up hands nothing (the init's read of network.host is the owner's, not the OLT's)");
	(void)set134(&ctx, &mib, 0, 0x8000, v, 1, &r);
	g_hr.n = 0;
	expect(omcid_ifevent(&ctx, &mib, "host", true) == 0 && g_hr.n == 1 && cmd_is(0, "dynamic omci_host device=@host proto=dhcp"),
	       "134 init image: after the OLT's DHCP, host up hands it");
}
OMCID_UTEST(t_uni_iphost_move);

/* a boot and a MIB reset leave the UCI store alone and netifd without the OLT's interface; an OLT Set
 * reaches netifd and never the UCI store; the reset takes it away */ /*@ TASKS #674 / #675 */
static void t_uni_iphost_boot(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *me = NULL;
	u8 st[13] = { 0, 10, 0, 0, 5, 255, 0, 0, 0, 10, 0, 0, 1 };
	env(&ctx, &mib);
	uci_fixture("network.host.proto", "none");
	expect(tmpl_create(&ctx, &mib, 134, 0, NULL, 0, false, &me) == OMCI_MR_OK && me && g_hr.n == 0,
	       "134 boot on the shipped config: nothing staged, nothing handed to netifd");
	expect(set134(&ctx, &mib, 0, 0x9c00, st, 13, &r) == OMCI_MR_OK && g_hr.n == 1 &&
	       cmd_is(0, "dynamic omci_host device=@host proto=static ipaddr=[10.0.0.5] netmask=255.0.0.0 gateway=10.0.0.1"),
	       "134 boot: the OLT's Set goes to netifd as interface omci_host");
	g_hr.n = 0;
	expect(mib_me_delete_ex(&ctx, &mib, 134, 0) == OMCI_MR_OK && g_hr.n == 1 && cmd_is(0, "remove omci_host"),
	       "134 boot: the MIB reset's teardown removes it at once");
	g_hr.n = 0;
	me = NULL;
	expect(tmpl_create(&ctx, &mib, 134, 0, NULL, 0, false, &me) == OMCI_MR_OK && me && g_hr.n == 0,
	       "134 boot: the re-create after the reset hands nothing over");
	expect(omcid_ifevent(&ctx, &mib, "host", true) == 0 && g_hr.n == 0,
	       "134 boot: host up with no OLT addressing: nothing handed over");
}
OMCID_UTEST(t_uni_iphost_boot);

/*@ W866 (TASKS #633 MT1, OMCID-FIX(ip hosts option)): an instance gpon.onu.ip_hosts added (create flag NO_IF) is bound to NO
 * interface: its init reads no UCI, a Set stores the value and hands netifd nothing, a Get reads no interface, its shutdown
 * removes nothing, and no ifup reaches it. Instance 0 WITH the flag is the case the flag decides (instance 1 has no interface
 * in ours either way since TASKS #675). */
static void t_uni_iphost_noif(void)
{
	static const u8 zero[OMCID_ME_DATA_MAX];
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *me;
	u8 v[26], c[2], rsp[OMCI_FRAME_MAX];
	int err = 0;
	env(&ctx, &mib);
	uci_fixture("network.host.ipaddr", "10.9.9.9");
	uci_fixture("network.host.netmask", "255.0.0.0");
	me = mib_me_create_ex(&ctx, &mib, 134, 0, OMCID_MECREATE_ACTIVE | OMCID_MECREATE_NO_IF, zero, &err);
	expect(me && err == 0 && (me->flags & OMCI_ME_F_NO_IF) && (me->flags & OMCI_ME_F_INITIALIZED) &&
	       !(me->flags & OMCI_ME_F_NO_UPLOAD), "134/0 NO_IF: created, initialised, uploaded");
	expect(me && g_hr.n == 0 && me->data[32] == 0 && me->data[36] == 0,
	       "134/0 NO_IF init: network.host not read (address 0), nothing handed over");
	v[0] = 1;
	expect(set134(&ctx, &mib, 0, 0x8000, v, 1, &r) == OMCI_MR_OK && g_hr.n == 0 && me && me->data[0] == 1,
	       "134/0 NO_IF Set IP options DHCP: stored, nothing handed to netifd");
	g_hr.mac[0] = 0xac;
	g_hr.addr[0] = 100;
	set_be16(c, 0x40c0);
	expect(xfer(&ctx, &mib, 5, OMCI_ACT_GET, 134, 0, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && me &&
	       me->data[1] == 0 && me->data[52] == 0, "134/0 NO_IF Get: answered, MAC / current address read from no interface");
	expect(omcid_ifevent(&ctx, &mib, "host", true) == -11 && g_hr.n == 0, "134/0 NO_IF: host up hands nothing over, reaches no ME");
	expect(omcid_ifevent(&ctx, &mib, "omci_host", true) == -11 && g_hr.n == 0, "134/0 NO_IF: an ifup of omci_host does not reach it");
	expect(mib_me_delete_ex(&ctx, &mib, 134, 0) == OMCI_MR_OK && g_hr.n == 0, "134/0 NO_IF delete: nothing removed");
	/* the control: the same instance without the flag reads network.host and hands the OLT's Set over */
	g_hr.n = 0;
	me = mib_me_create_ex(&ctx, &mib, 134, 0, OMCID_MECREATE_ACTIVE, zero, &err);
	expect(me && !(me->flags & OMCI_ME_F_NO_IF) && me->data[32] == 10 && g_hr.n == 0,
	       "134/0 without NO_IF: network.host read, nothing handed over at init");
	expect(set134(&ctx, &mib, 0, 0x8000, v, 1, &r) == OMCI_MR_OK && g_hr.n == 1 && cmd_is(0, "dynamic omci_host device=@host proto=dhcp"),
	       "134/0 without NO_IF: the OLT's DHCP handed to netifd");
}
OMCID_UTEST(t_uni_iphost_noif);

/* ============================================================================== 347 IPv6 host config data == */
static void t_uni_ip6host(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *me = NULL;
	u8 c[40], rsp[OMCI_FRAME_MAX];
	env(&ctx, &mib);
	uci_fixture("network.host6.ip6addr", "2001:db8::5 2001:db8::6");
	uci_fixture("network.host6.dns", "2001:4860:4860::8888 2001:4860:4860::8844");
	expect(tmpl_create(&ctx, &mib, 347, 1, NULL, 0, false, &me) == OMCI_MR_OK && me, "347 create -> OK");
	expect(me && (me->flags & OMCID_ME_F_HIDDEN), "347 hidden without feature 0x300 (stock2 @0x418a0c)");
	expect(me->data[48] == 0x20 && me->data[49] == 0x01 && me->data[63] == 5 && me->data[80] == 0x20 &&
	       me->data[95] == 0x88 && me->data[111] == 0x44, "347 init: ip6addr entry 0, dns entries 0 and 1");
	/*@ OMCID-FIX(ip host init no stage) + (ip host via netifd): the init hands netifd nothing (options bit 0 clear) */
	expect(g_hr.n == 0, "347 init: nothing handed to netifd, no UCI write");
	/* DHCPv6 + enable: netifd's dynamic interface omci_host6, proto dhcpv6 */
	g_hr.n = 0;
	set_be16(c, 0x8000);
	c[2] = 3;
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_SET, 347, 1, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       cmd_is(0, "dynamic omci_host6 device=@host proto=dhcpv6") && g_hr.n == 1, "347 DHCPv6 + enable");
	g_hr.n = 0;
	c[2] = 2;
	expect(xfer(&ctx, &mib, 9, OMCI_ACT_SET, 347, 1, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && g_hr.n == 1 &&
	       cmd_is(0, "remove omci_host6"), "347 DHCPv6 without the enable bit: no interface (removed)");
	/* the on-link prefix, static */
	g_hr.n = 0;
	set_be16(c, 0x8008);
	c[2] = 1;
	c[3] = 64;
	memset(c + 4, 0, 16);
	c[4] = 0x20; c[5] = 0x01; c[6] = 0x0d; c[7] = 0xb8; c[9] = 1;
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_SET, 347, 1, c, 20, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && g_hr.n == 1 &&
	       cmd_is(0, "dynamic omci_host6 device=@host proto=static ip6addr=[2001:db8::5] ip6prefix=[2001:db8:1::/64] "
		      "dns=[2001:4860:4860::8888,2001:4860:4860::8844]"),
	       "347 static + on-link prefix -> ip6prefix <prefix>/<length> (OMCID-FIX(ipv6 prefixlen int)), both DNS");
	/*@ DNS: a secondary equal to the primary is one list item (the list setter's memcmp, @0x428c82) */
	g_hr.n = 0;
	{
		static const u8 a[16] = { 0x20, 0x01, 0x0d, 0xb8, [15] = 0x53 };
		u8 dd[2 + 16];
		memcpy(dd + 2, a, 16);
		set_be16(dd, 0x0200);   /* attribute 7: primary DNS (data +80); a baseline Set carries one 16-byte address */
		expect(xfer(&ctx, &mib, 5, OMCI_ACT_SET, 347, 1, dd, 18, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK,
		       "347 Set primary DNS");
		g_hr.n = 0;
		set_be16(dd, 0x0100);   /* attribute 8: secondary DNS (data +96), the same address */
		expect(xfer(&ctx, &mib, 6, OMCI_ACT_SET, 347, 1, dd, 18, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       cmd_is(0, "dynamic omci_host6 device=@host proto=static ip6addr=[2001:db8::5] ip6prefix=[2001:db8:1::/64] "
			      "dns=[2001:db8::53]"), "347 DNS primary == secondary -> one item");
	}
	/* r684 IH3: the ONU identifier rides DHCPv6 only — a static request carries no clientid (netifd's static proto reads none) */
	{
		u8 id[2 + 25];
		memset(id, 0, sizeof id);
		set_be16(id, 0x2000);   /* attribute 3: ONU identifier (data +7) */
		memcpy(id + 2, "ont-six", 7);
		g_hr.n = 0;
		expect(xfer(&ctx, &mib, 7, OMCI_ACT_SET, 347, 1, id, sizeof id, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
		       g_hr.n == 1 && strstr(g_hr.cmd[0], " proto=static ") && !strstr(g_hr.cmd[0], "clientid"),
		       "347 static + an ONU identifier: no clientid (it rides DHCPv6)");
	}
	/* IP options above 0x0f -> PARAM_ERR */
	set_be16(c, 0x8000);
	c[2] = 0x10;
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_SET, 347, 1, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR, "347 options 0x10");
	/* the hooks: MAC + link-local of "host", DUID-LL from the MAC when no clientid */
	g_hr.mac[0] = 0xe8; g_hr.mac[5] = 0x0b;
	g_hr.ll6[0] = 0xfe; g_hr.ll6[1] = 0x80; g_hr.ll6[15] = 0x0b;
	set_be16(c, 0x5010);
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_GET, 347, 1, c, 2, rsp, &r) == 0, "347 Get hooks");
	expect(me->data[1] == 0xe8 && me->data[32] == 0xfe && me->data[47] == 0x0b && me->data[168] == 0 &&
	       me->data[169] == 3 && me->data[171] == 1 && me->data[172] == 0xe8 && me->data[177] == 0x0b,
	       "347 Get: MAC, link-local, DUID-LL 00 03 00 01 + MAC");
	/* G.988's attribute 15, Relay agent options (2 bytes, R/W) — stored and
	 * read back, nothing handed to netifd (the FGW6 uploads it; stock2's class ends at 14) */ /*@ TASKS #736 (OMCID-FIX(ipv6 host relay options)) */
	g_hr.n = 0;
	set_be16(c, 0x0002);
	c[2] = 0x12; c[3] = 0x34;
	expect(xfer(&ctx, &mib, 7, OMCI_ACT_SET, 347, 1, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK && g_hr.n == 0 &&
	       me->data[236] == 0x12 && me->data[237] == 0x34, "347 Set attr 15 (relay agent options) -> 0, stored, nothing driven");
	set_be16(c, 0x0002);
	expect(xfer(&ctx, &mib, 8, OMCI_ACT_GET, 347, 1, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 1) == 0x0002 && r.content[3] == 0x12 && r.content[4] == 0x34,
	       "347 Get attr 15 reads 0x1234 back");
	/* host up again: the stored IPv6 addressing handed over again; the teardown removes it */
	g_hr.n = 0;
	(void)omcid_ifevent(&ctx, &mib, "host", true);   /* -11: no ME 134 here to refresh — the hand-over runs first */
	expect(g_hr.n == 1 && strncmp(g_hr.cmd[0], "dynamic omci_host6 ", 19) == 0,
	       "347 link up: host's ifup hands omci_host6 over again");
	g_hr.n = 0;
	expect(mib_me_delete_ex(&ctx, &mib, 347, 1) == OMCI_MR_OK && cmd_is(0, "remove omci_host6") && g_hr.n == 1,
	       "347 destroy: the dynamic interface removed, nothing reverted");
	expect(g_hr.net_opts >= 10 && g_hr.net_bad == 0,
	       "347: every option handed to netifd is a key of omcid_net_ops.h's table with its kind's value count, under a proto "
	       "the key rides (r684 IH3)");
	/* features 0x300 -> visible */
	host_install(0x100);
	expect(tmpl_create(&ctx, &mib, 347, 2, NULL, 0, false, &me) == OMCI_MR_OK && !(me->flags & OMCID_ME_F_HIDDEN),
	       "347 with feature 0x100 -> visible");
	omcid_omcc_version_set(OMCID_OMCC_DEFAULT);   /* the store is process-wide */
}
OMCID_UTEST(t_uni_ip6host);

/* ========================================================================== 136 / 137 (OLT-created stores) == */
static void t_uni_olt_stores(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	u8 c[8], rsp[OMCI_FRAME_MAX];
	env(&ctx, &mib);
	set_be16(c, 0x1f90); c[2] = 6; c[3] = 0x20; set_be16(c + 4, 0x0005);
	expect(xfer(&ctx, &mib, 1, OMCI_ACT_CREATE, 136, 1, c, 6, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK, "136 create");
	set_be16(c, 0xf000);
	expect(xfer(&ctx, &mib, 2, OMCI_ACT_GET, 136, 1, c, 2, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(r.content + 3) == 0x1f90 && r.content[5] == 6 && r.content[6] == 0x20 && get_be16(r.content + 7) == 5,
	       "136 Get returns the four created values");
	set_be16(c, 0x4000); c[2] = 17;
	expect(xfer(&ctx, &mib, 3, OMCI_ACT_SET, 136, 1, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       mib_me_find(&mib, 136, 1)->data[2] == 17, "136 Set protocol");
	expect(xfer(&ctx, &mib, 4, OMCI_ACT_DELETE, 136, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       !mib_me_find(&mib, 136, 1), "136 delete");
	set_be16(c, 0xffff); set_be16(c + 2, 0x0001);
	expect(xfer(&ctx, &mib, 5, OMCI_ACT_CREATE, 137, 3, c, 4, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK &&
	       get_be16(mib_me_find(&mib, 137, 3)->data + 2) == 1, "137 create");
	expect(g_cap.n == 0 && g_hr.n == 0, "136/137: no ioctl, no UCI write, no ifup (pure stores)");
#if OMCID_ME_DATA_MAX >= 376
	expect(xfer(&ctx, &mib, 6, OMCI_ACT_CREATE, 157, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_OK, "157 create");
	set_be16(c, 0x8000); c[2] = 16;
	expect(xfer(&ctx, &mib, 7, OMCI_ACT_SET, 157, 1, c, 3, rsp, &r) == 0 && r.content[0] == OMCI_MR_PARAM_ERR,
	       "157 number of parts 16 -> PARAM_ERR (max 15)");
#else
	expect(xfer(&ctx, &mib, 6, OMCI_ACT_CREATE, 157, 1, NULL, 0, rsp, &r) == 0 && r.content[0] == OMCI_MR_UNKNOWN_ME,
	       "157 not registered while OMCID_ME_DATA_MAX < 376 -> UNKNOWN_ME");
#endif
}
OMCID_UTEST(t_uni_olt_stores);

/* ======================================================================== the seams + the private maps ===== */
static void t_uni_seams(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	u8 lan = 9, port = 9;
	env(&ctx, &mib);
	expect(omci_api_uni2lan(&ctx, 0x0101, &lan) == 0 && lan == 0 && omci_api_uni2lan(&ctx, 0x0100, &lan) == -1,
	       "uni2lan: low byte 1-based; 0 -> -1");
	expect(omci_api_lport2port(&ctx, 3, &port) == 0 && port == 3 && omci_api_lport2port(&ctx, 4, &port) == -3,
	       "uni2port: lan < cnt_lport (4) -> the map; else -3 (stock2 @0x433404)");
	/* no host installed: a 134 update writes nothing and does not crash (every hook "failed") */
	{
		struct me *m134 = NULL;
		omcid_uni_host_set(NULL);
		expect(tmpl_create(&ctx, &mib, 134, 0, NULL, 0, false, &m134) == OMCI_MR_OK && m134,
		       "no host: 134 create -> OK, nothing written");
		host_install(0);
	}
	expect(omcid_uni_map_explicit(OMCID_UNI_MAP_LCT, 0x0101, 0) == OMCI_API_SUCCESS &&
	       omcid_uni_map_explicit(OMCID_UNI_MAP_LCT, 0x0101, 1) == OMCI_API_ERROR, "private map: id already mapped -> error");
	/*@ the LCT port: _disabled only sets word-5 bit 27, the port stays up (stock2 @0x43f1e8) */
	{
		u8 d[17];
		pptp_tmpl(d);
		tmpl_create(&ctx, &mib, 11, 0x0101, d, 17, false, NULL);
		g_cap.n = 0;
		expect(omci_api_pptp_ethernet_uni_disabled(&ctx, 0x0101) == 0 && lp_row(0, LP_W5_B27) == 1 &&
		       g_lf.st[0].uni_port_en == 1 && g_cap.n == 3, "LCT UNI lock: word-5 bit 27 only, port stays up");
	}
	/* the dot1x action register check */
	expect(omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(&ctx, 0x0101, 1, 4, 0, 0, 0) == -1 &&
	       omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(&ctx, 0x0101, 1, 2, 0, 0, 0) == 0 && g_lf.auth.state == 0,
	       "dot1x: enabled + action 4 -> -1; action 2 -> state 0 (stock2 always sends 0)");
	expect(omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(&ctx, 0x0999, 0, 3, 0, 0, 0) == OMCI_API_NOT_FOUND, "dot1x: unmapped UNI");
	omcid_uni_refresh(&ctx, &mib);
	expect(mib_me_find(&mib, 11, 0x0101)->data[1] == 47, "omcid_uni_refresh: hook values into me.data (upload)");
}
OMCID_UTEST(t_uni_seams);

/*@ PPTP Ethernet UNI ARC wiring (stock2 update tail `li v0,24; and` @0x421d34 -> ME ARC := new, arc_interval_set
 * @0x421d4a): ARC 1 + interval 3 -> a 3-minute ARC timer; ARC 0 -> none */
static void t_uni_pptp_arc(void)
{
	struct mib mib;
	struct omci_ctx ctx;
	struct omci_msg r;
	struct me *me = NULL;
	u8 d[17], v[2];
	env(&ctx, &mib);
	pptp_tmpl(d);
	tmpl_create(&ctx, &mib, 11, 0x0101, d, sizeof d, false, &me);
	omcid_alarm_tick(&ctx, 5000);
	v[0] = 1; v[1] = 3;
	expect(set11(&ctx, &mib, 0x60, 0x0018, v, 2, &r) == OMCI_MR_OK && me && me->data[13] == 1 && me->data[14] == 3 &&
	       omcid_alarm_next_deadline() == 5000u + 180000u, "11 ARC 1 interval 3 -> ARC timer in 3 min (@0x421d4a)");
	v[0] = 0;
	expect(set11(&ctx, &mib, 0x61, 0x0018, v, 2, &r) == OMCI_MR_OK && omcid_alarm_next_deadline() == 0,
	       "11 ARC 0 -> no ARC timer");
	omcid_uni_host_set(NULL);
}
OMCID_UTEST(t_uni_pptp_arc);
