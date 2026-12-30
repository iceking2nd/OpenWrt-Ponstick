#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#define SATURN_EPON_VLAN_PORTS	8
#define SATURN_EPON_VLAN_ENTRIES	16
#define SATURN_EPON_VLAN_US_SLOT	1
#define SATURN_EPON_VLAN_DS_SLOT	32
#define SATURN_PORT_XFI1	6
#define ETH_P_8021Q		0x8100
#define VLAN_ETH_HLEN		18
#define VLAN_VID_MASK		0x0fff

struct saturn_epon_vlan_entry {
	u16 old_tpid;
	u16 old_vid;
	u16 new_tpid;
	u16 new_vid;
};

struct saturn_epon_vlan_cfg {
	u8 mode;
	u16 def_tpid;
	u16 def_vid;
	u8 count;
	struct saturn_epon_vlan_entry entries[SATURN_EPON_VLAN_ENTRIES];
};

struct ca_saturn_priv {
	u8 epon_vlan_port;
	struct saturn_epon_vlan_cfg epon_vlan[SATURN_EPON_VLAN_PORTS];
};

struct cls_rule {
	u8 slot;
	u16 match_vid;
	u8 dpid;
	u8 action; /* 0 forward, 1 pop */
	bool swap;
	u16 new_vid;
};

static struct cls_rule rules[64];
static int nrules;
static u8 cleared[64];
static int ncleared;
static int fail_at;
static int npop;

static void ca_saturn_cls_clear_entry(struct ca_saturn_priv *priv, u8 idx)
{
	(void)priv;
	if (ncleared < (int)sizeof(cleared))
		cleared[ncleared++] = idx;
}

static int ca_saturn_cls_prog_vlan(struct ca_saturn_priv *priv, u8 idx,
				    u16 match_vid, u8 dpid, bool set_gem,
				    u8 gem_idx, u8 cos, bool swap_vid,
				    u16 new_vid)
{
	(void)priv;
	(void)set_gem;
	(void)gem_idx;
	(void)cos;
	if (fail_at > 0 && nrules + 1 == fail_at)
		return -1;
	if (nrules < (int)(sizeof(rules) / sizeof(rules[0]))) {
		rules[nrules].slot = idx;
		rules[nrules].match_vid = match_vid;
		rules[nrules].dpid = dpid;
		rules[nrules].action = 0;
		rules[nrules].swap = swap_vid;
		rules[nrules].new_vid = new_vid;
	}
	nrules++;
	return 0;
}

static int ca_saturn_cls_prog_vlan_pop(struct ca_saturn_priv *priv, u8 idx,
					u16 vid, u8 dpid)
{
	(void)priv;
	if (fail_at > 0 && nrules + 1 == fail_at)
		return -1;
	npop++;
	if (nrules < (int)(sizeof(rules) / sizeof(rules[0]))) {
		rules[nrules].slot = idx;
		rules[nrules].match_vid = vid;
		rules[nrules].dpid = dpid;
		rules[nrules].action = 1;
		rules[nrules].swap = false;
		rules[nrules].new_vid = 0;
	}
	nrules++;
	return 0;
}

static void ca_saturn_epon_vlan_pvid_apply(struct ca_saturn_priv *priv)
{
	(void)priv;
}

#include "vlan.inc"

static void reset(void)
{
	memset(rules, 0, sizeof(rules));
	memset(cleared, 0, sizeof(cleared));
	nrules = 0;
	ncleared = 0;
	npop = 0;
	fail_at = 0;
}

static void check(bool cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "FAIL: %s\n", msg);
		exit(1);
	}
}

static bool has_rule(u8 slot, u16 vid, u8 dpid, u8 action, bool swap,
		     u16 new_vid)
{
	int i;

	for (i = 0; i < nrules; i++) {
		const struct cls_rule *r = &rules[i];

		if (r->slot == slot && r->match_vid == vid &&
		    r->dpid == dpid && r->action == action &&
		    r->swap == swap && r->new_vid == new_vid)
			return true;
	}
	return false;
}

