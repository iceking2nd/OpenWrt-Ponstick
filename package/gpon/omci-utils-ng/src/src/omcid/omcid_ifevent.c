/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_ifevent.c - the ubus "network.interface" listener's PURE half (TASKS #375, the external interfaces): stock2's
 * handling of one netifd interface event (its two strings, delivered by libubus — sysglue/ubus_glue.c), and what such an
 * event does to ME 134.
 *
 * WHY: stock2's omcid (DATA, decoded 2026-10-14, omcid_cli.h has the chain with its addresses) re-reads ME 134 (IP host
 * config data) attributes 9..15 — the CURRENT address / mask / gateway / DNS / domain / host name — when netifd reports
 * `ifup` of "host" (instance 0) or "lan" (instance 1) — ours: of the OLT's dynamic interface OMCID_NET_IPHOST (THE IP host,
 * omcid_me_uni.c: OMCID-FIX(ip host via netifd), OMCID-FIX(one ip host)) — and the OLT chose DHCP (attribute 1 bit 0), and announces each that
 * changed to the OLT with an AVC (all seven carry 'A': src/omcid/me_desc/omcid751_me.json). Without the listener the OLT
 * learns the ONU's DHCP address only by polling ME 134 — the management (TR-069) IP an OLT looks for (#604).
 *
 * THE BASELINE. stock2 compares the live value with the ME's STORED attribute (me_attr_update @0x40b44c: me_attr_get,
 * then me_data_write of an image = me->data + that one value). stock2's getters fill a copy and leave me->data alone, so
 * the stored attributes 9..15 are what the last such write stored (or the ME's init: zeros — iph_init — plus uci
 * network.<if>.host_name for 15, unset in the shipped config). OUR UNI group refreshes me->data on every read
 * (iph_refresh), so the comparison runs against a SHADOW of stock2's stored values — ONE, THE IP host's (the only instance an
 * ifup reaches; stock2 kept one per instance 0 / 1): zero after a MIB build or reset (the group reset hook below) or when THE IP
 * host is another instance than the shadow's, set by each update here and by a `meads` on it (omcid_ifevent_stored).
 * OMCID-FIX(ifevent host name baseline): a uci host_name configured before the MIB build is NOT in the shadow (stock2
 * would announce the first ifup's 25 zero bytes once); the shipped config sets none.
 */
#include "omcid_cli.h"
#include "omcid_uni.h"     /* omcid_iphost_link_up, OMCID_NET_IPHOST */
#include "omcid_alarm.h"   /* omcid_avc_send, omcid_class_avc_mask */
#include "omcid_misc.h"    /* omcid_bridge_iphost_follow */
#include "str/str.h"
#include <string.h>
#if defined(__mips__)
#include "gpon/pon_hal.h"
#endif

/* ============================================================================================ the event's fields */
/*@ (2026-10-14) The ubus wire codec that lived here is gone: the daemon receives the event through libubus
 * (sysglue/ubus_glue.c: ubus_register_event_handler + blobmsg_parse over stock2's policy {interface: STRING, action:
 * STRING} @0x490cd0 — a field of another type, or a string without its NUL, is dropped by libubox's blobmsg_parse) and hands
 * the two strings here. What stays PURE (host-tested): stock2's own handling of them. */
bool omcid_ubus_iface_event(const char *type, const char *iface, const char *action, char *ifname, u32 ifcap, bool *up)
{
	if (!type || !str_eq(type, "network.interface"))   /*@ strcmp(type, …) @0x446c02 */
		return false;
	if (!iface || !action || !ifcap)
		return false;                                    /*@ `!tb[0] || !tb[1]` -> nothing queued (@0x446c38) */
	/*@ the queue node keeps strncpy(name, iface, 16) (@0x446c84): a longer name is cut there */
	{
		u32 n = 0;
		while (n < 16u && n + 1u < ifcap && iface[n])
			ifname[n] = iface[n], n++;
		ifname[n] = 0;
	}
	*up = str_eq(action, "ifup");
	return true;
}

/* ============================================================================== the event's effect on ME 134 */
#define IF_FIRST 9u
#define IF_LAST  15u
static struct {
	bool valid;
	u16 inst;                            /* the instance the values are THE IP host's of */
	u8 v[IF_LAST - IF_FIRST + 1][25];
} g_shadow;

static void shadow_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(&g_shadow, 0, sizeof g_shadow);
}

/* a class-less registration: only the reset hook (MIB build with ctx NULL, every MIB reset) */
static const struct omcid_group ifevent_group = { "ifevent", NULL, 0, NULL, 0, shadow_reset };
OMCID_GROUP(ifevent_group);

static const struct me_attr *attr_of(const struct me *me, u8 n)
{
	for (u8 i = 0; me->cls && i < me->cls->nattr; i++)
		if (me->cls->attrs[i].number == n)
			return &me->cls->attrs[i];
	return NULL;
}