int main(void)
{
	struct ca_saturn_priv priv;
	struct saturn_epon_vlan_cfg *cfg;

	/* Trunk: default VLAN gets PVID/pop, each trunk VLAN gets hardware
	 * match-and-forward rules in both directions with tags preserved.
	 */
	memset(&priv, 0, sizeof(priv));
	cfg = &priv.epon_vlan[0];
	cfg->mode = 4;
	cfg->def_tpid = 0x8100;
	cfg->def_vid = 100;
	cfg->count = 2;
	cfg->entries[0] = (struct saturn_epon_vlan_entry){
		.old_tpid = 0x8100, .old_vid = 100,
		.new_tpid = 0x8100, .new_vid = 100,
	};
	cfg->entries[1] = (struct saturn_epon_vlan_entry){
		.old_tpid = 0x8100, .old_vid = 200,
		.new_tpid = 0x8100, .new_vid = 200,
	};
	reset();
	check(ca_saturn_epon_vlan_program(&priv, 1) == 0, "trunk program");
	check(npop == 1, "trunk default pop programmed");
	check(has_rule(32, 100, SATURN_PORT_XFI1, 1, false, 0),
	      "trunk default pop rule");
	check(has_rule(1, 100, 0x20, 0, false, 100),
	      "trunk VLAN 100 uplink rule");
	check(has_rule(33, 100, SATURN_PORT_XFI1, 0, false, 100),
	      "trunk VLAN 100 downlink rule");
	check(has_rule(2, 200, 0x20, 0, false, 200),
	      "trunk VLAN 200 uplink rule");
	check(has_rule(34, 200, SATURN_PORT_XFI1, 0, false, 200),
	      "trunk VLAN 200 downlink rule");
	check(cleared[ncleared - 1] ==
	      SATURN_EPON_VLAN_DS_SLOT + SATURN_EPON_VLAN_ENTRIES,
	      "trunk clears reserved DS slot");
	check(priv.epon_vlan_port == 1,
	      "program records applied port for bridge replay");

	/* Trunk without a default VLAN still programs all trunk entries. */
	memset(&priv, 0, sizeof(priv));
	cfg = &priv.epon_vlan[0];
	cfg->mode = 4;
	cfg->count = 1;
	cfg->entries[0] = (struct saturn_epon_vlan_entry){
		.old_vid = 300, .new_vid = 300,
	};
	reset();
	check(ca_saturn_epon_vlan_program(&priv, 1) == 0,
	      "trunk no default program");
	check(npop == 0, "trunk no default pop");
	check(has_rule(1, 300, 0x20, 0, false, 300) &&
	      has_rule(33, 300, SATURN_PORT_XFI1, 0, false, 300),
	      "trunk entries programmed without default");

	/* Translate still swaps VLAN IDs and leaves DS slot 32 for pop. */
	memset(&priv, 0, sizeof(priv));
	cfg = &priv.epon_vlan[0];
	cfg->mode = 2;
	cfg->count = 1;
	cfg->entries[0] = (struct saturn_epon_vlan_entry){
		.old_vid = 100, .new_vid = 200,
	};
	reset();
	check(ca_saturn_epon_vlan_program(&priv, 1) == 0,
	      "translate program");
	check(has_rule(1, 100, 0x20, 0, true, 200) &&
	      has_rule(33, 200, SATURN_PORT_XFI1, 0, true, 100),
	      "translate swap rules");

	/* Tag mode programs only the default VLAN pop rule. */
	memset(&priv, 0, sizeof(priv));
	cfg = &priv.epon_vlan[0];
	cfg->mode = 1;
	cfg->def_vid = 400;
	reset();
	check(ca_saturn_epon_vlan_program(&priv, 1) == 0, "tag program");
	check(nrules == 1 && npop == 1 &&
	      has_rule(32, 400, SATURN_PORT_XFI1, 1, false, 0),
	      "tag only pop rule");

	/* The L2FE PVID stage inserts the PVID tag into untagged Port 6
	 * ingress frames, including frames trapped to CPU0; the RX path must
	 * strip exactly those PVID-tagged frames before the Linux stack sees
	 * them (no VLAN subinterface exists for the PVID).
	 */
	{
		u8 frame[] = {
			0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
			0x48, 0xa9, 0x8a, 0x34, 0x54, 0x6f,
			0x81, 0x00, 0x0f, 0xfc, 0x08, 0x06,
			0x00, 0x01,
		};

		check(!ca_saturn_epon_pvid_tagged(frame, sizeof(frame), 0),
		      "no PVID configured never strips");
		check(ca_saturn_epon_pvid_tagged(frame, sizeof(frame), 4092),
		      "matching PVID tag detected");
		check(!ca_saturn_epon_pvid_tagged(frame, sizeof(frame), 100),
		      "other VID not stripped");
		frame[14] = 0x2f; /* PCP=2, VID unchanged */
		check(ca_saturn_epon_pvid_tagged(frame, sizeof(frame), 4092),
		      "priority bits ignored when matching PVID");
		frame[14] = 0x0f;
		frame[12] = 0x88;
		frame[13] = 0xa8;
		check(!ca_saturn_epon_pvid_tagged(frame, sizeof(frame), 4092),
		      "non 802.1Q TPID not stripped");
		frame[12] = 0x81;
		frame[13] = 0x00;
		check(!ca_saturn_epon_pvid_tagged(frame, 17, 4092),
		      "short tagged frame not stripped");
	}

	puts("Saturn EPON VLAN hardware programming checks passed");
	return 0;
}