static u8 *shadow_of(struct mib *mib, const struct me *me, u8 n)
{
	if (!me || me != omcid_iphost_me(mib) || n < IF_FIRST || n > IF_LAST)
		return NULL;                                     /* THE IP host's alone (omcid_me_uni.c) */
	if (!g_shadow.valid || g_shadow.inst != me->instance) {
		memset(g_shadow.v, 0, sizeof g_shadow.v);       /* the init image (see the file head) */
		g_shadow.valid = true;
		g_shadow.inst = me->instance;
	}
	return g_shadow.v[n - IF_FIRST];
}

void omcid_ifevent_stored(struct mib *mib, const struct me *me, const u8 *image)
{
	if (me != omcid_iphost_me(mib))
		return;
	for (u8 n = IF_FIRST; n <= IF_LAST; n++) {
		const struct me_attr *a = attr_of(me, n);
		u8 *s = shadow_of(mib, me, n);
		if (a && s && a->size <= 25u && a->offset + a->size <= OMCID_ME_DATA_MAX)
			memcpy(s, image + a->offset, a->size);
	}
}

/*@ me_attr_update @0x40b44c for one attribute: the live value, then me_data_write(image, the attribute, suppress 0):
 * changed? -> validate (-7) -> update (its failure, here -1) -> store -> AVC (the class's AVC mask) */
static int attr_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 n)
{
	static u8 image[OMCID_ME_DATA_MAX];
	const struct me_attr *a = attr_of(me, n);
	u8 live[25], *s = shadow_of(mib, me, n);
	u16 bit = (u16)(0x8000u >> (n - 1u)), exec = 0;
	if (!a || !s || a->size > sizeof live)
		return -7;
	if (omcid_me_attr_get(ctx, mib, me, n, live, a->size) != 0)
		return -7;
	if (memcmp(live, s, a->size) == 0)
		return 0;                                        /*@ is_data_updated: unchanged -> nothing (@0x40b04c) */
	memcpy(image, me->data, OMCID_ME_DATA_MAX);
	memcpy(image + a->offset, live, a->size);
	(void)omcid_me_validate(ctx, mib, me, image, &exec);
	if (exec & bit)
		return -7;
	if (omcid_me_update(ctx, mib, me, image, bit) != OMCI_MR_OK)
		return -1;
	memcpy(s, live, a->size);
	if (omcid_class_avc_mask(me->class_id) & bit)
		(void)omcid_avc_send(ctx, me, n);
	return 0;
}

int omcid_ifevent(struct omci_ctx *ctx, struct mib *mib, const char *ifname, bool up)
{
	struct me *me;
	u8 opt = 0;
	if (!up)
		return 0;                                        /*@ @0x40874e: only up */
	/*@ OMCID-FIX(ip host via netifd): the OLT's addressing is netifd's dynamic interface OMCID_NET_IPHOST, so ITS ifup is the
	 * one that carries a DHCP lease (stock2 ran the DHCP on "host" itself) and refreshes THE IP host too. The ifup of "host"
	 * (stock2's key, kept: the device's addresses are read again) is also its carrier back after an O5 loss, when netifd has
	 * removed the dynamic interfaces: it hands them over again first. "lan" (stock2's instance 1) is no interface of ours. */
	if (str_eq(ifname, "host"))
		omcid_iphost_link_up(mib);
	else if (!str_eq(ifname, OMCID_NET_IPHOST)
#if defined(__mips__)
		 && !(pon_hal_is_active() && (str_eq(ifname, "mgmt") || str_eq(ifname, PON_HAL_MGMT_IFNAME)))
#endif
	)
		return -16;                                      /* 0x40a5b8 -> 0xffff -> -16 */
	/*@ OMCID-FIX(one ip host): the instance is THE IP host (omcid_me_uni.c), stock2's the interface's number; none -> as absent */
	me = omcid_iphost_me(mib);
	if (!me)
		return -11;
	if (omcid_me_attr_get(ctx, mib, me, 1, &opt, 1) != 0)
		return -7;
	if (!(opt & 1u))
		return 0;                                        /* DHCP off: the static attributes are the OLT's */
	for (u8 n = IF_FIRST; n <= IF_LAST; n++) {
		int rc = attr_update(ctx, mib, me, n);
		if (rc)
			return rc;                                   /*@ `bnez v0` after each (@0x4087d2..0x408856) */
	}
	return 0;
}

/*@ OMCID-FIX(host mac follows the netdev) (N5): netifd's `ifup` of interface host — the moment a changed host MAC is on the netdev
 * (omcid_cli.h) — makes the IP host's MAC filter follow it. Only `host`: the interface whose device is the netdev ME 134 reads
 * (iph_ifname); the OLT's dynamic omci_host rides on it (@host) and is handed over again by the arm above. */
int omcid_ifevent_follow(struct omci_ctx *ctx, struct mib *mib, const char *ifname, bool up)
{
	if (!up || !str_eq(ifname, "host"))
		return 0;
	return omcid_bridge_iphost_follow(ctx, mib);
}
