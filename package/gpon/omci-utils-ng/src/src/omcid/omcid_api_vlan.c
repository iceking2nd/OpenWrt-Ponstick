/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_api_vlan.c — the VLAN group's omci_api layer (PURE tier, host + mips) — TASKS #375.
 *
 * Every driver access goes through omci_api_issue (-> ctx->dev_issue: the daemon's dev_ctl on /dev/onu0, the test's capture
 * shim). D6: every body below was re-derived from STOCK2's shipped omcid (md5 5a40144b, MIPS16e, base 0x400000;
 * port_scoping/scripts/mips16_dis.py), the stock2 VA cited at each function, and compared with the 4.5.0 source
 * (external_repos/MrLenin_8311-lantiq-firmware/omcid/gpon_omci_api-4.5.0/src/me/omci_api_extended_vlan_config_data.c,
 * _extended_vlan_table.c, _vlan_tagging_filter_data.c, _vlan_tagging_operation_config_data.c). Each function says
 * CONFIRMED (stock2 == 4.5.0), CORRECTED (stock2 differs — stock2 followed) or carries an OMCID-FIX (a stock2 defect not
 * copied). The 7.5.1 ext-VLAN layer is NOT 4.5.0's: 4.5.0 programs rules through tag_oper_table_entry_add_dir +
 * omci_api_rule_us/ds_map, 7.5.1 through filter2action (two data tables) + action_add (one packed 42-byte action).
 *
 * Endianness (as group 2): every driver struct is modelled as native u32 words holding the big-endian bitfield VALUE, so
 * the bytes on MIPS are the driver's and a host test reading the words back natively sees the same values.
 */
#include "omcid_vlan.h"
#include "omcid_overlay.h"   /* omcid_ev_lan_held's declaration */ /*@ TASKS #672 */
#include "omcid_equip.h"   /* the OMCC store */
#include "omcid_olt.h"     /* the OLT-G row (stock2's ctx+2 vendor) */ /*@ W1344 */
#include "omcid_mcast.h"   /* map 22 (multicast GEM IWTP -> CTP) + omci_api_ext_vlan_idx_release's prototype */
#include "omcid_qos.h"     /* map 19 (QOS_MAP_GEMCTP) */
#include "omcid_uni.h"     /* maps 30 / 31 (VEIP / xDSL -> LAN), the UNI group's */
#include "base/base.h"
#include <string.h>

/* ======================================================================================== the driver buffers == */
struct gpe_ext_vlan_buf {          /* 1044 B: the GET union; SET reads its first 1042 (DATA: DWARF gpe_ext_vlan) */
	u32 index;
	u32 max_vlans;
	u32 evt[2];                    /* extended_vlan_tbl: w0 = output_tpid << 16 | input_tpid; w1 = valid b31 | ptr b29..16 | dscp b2..0 */
	u32 rule[OMCID_EXT_VLAN_RULES][2];
	u32 treat[OMCID_EXT_VLAN_RULES][2];
	u16 num_valid_rules;
	u16 pad;
};
_Static_assert(sizeof(struct gpe_ext_vlan_buf) == OMCID_EXT_VLAN_BUF, "gpe_ext_vlan GET union is 1044 B");
_Static_assert(__builtin_offsetof(struct gpe_ext_vlan_buf, num_valid_rules) == EV_OFF_NUM_VALID, "num_valid_rules @0x410");

struct gpe_tagging_filter_create {  /* 280 B (DATA: GE size_in 280; stock2 0x442a2a-0x442a88; our driver in[0..69]) */
	u32 index;                      /* the out word: the new filter index */
	u32 count;
	u32 tci[64];
	u32 tci_mask;                   /* +0x108 */
	u32 pass_on_match;              /* +0x10c -> header bit 19 pass_on_match_enable (DWARF gpe_tagging_filter_table) */
	u32 tagged_drop;                /* +0x110 -> bit 18 tagged_drop_enable */
	u32 tagged_pass;                /* +0x114 -> bit 17 tagged_pass_enable */
};
_Static_assert(sizeof(struct gpe_tagging_filter_create) == 280, "tagging filter create is 280 B");

/*@ ===================================================================== the group's own id<->index maps ========
 * DATA (stock2 mapper ids at the call sites): 39 ext-VLAN US index (@0x439002), 40 DS (@0x439010), 41 ext-VLAN key -> LAN
 * port (@0x438de6), 32 = 0x20 tagging filter (@0x4429b0). File-static (the README's group-private state), emptied by the
 * group's reset. The maps other groups own are reached through omci_map_index_get (group 2's): 1 bridge port, 16 p-mapper,
 * 27 PPTP Ethernet UNI, 42 GEM IWTP -> gpix. */
/*@ W874: the VLAN group's maps are explicit (both keys free — vmap_explicit), so a map holds at most one pair per index; the
 * indices are the driver's: ext-VLAN entries 0..127 (types 39 / 40: OMCID_EXT_VLAN_ENTRIES, ext_vlan_free_idx_get's scan),
 * tagging filters 0..127 (type 32: the oracle's gpe_vlan_tagging_filter_create searches 0x80 entries, `addiu $20,$zero,0x80`
 * @0x39c34), LAN ports (type 41). So 128 is never reached before the index space ends — the cap equals stock2's real bound
 * (its mapper mallocs per pair, with no count limit). */
#define VMAP_CAP 128u
_Static_assert(VMAP_CAP >= OMCID_EXT_VLAN_ENTRIES, "a VLAN map holds every ext-VLAN entry the driver has");
struct vmap { u32 n; u32 id[VMAP_CAP]; u32 idx[VMAP_CAP]; };
enum { VM_EV_US, VM_EV_DS, VM_EV_LAN, VM_TFILTER, VM_NUM };
static struct vmap vmaps[VM_NUM];
/*@ OMCID-FIX(extvlan dscp ref): the DSCP profile each ext-VLAN entry holds, + 1 (0 = none) — see ev_dscp_take */
static u8 ev_dscp_held[OMCID_EXT_VLAN_ENTRIES];
/*@ stock 0x408bf8 on stock2's ctx+2 OLT vendor cache = the OLT's identity as the engine knows it (W1344, W1334 part M23:
 * omcid_olt_named, the one owner — the row where the class in force takes the OLT's write, else the note of its request) */
bool omci_olt_vendor_is(struct omci_ctx *ctx, const char *four)
{
	struct omcid_olt_id id;
	omcid_olt_named(ctx ? ctx->mib : NULL, &id, NULL);   /* persona-mutant:olt_g_vendor_row */
	return memcmp(id.vendor, four, 4) == 0;
}

/* the ext-VLAN key whose table each LAN port's row names, 0 = none. A LAN port row holds ONE table per direction, so the last
 * one written is the one its frames meet — a table on a UNI's bridge port writes the row and never takes the map's slot */
#define EV_LANS 8u
static u32 ev_lan_run[EV_LANS];
/* ... and each GEM port's (both its rows, upstream and downstream) */
#define EV_GEMS 256u
static u32 ev_gem_run[EV_GEMS];

void omci_vlan_api_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(vmaps, 0, sizeof vmaps);
	memset(ev_lan_run, 0, sizeof ev_lan_run);
	memset(ev_gem_run, 0, sizeof ev_gem_run);
	memset(ev_dscp_held, 0, sizeof ev_dscp_held);
}

static int vmap_get(u32 m, u32 id, u32 *idx)
{
	for (u32 i = 0; i < vmaps[m].n; i++)
		if (vmaps[m].id[i] == id) {
			*idx = vmaps[m].idx[i];
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_NOT_FOUND;
}

static int vmap_explicit(u32 m, u32 id, u32 idx)   /* 4.5.0 explicit_map: both keys free */
{
	struct vmap *v = &vmaps[m];
	for (u32 i = 0; i < v->n; i++)
		if (v->id[i] == id || v->idx[i] == idx)
			return OMCI_API_ERROR;
	if (v->n >= VMAP_CAP)
		return OMCI_API_ERROR;
	v->id[v->n] = id;
	v->idx[v->n] = idx;
	v->n++;
	return OMCI_API_SUCCESS;
}

static int vmap_remove(u32 m, u32 id)
{
	struct vmap *v = &vmaps[m];
	for (u32 i = 0; i < v->n; i++)
		if (v->id[i] == id) {
			v->n--;
			v->id[i] = v->id[v->n];
			v->idx[i] = v->idx[v->n];
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_NOT_FOUND;
}

/*@ TASKS #672 (W973, omcid_overlay.h): does an ext-VLAN key hold LAN port `lan`'s ext-VLAN slot (map VM_EV_LAN: one key per LAN,
 * vmap_explicit refuses a second)? A refused ME 78 Create leaves its key there (its update maps the LAN before it fails, and the
 * failed init's shutdown finds no entry to release — stock2's order, Micallan 10-28): the placement must not try a ME 171 there */
bool omcid_ev_lan_held(u32 lan, u32 *key)
{
	for (u32 i = 0; i < vmaps[VM_EV_LAN].n; i++)
		if (vmaps[VM_EV_LAN].idx[i] == lan) {
			if (key)
				*key = vmaps[VM_EV_LAN].id[i];
			return true;
		}
	return false;
}

u32 omcid_ev_lan_runs(u32 lan) { return lan < EV_LANS ? ev_lan_run[lan] : 0u; }

static int ev_lan_write(struct omci_ctx *ctx, u32 key, u32 lan, u8 ds_en, u8 ds_idx, u8 us_en, u8 us_idx, u8 inc)
{
	int rc = omci_api_lan_port_ext_vlan_set(ctx, lan, ds_en, ds_idx, us_en, us_idx, inc);
	if (rc == 0 && lan < EV_LANS)
		ev_lan_run[lan] = key;
	return rc;
}

static int ev_gem_write(struct omci_ctx *ctx, u32 key, u32 gpix, u8 us_en, u8 us_idx, u8 inc, u8 ds_en, u8 ds_idx)
{
	int rc = omci_api_us_gem_ext_vlan_set(ctx, gpix, us_en, us_idx, inc);
	if (rc == 0)
		rc = omci_api_ds_gem_ext_vlan_set(ctx, gpix, ds_en, ds_idx);
	if (rc == 0 && gpix < EV_GEMS)
		ev_gem_run[gpix] = key;
	return rc;
}

/* the GEM ports whose rows name `key`'s table name none, but the n in keep[] */
static int ev_gems_leave(struct omci_ctx *ctx, u32 key, const u32 *keep, u32 n)
{
	for (u32 g = 0; g < EV_GEMS; g++) {
		bool stays = ev_gem_run[g] != key;
		int rc;
		for (u32 i = 0; i < n && !stays; i++)
			stays = (keep[i] & 0xffffu) == g;
		if (!stays && (rc = ev_gem_write(ctx, 0, g, 0, 0, 0, 0, 0)) != 0)
			return rc;
	}
	return 0;
}

static int foreign_map_get(u32 stock_type, u32 id, u32 *idx)
{
	if (stock_type == 30u)
		return omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, id, idx);
	if (stock_type == 31u)
		return omcid_uni_map_index_get(OMCID_UNI_MAP_XDSL, id, idx);
	return OMCI_API_NOT_FOUND;
}

/* ============================================================================================= ext-VLAN core == */
static int ev_get(struct omci_ctx *ctx, u32 idx, struct gpe_ext_vlan_buf *b)
{
	memset(b, 0, sizeof *b);
	b->index = idx;
	return omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_GET, b, (u32)sizeof *b);
}

static int ev_set(struct omci_ctx *ctx, struct gpe_ext_vlan_buf *b)
{
	return omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_SET, b, (u32)sizeof *b);   /* stock hands 1044 (size word 0x414) */
}

/*@ CONFIRMED (stock2 ext_vlan_free_idx_get @0x439e90; 4.5.0 l.22-45): the first of 128 entries whose valid bit is clear
 * (w1 bit 31 = byte +12 bit 7, @0x439ebe); an ioctl error returned; none free -> -2. */
static int ev_free_idx(struct omci_ctx *ctx, u32 *idx)
{
	struct gpe_ext_vlan_buf b;
	for (u32 i = 0; i < OMCID_EXT_VLAN_ENTRIES; i++) {
		int rc = ev_get(ctx, i, &b);
		if (rc != 0)
			return rc;
		if (!(b.evt[1] >> 31)) {
			*idx = i;
			return OMCI_API_SUCCESS;
		}
	}
	return OMCI_API_NOT_FOUND;
}

/*@ CONFIRMED (stock2 ext_vlan_create @0x439ee4; 4.5.0 l.47-83, GET + modify, not memset): valid already -> -1; idx * 64 >
 * 960 -> -1 ("no more free rules entries"); valid = 1, max_vlans = 64, rule pointer = idx * 64 (14 bits), SET. */
static int ev_create(struct omci_ctx *ctx, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	if (b.evt[1] >> 31)
		return OMCI_API_ERROR;
	if (idx * 64u >= 961u)
		return OMCI_API_ERROR;
	b.evt[1] |= 0x80000000u;
	b.max_vlans = OMCID_EXT_VLAN_RULES;
	b.evt[1] = (b.evt[1] & ~(0x3fffu << 16)) | (((idx << 6) & 0x3fffu) << 16);
	return ev_set(ctx, &b);
}

/*@ stock2 ext_vlan_idx_get @0x43a0e4 — CORRECTED vs 4.5.0 (l.154-214): no multicast N+1 entry (7.5.1 has no mc_support
 * argument). Map 39 (US) / 40 (DS) hit -> 0; else the first free entry, mapped, created. */
int omci_api_ext_vlan_idx_get(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx)
{
	u32 m = ds ? VM_EV_DS : VM_EV_US;
	int rc;
	if (vmap_get(m, key, idx) == OMCI_API_SUCCESS)
		return OMCI_API_SUCCESS;
	rc = ev_free_idx(ctx, idx);
	if (rc != 0)
		return rc;
	rc = vmap_explicit(m, key, *idx);
	if (rc != 0)
		return rc;
	return ev_create(ctx, *idx);
}

/*@ the multicast group's ext-VLAN release (stock2 omci_api_mcast_ext_vlan_clear @0x43e200: index_get on map 39 / 40 then
 * id_remove — the delete itself is the caller's): the entry of (key, direction) unmapped, its index in *idx; a miss ->
 * OMCI_API_NOT_FOUND with nothing changed. The maps are this file's (VM_EV_US / VM_EV_DS). */
int omci_api_ext_vlan_idx_release(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx)
{
	u32 m = ds ? VM_EV_DS : VM_EV_US;
	(void)ctx;
	if (vmap_get(m, key, idx) != OMCI_API_SUCCESS)
		return OMCI_API_NOT_FOUND;
	return vmap_remove(m, key);
}

/*@ ... and its read-only look-up (TASKS #842, ours: the multicast group's read-back judge, omci_api_mcast_ext_vlan_check): the
 * entry mapped for (key, direction) into *idx, nothing created or changed; a miss -> OMCI_API_NOT_FOUND */
int omci_api_ext_vlan_idx_lookup(u32 key, u8 ds, u32 *idx)
{
	return vmap_get(ds ? VM_EV_DS : VM_EV_US, key, idx);
}

/*@ ======================================================================================= the DSCP profiles ==
 * The same three stock functions group 2 keeps file-static in omcid_api_bridge.c, on the same shared state (ctx->api.dscp /
 * pcp): CONFIRMED (stock2 dscp_profile_create @0x4330a0, _delete @0x4331a0, omci_api_dscp_profile_add @0x446af4). */
u8 omci_api_dscp_profile_create(struct omci_ctx *ctx, const u8 map[24])
{
	u8 free_idx = 255;
	for (u32 i = 0; i < OMCID_DSCP_PROFILES; i++) {
		struct omci_dscp_profile *p = &ctx->api.dscp[i];
		if (p->ref == 0) {
			if (free_idx == 255)
				free_idx = (u8)i;
		} else if (memcmp(map, p->map, 24) == 0) {
			p->ref++;
			return (u8)i;
		}
	}
	if (free_idx == 255)
		return 255;
	ctx->api.dscp[free_idx].ref = 1;
	memcpy(ctx->api.dscp[free_idx].map, map, 24);
	for (u32 g = 0; g < 64; g++) {
		u32 bit = g * 3u;
		u8 v = 0;
		for (u32 k = 0; k < 3; k++, bit++)
			if (map[bit / 8u] & (0x80u >> (bit % 8u)))
				v |= (u8)(4u >> k);
		ctx->api.pcp[free_idx][g] = v;
	}
	return free_idx;
}

void omci_api_dscp_profile_delete(struct omci_ctx *ctx, u8 profile)
{
	if (profile < OMCID_DSCP_PROFILES && ctx->api.dscp[profile].ref)
		ctx->api.dscp[profile].ref--;
}

int omci_api_dscp_profile_add(struct omci_ctx *ctx, u8 profile)
{
	struct gpe_table_entry e;
	if (profile >= OMCID_DSCP_PROFILES)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < 64; i++) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DSCP_DECODING, ((u32)profile << 6) | i,
					OMCID_GPE_SZ_DSCP_DECODING, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, DSCP_PCP, ctx->api.pcp[profile][i]);
		gte_set(&e, DSCP_COLOR, 0);
		gte_set(&e, DSCP_DE, 0);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DSCP_DECODING, &e);
	}
	return OMCI_API_SUCCESS;
}

/*@ OMCID-FIX(extvlan dscp ref) — a stock2 defect NOT copied (the ext-VLAN twin of group 2's OMCID-FIX(dscp profile ref)):
 *   stock2 omci_api_ext_vlan_cfg_data_update @0x438bf2 takes a NEW profile reference (dscp_profile_create, refcount + 1)
 *   for EACH direction on EVERY call — every Create and every Set of a non-table ME 171 attribute — and never releases the
 *   one the entry held; ext_vlan_delete @0x439ffa releases one, chosen by the dscp_table_pointer read back from the
 *   hardware, also for an entry that never took one (ME 78's entries carry pointer 0 -> profile 0 loses a reference it
 *   was never given). 8 profiles are shared with ME 130's mappers: four ME 171 Sets pin them all, after which every new map
 *   gets 255 (no table write, pointer unchanged — someone else's profile), and an ME 78 delete can free profile 0 under a
 *   live user, whose map the next create then overwrites.
 *   Ours records the profile each ext-VLAN entry holds: an update takes the new reference FIRST, then releases the old one
 *   (an unchanged map keeps its index: the same writes); 255 keeps the held one (the hardware pointer is unchanged too);
 *   delete releases only what is held. The ioctl stream is identical to stock's. A DEVIATIONS §G row is due when our omcid
 *   ships. */
static void ev_dscp_take(struct omci_ctx *ctx, u32 idx, u8 profile)
{
	u8 old;
	if (idx >= OMCID_EXT_VLAN_ENTRIES || profile >= OMCID_DSCP_PROFILES)
		return;
	old = ev_dscp_held[idx];
	ev_dscp_held[idx] = (u8)(profile + 1u);
	if (old)
		omci_api_dscp_profile_delete(ctx, (u8)(old - 1u));
}

/*@ stock2 ext_vlan_delete @0x439fc4 — CONFIRMED vs 4.5.0 (l.85-121: GET, the DSCP profile released, memset, index + the
 * kept rule pointer + max_vlans 64, SET) except OMCID-FIX(extvlan dscp ref): the held reference is released, not the one
 * the read-back pointer names. */
int omci_api_ext_vlan_delete(struct omci_ctx *ctx, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	u32 ptr;
	int rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	if (idx < OMCID_EXT_VLAN_ENTRIES && ev_dscp_held[idx]) {   /*@ OMCID-FIX(extvlan dscp ref) */
		omci_api_dscp_profile_delete(ctx, (u8)(ev_dscp_held[idx] - 1u));
		ev_dscp_held[idx] = 0;
	}
	ptr = (b.evt[1] >> 16) & 0x3fffu;
	memset(&b, 0, sizeof b);
	b.index = idx;
	b.evt[1] = ptr << 16;
	b.max_vlans = OMCID_EXT_VLAN_RULES;
	return ev_set(ctx, &b);
}

/*@ OMCID-FIX(tpid unset) (W1439 part TP, TASKS #820): the tag type a TPID nobody set goes to the packet engine as. G.988 9.3.13
 * attributes 3 / 4 (input / output TPID) are not set by create: a new ME 171 holds 0, and an OLT that never Sets them leaves 0
 * (the household line under another ONT identity, 2026-12-01: rules written, 3 / 4 never Set, no DHCP lease). The engine uses
 * output_tpid as the TAG TYPE a treatment writes whose TPID code takes it (codes 2 / 3 / 6 / 7; the lab's downstream row of the
 * OLT's VID 12 -> VID 12 carries code 6, treatment word 0x000c00c9). DATA, the bench spare (W966 lab, runs tp_base_hw / tp_tpid0_hw, the household OLT's
 * provisioning with that one Set left out): with the table's TPIDs 0x8100 / 0x8100 a downstream VID-12 frame reached the
 * router's port tagged 0x8100; with 0 / 0 the same frame arrived with TPID 0x0000. stock2 hands the stored 0 on
 * (ext_vlan_modify @0x43a058; the parser's fourth TPID @0x438cb6-0x438cf2), so the vendor's firmware has the same defect on
 * such an OLT. Ours: a TPID of 0 reaches the hardware as 0x8100 — the ext-VLAN table's input / output TPID in both directions
 * and the parser's fourth slot (omci_api_ext_vlan_cfg_data_update: every ME 171, the overlay's copies included), and the
 * entries the ME 78 merge opens (omci_api_ext_vlan_rules_open). The MIB keeps what was stored: the OLT reads back its own 0. */
static u16 ev_tpid(u16 tpid)
{
	return tpid ? tpid : 0x8100u;
}

/*@ CONFIRMED (stock2 ext_vlan_modify @0x43a058; 4.5.0 l.123-152): GET, input/output TPID, the DSCP pointer unless 255, SET */
static int ev_modify(struct omci_ctx *ctx, u32 idx, u16 in_tpid, u16 out_tpid, u8 dscp)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	b.evt[0] = (u32)out_tpid << 16 | in_tpid;
	if (dscp != 255)
		b.evt[1] = (b.evt[1] & ~7u) | (dscp & 7u);
	return ev_set(ctx, &b);
}

/*@ CONFIRMED (stock2 ext_vlan_rule_clear @0x438aa0; 4.5.0 l.324-353): num_valid_rules 0 when it was not */
int omci_api_ext_vlan_rule_clear(struct omci_ctx *ctx, u8 ds, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	int rc;
	(void)ds;   /* only printed */
	rc = ev_get(ctx, idx, &b);
	if (rc != 0 || b.num_valid_rules == 0)
		return rc;
	b.num_valid_rules = 0;
	return ev_set(ctx, &b);
}

/*@ CONFIRMED (stock2 rule_delete @0x43ab10; 4.5.0 l.280-322): the entry of (key, dir); rule >= num -> 0; num >= 64 -> -1;
 * the rules above shift down one; num - 1; SET. */
int omci_api_ext_vlan_rule_delete(struct omci_ctx *ctx, u32 key, u8 ds, u32 rule)
{
	struct gpe_ext_vlan_buf b;
	u32 idx;
	int rc = omci_api_ext_vlan_idx_get(ctx, key, ds, &idx);
	if (rc != 0)
		return rc;
	rc = ev_get(ctx, idx, &b);
	if (rc != 0 || b.num_valid_rules == 0 || rule >= b.num_valid_rules)
		return rc;
	if (b.num_valid_rules >= OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	for (u32 i = rule; i + 1u < b.num_valid_rules; i++) {
		b.rule[i][0] = b.rule[i + 1][0];
		b.rule[i][1] = b.rule[i + 1][1];
		b.treat[i][0] = b.treat[i + 1][0];
		b.treat[i][1] = b.treat[i + 1][1];
	}
	b.num_valid_rules--;
	return ev_set(ctx, &b);
}

/*@ OMCID-FIX(ety slot) — two stock2 defects NOT copied (TASKS #703, W1104):
 * (1) THE SLOT. A rule's Ethertype filter is its flag ETYn (rule word 1 bits 21-25, n = the G.988 9.3.13 filter code); the
 *     value it compares against is custom Ethertype word n. DATA, the 7.5.1 oracle mod_onu.ko (W1103 §1-§4): the driver's
 *     COP debug dump reads COP 5 table 0 words 0x300..0x307 and labels word 0x300 + n (bits 15:0) "ETY n", n = 1..5 (0x300 =
 *     TPID / XTRUE / DEF RULE; 0x305 and the spares 0x306 / 0x307 print a mask in 31:16); tse5.bin seeds 0x301..0x304 =
 *     0xFFFF0000; gpe_ext_vlan_custom_set @0x2cc64 writes the 8 words raw and gpe_ext_vlan_set @0x33584 copies rule words raw:
 *     nothing in the driver keeps a flag and a slot aligned. That ETYn compares word 0x300 + n is INFERENCE from the vendor's
 *     labels (the matcher is the COP's hardware `treat`, which no binary describes). stock2 (its registration inlined in
 *     action_add, CONFIRMED vs 4.5.0 ext_vlan_custom_update) puts the value in the FIRST EMPTY slot (nothing when any slot
 *     already holds it) while the rule sets the flag of the code, so a rule whose code differs from the order its value was
 *     first registered in compares against another slot. Ours: code n -> slot n always — the custom set read back (GET),
 *     slot n's low half set (its upper half and the other seven words as read), written back (SET); slot n already holding
 *     n's value -> no request; holding ANOTHER value (someone else wrote it: ours only ever writes n's own value there) -> the
 *     rule refused, as stock2 refuses when no slot is free (-1, "no free entry found").
 * (2) CODE 5. G.988's 3/2020 edition adds filter code 5 = 0x888E (EAPOL, IEEE 802.1X). stock2's matcher takes 0..4 / 1..4
 *     only (@0x4395e2-0x4395f8: `sltiu 5`; `addiu -1` + `sltiu 4`), so a code-5 row finds no rule and realises nothing; its
 *     value table (the li constants @0x43a34e-0x43a360) gives code 5 the literal 1, which action_add refuses ("wrong
 *     ethertype" @0x43aa82). Ours: code 5 matches like 1..4 and is realised as 0x888E in slot 5. Codes 6-15 (reserved)
 *     still match no rule. */
#define EV_ETY_CODES 5u
static const u16 ev_ety_val[EV_ETY_CODES + 1] = { 0, 0x0800, 0x8863, 0x0806, 0x86dd, 0x888e };

/*@ ===================================================================== filter -> action (the 7.5.1 tables) ==
 * DATA: the rule table @0x48a910 (68 x 128 B; the matcher 0x4394f4 reads the first 64: u16 group, u16 number, the name,
 * i32 pattern[14]) and the action map @0x4860d0 (68 x 272 B = {US, DS} x {group << 16 | number, name, i32 v[32]}, v[k] =
 * byte 8 + 4k of the half), extracted from the binary byte for byte (scratch generator gen_tables.py; the names are only
 * printed by stock and are dropped here). Pattern codes, from the matcher's own tests: -42 Ethertype 0..4, -44 Ethertype
 * 1..4 (stock2's bounds @0x4395e2-0x4395f8; ours take code 5 too: OMCID-FIX(ety slot), at ev_custom_ety), -15/-41 priority 0..7, -6 inner priority 0..7, -3 outer VID 0..4095, -2 inner VID 0..4095, -43 TPID/DE in
 * {0,4,5,6,7}, -7/-41 treatment inner priority 0..7, 8/9 treatment inner priority 8 or 9, -4 treatment inner VID a real VID
 * (any other treatment-inner-VID pattern = 4096/4097, the copies), anything else exact. Map codes -26..-17 name a filter
 * field (resolver 0x4394a0); any other value is literal (incl. -14, which no resolver arm names: rules 65/67 DS program
 * treatment VID -14 & 0x1fff = 0x1ff2 — a stock quirk kept, see the report). */
struct ev_rule { u8 group, num; s16 p[EVF_NUM]; };
static const struct ev_rule ev_rules[] = {
	{ 0,  1, { 15, 4096, 0, 15, 4096, 0, 0, 0, 15, -1, -1, 15, -1, -1 } },  /*  0 Do nothing (default flow) */
	{ 0,  2, { 15, 4096, 0, 15, 4096, 0, -44, 0, 15, -1, -1, 15, -1, -1 } },  /*  1 Do nothing (non-default flow) */
	{ 0,  3, { 15, 4096, 0, 15, 4096, 0, 0, 3, 15, 4096, 0, 15, 4096, 0 } },  /*  2 Drop all (default flow) */
	{ 0,  4, { 15, 4096, 0, 15, 4096, 0, -44, 3, 15, 4096, 0, 15, 4096, 0 } },  /*  3 Drop all (non-default flow) */
	{ 0,  5, { 15, 4096, 0, 15, 4096, 0, 0, 0, 15, -1, -1, -41, -4, -45 } },  /*  4 Insert one full tag X with fixed prio (default flow) */
	{ 0,  6, { 15, 4096, 0, 15, 4096, 0, 0, 0, 15, -1, -1, 10, -4, -45 } },  /*  5 Insert one full tag X with prio from DSCP (default flow) */
	{ 0,  7, { 15, 4096, 0, 15, 4096, 0, -44, 0, 15, -1, -1, 10, -4, -45 } },  /*  6 Insert one full tag X with prio from DSCP for filtered Ether */
	{ 0,  8, { 15, 4096, 0, 15, 4096, 0, -44, 0, 15, -1, -1, -41, -4, -45 } },  /*  7 Insert one full tag X with fixed prio for given Ethertype */
	{ 0,  9, { 15, 4096, 0, 15, 4096, 0, 0, 0, -41, -5, -45, -41, -4, -45 } },  /*  8 Insert two full tags (outer=Y, inner=X) (default flow) */
	{ 0, 10, { 15, 4096, 0, 15, 4096, 0, -44, 0, -41, -5, -45, -41, -4, -45 } },  /*  9 Insert two full tags (outer=Y, inner=X) */
	{ 1,  1, { 15, 4096, 0, 14, 4096, -43, 0, 0, 15, -1, -1, 15, -1, -1 } },  /* 10 Do nothing (default flow) */
	{ 1,  2, { 15, 4096, 0, 14, 4096, -43, 0, 0, 15, -1, -1, 8, -4, -41 } },  /* 11 Add an outer VID and copy prio (default flow) */
	{ 1,  3, { 15, 4096, 0, 14, 4096, -43, -44, 0, 15, -1, -1, 15, -1, -1 } },  /* 12 Do nothing (non-default flow) */
	{ 1,  4, { 15, 4096, 0, 14, 4096, -43, 0, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 13 Drop all (default flow) */
	{ 1,  5, { 15, 4096, 0, 14, -2, -43, 0, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 14 Drop all with VID filter (default flow) */
	{ 1,  6, { 15, 4096, 0, 14, 4096, -43, -44, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 15 Drop all (non-default flow) */
	{ 1,  7, { 15, 4096, 0, 8, 4096, -43, -42, 0, 15, -1, -1, -41, -4, -40 } },  /* 16 Insert one full tag X to all single-tagged, new priority */
	{ 1,  8, { 15, 4096, 0, 8, 4096, -43, -42, 0, 15, -1, -1, 8, -4, -40 } },  /* 17 Insert one full tag X to all single-tagged, copy priority */
	{ 1,  9, { 15, 4096, 0, 8, 4096, -43, -42, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 18 Drop all single-tagged with S-tag */
	{ 1, 10, { 15, 4096, 0, 8, -3, -43, -42, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 19 Drop all single-tagged with S-tag and VIDs */
	{ 1, 11, { 15, 4096, 0, 8, -2, -43, -42, 0, 15, -1, -1, -41, -4, -40 } },  /* 20 Insert one full tag X if outer tag is C */
	{ 1, 12, { 15, 4096, 0, 8, -2, -43, -42, 0, 15, -1, -1, 8, -4, -40 } },  /* 21 Insert one tag X if outer tag is C, copy prio form C */
	{ 1, 13, { 15, 4096, 0, 8, -2, -43, -42, 0, 15, -1, -1, 10, -4, -40 } },  /* 22 Insert one tag X if outer tag is C, derive prio from DSCP */
	{ 1, 14, { 15, 4096, 0, 8, -2, -43, -42, 1, 15, -1, -1, 10, -4, -40 } },  /* 23 Modify tag to X if outer tag is C, derive prio from DSCP */
	{ 1, 15, { 15, 4096, 0, 8, 4096, -43, -42, 0, -41, -5, -40, -41, -4, -40 } },  /* 24 Insert two full tags Y-X to all single-tagged */
	{ 1, 16, { 15, 4096, 0, 8, -2, -43, -42, 0, -41, -5, -40, -41, -4, -40 } },  /* 25 Insert two full tags Y-X to all single-tagged if outer tag i */
	{ 1, 17, { 15, 4096, 0, 8, -2, -43, -42, 1, 15, -1, -1, -41, -4, -40 } },  /* 26 Modify tag if tag is C (new VIDx, new prio Px) */
	{ 1, 18, { 15, 4096, 0, 8, -2, -43, -42, 1, 15, -1, -1, 8, -4, -40 } },  /* 27 Modify tag if tag is C (new VIDx, keep prio Pc) */
	{ 1, 19, { 15, 4096, 0, 8, -2, -43, -42, 0, 15, -1, -1, 15, -1, -1 } },  /* 28 Do not modify anything if tag is C. */
	{ 1, 20, { 15, 4096, 0, -6, -2, -43, -42, 1, 15, -1, -1, -41, -4, -40 } },  /* 29 Modify tag if tag is C with given prio (new VIDx, new prio P */
	{ 1, 21, { 15, 4096, 0, -6, -2, -43, -42, 1, 15, -1, -1, 8, -4, -40 } },  /* 30 Modify tag if tag is C with given prio (new VIDx, copy prio) */
	{ 1, 22, { 15, 4096, 0, 14, -2, -43, -42, 1, 15, -1, -1, -41, -4, -40 } },  /* 31 Modify tag if tag is C with any prio (new VIDx, new Px, defa */
	{ 1, 23, { 15, 4096, 0, 14, -2, -43, -42, 1, 15, -1, -1, 8, -4, -40 } },  /* 32 Modify tag if tag is C with same prio (new VIDx, old Px, def */
	{ 1, 24, { 15, 4096, 0, 14, -2, -43, -42, 1, 15, -1, -1, 8, 4096, -40 } },  /* 33 Do not modify tag if tag is C with any priority (old VIDc, o */
	{ 1, 25, { 15, 4096, 0, 14, -2, -43, -42, 1, 15, -1, -1, 10, 4096, -40 } },  /* 34 Modify tag if tag is C with prio from DSCP (old VIDc, new Pc */
	{ 1, 26, { 15, 4096, 0, -6, 4096, -43, -42, 1, 15, -1, -1, -41, -4, -40 } },  /* 35 Modify tag if tag is anything with given prio (new VIDx, new */
	{ 1, 27, { 15, 4096, 0, -6, 4096, -43, -42, 1, 15, -1, -1, -41, 4096, -40 } },  /* 36 Modify TPID if tag is anything with given prio (new VIDx, ne */
	{ 1, 28, { 15, 4096, 0, 8, -2, -43, -42, 1, -41, -5, -1, -41, -4, -40 } },  /* 37 Modify a the existing tag (C->X) and add another one Y */
	{ 1, 29, { 15, 4096, 0, 8, -2, -43, -42, 1, -41, -5, -1, 8, -4, -40 } },  /* 38 Modify the existing tag (C->X, copy prio) and add another on */
	{ 1, 30, { 15, 4096, 0, 8, -2, -43, -42, 1, 15, -1, -1, 15, -1, -1 } },  /* 39 Remove the tag, if tag is VIDc */
	{ 1, 31, { 15, 4096, 0, -6, -2, -43, -42, 1, 15, -1, -1, 15, -1, -1 } },  /* 40 Remove the tag, if tag is VIDc and prio is Pc */
	{ 1, 32, { 15, 4096, 0, 8, 4096, -43, -42, 1, 15, -1, -1, 15, -1, -1 } },  /* 41 Remove the tag, whatever it is */
	{ 1, 33, { 15, 4096, 0, 8, 4096, -43, -42, 1, 15, -1, -1, -41, -4, -40 } },  /* 42 Replace the tag, whatever it is, depending on Ethertype */
	{ 2,  1, { 14, 4096, -43, 14, 4096, -43, 0, 0, 15, -1, -1, 15, -1, -1 } },  /* 43 Do nothing (default flow) */
	{ 2,  2, { 14, 4096, -43, 14, 4096, -43, 0, 0, 15, -1, -1, 9, -4, -1 } },  /* 44 Add a 3rd tag VIDx, copy prio from outer */
	{ 2,  3, { 14, 4096, -43, 14, 4096, -43, -44, 0, 15, -1, -1, 15, -1, -1 } },  /* 45 Do nothing (non-default flow) */
	{ 2,  4, { 14, 4096, -43, 14, 4096, -43, 0, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 46 Drop all (default flow) */
	{ 2,  5, { 14, -3, -43, 14, -2, -43, 0, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 47 Drop all with VID filter (default flow) */
	{ 2,  6, { 14, 4096, -43, 14, 4096, -43, -44, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 48 Drop all (non-default flow) */
	{ 2,  7, { 8, -3, -43, 8, -2, -43, -42, 0, 15, -1, -1, -41, -4, -41 } },  /* 49 Add another tag X to tags S (outer) and C (inner) with fixed */
	{ 2,  8, { 8, -3, -43, 8, -2, -43, -42, 0, 15, -1, -1, 9, -4, -41 } },  /* 50 Add another tag X to tags S (outer) and C (inner), copy prio */
	{ 2,  9, { 8, -3, -43, 8, -2, -43, -42, 0, -41, -5, -41, -41, -4, -41 } },  /* 51 Add two tags Y (outer) and  X (inner) to tags S (outer) and  */
	{ 2, 10, { 8, -3, -43, 8, -2, -43, -42, 0, 9, -5, -41, 8, -4, -41 } },  /* 52 Add two tags Y (outer) and  X (inner) to tags S (outer) and  */
	{ 2, 11, { 8, -3, -43, 8, -2, -43, -42, 1, 15, -1, -1, -41, -4, -41 } },  /* 53 Modify the outer tag to new VIDx and new prio */
	{ 2, 12, { 8, -3, -43, 14, 4096, -43, -42, 1, 15, -1, -1, 9, -4, -41 } },  /* 54 Modify the outer tag if outer tag matches */
	{ 2, 13, { -15, -3, -43, 8, 4096, -43, -42, 1, 15, -1, -1, -7, -4, -41 } },  /* 55 Modify the outer tag if outer tag and outer pbit matches */
	{ 2, 14, { -15, 4096, -43, 8, 4096, -43, -42, 1, 15, -1, -1, -7, 4096, -41 } },  /* 56 Modify outer VLAN TPID if outer pbit matches */
	{ 2, 15, { 8, -3, -43, 8, -2, -43, -42, 1, 15, -1, -1, 9, -4, -41 } },  /* 57 Modify the outer tag to new VID and keep prio for inner tag  */
	{ 2, 16, { 8, -3, -43, 8, 4096, -43, -42, 1, 15, -1, -1, 9, -4, -41 } },  /* 58 Modify the outer tag to new VID and keep prio for any inner  */
	{ 2, 17, { 8, -3, -43, 8, 4096, -43, -42, 0, 15, -1, -1, 15, -1, -1 } },  /* 59 Do nothing, if outer VID matches, ignore prio */
	{ 2, 18, { 8, -3, -43, 8, 4096, -43, -42, 1, 15, -1, -1, -41, -4, -41 } },  /* 60 Modify the outer VID and prio if outer VID matches */
	{ 2, 19, { 8, -3, -43, 8, -2, -43, -42, 2, -41, -5, -41, -41, -4, -41 } },  /* 61 Modify both tags to new fixed values and new prios */
	{ 2, 20, { 8, -3, -43, 8, -2, -43, -42, 2, 9, -5, -41, 8, -4, -41 } },  /* 62 Modify both tags to new fixed values and keep prios */
	{ 2, 21, { 8, -3, -43, 8, -2, -43, -42, 2, 8, 4096, -41, 9, 4097, -41 } },  /* 63 Swap both tags */
	{ 2, 22, { 8, -3, -43, 8, -2, -43, -42, 1, 15, -1, -1, 15, -1, -1 } },  /* 64 Remove the outer tag, if tags are S and C.. */
	{ 2, 23, { 8, -3, -43, 8, -2, -43, -42, 2, 15, -1, -1, 15, -1, -1 } },  /* 65 Remove both tags, if tags are S and C. */
	{ 2, 24, { 8, -3, -43, 8, -2, -43, -42, 2, 15, -1, -1, 9, -3, -41 } },  /* 66 Remove the inner tag, if tags are S and C. Retain the priori */
	{ 2, 25, { 8, 4096, -43, 8, 4096, -43, -42, 2, 15, -1, -1, 15, -1, -1 } },  /* 67 Remove both tags. */
};
#define EV_NRULES ((u32)ARRAY_LEN(ev_rules))
_Static_assert(ARRAY_LEN(ev_rules) == 68, "the 7.5.1 rule table has 68 rules (the matcher's `cmpi v1,68` @0x4399bc)");

static const s8 ev_map[][2][32] = {
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  0 = 0.1 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  1 = 0.2 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 1, 1, 1 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /*  2 = 0.3 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 1, 1, 1 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /*  3 = 0.4 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  4 = 0.5 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 10, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  5 = 0.6 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 10, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  6 = 0.7 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  7 = 0.8 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, -21, -25, -20, -17, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  8 = 0.9 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  9 = 0.10 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 0, 1 },
	  { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 0, 1 } },  /* 10 = 1.1 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 9, -18, 0, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 11 = 1.2 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 },
	  { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 } },  /* 12 = 1.3 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 1, 0, 0 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 13 = 1.4 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 1, 0, 0 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 14 = 1.5 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 1, 0, 0 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 15 = 1.6 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, -17, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 16 = 1.7 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 9, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 17 = 1.8 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 1, 0, 0 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 18 = 1.9 */
	{ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 1, 0, 0 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 19 = 1.10 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 1, -17, 1, -18, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 20 = 1.11 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 21 = 1.12 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 10, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 22 = 1.13 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 10, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -23, 0, 0, 1, 1 } },  /* 23 = 1.14 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 1, -25, 0, 0, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /* 24 = 1.15 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 1, -25, 0, 0, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /* 25 = 1.16 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -22, -23, 6, 0, 1, 1 } },  /* 26 = 1.17 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -23, 6, 0, 1, 1 } },  /* 27 = 1.18 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 },
	  { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 } },  /* 28 = 1.19 */
	{ { 0, 1, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -22, -23, 6, 0, 1, 1 } },  /* 29 = 1.20 */
	{ { 0, 1, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -22, -23, 6, 0, 1, 1 } },  /* 30 = 1.21 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -23, 6, 0, 1, 1 } },  /* 31 = 1.22 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 9, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -23, 6, 0, 1, 1 } },  /* 32 = 1.23 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 0, 1 },
	  { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 } },  /* 33 = 1.24 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 10, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 } },  /* 34 = 1.25 */
	{ { 0, 1, 0, 1, -22, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, 0, 6, 0, 1, 1 } },  /* 35 = 1.26 */
	{ { 0, 1, 0, 1, -22, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 1, -17, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -22, -18, 6, 0, 1, 1 } },  /* 36 = 1.27 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, -21, -25, -20, 8, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 8, -23, 6, 0, 1, 1 } },  /* 37 = 1.28 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 0, 0, 1, -25, 0, 0, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -23, 6, 0, 1, 1 } },  /* 38 = 1.29 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 0, -23, 6, 0, 1, 1 } },  /* 39 = 1.30 */
	{ { 0, 1, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -22, -23, 6, 0, 1, 1 } },  /* 40 = 1.31 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 0, 0, 6, 0, 1, 1 } },  /* 41 = 1.32 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 0, 0, 6, 0, 1, 1 } },  /* 42 = 1.33 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 0, 0 },
	  { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 0, 0 } },  /* 43 = 2.1 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 9, -18, 0, 0, 0, 0 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 44 = 2.2 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 0 },
	  { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 0 } },  /* 45 = 2.3 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 1, 1, 1 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 46 = 2.4 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 1, 1, 1 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 47 = 2.5 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 1, 1, 1 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 48 = 2.6 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 0, 0 },
	  { 0, 0, 1, 1, -17, 1, -18, 0, 0, 0, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 49 = 2.7 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 0, 0 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 50 = 2.8 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 0, 0 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /* 51 = 2.9 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 0, 0 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /* 52 = 2.10 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -21, -25, -20, 0, 1, 0 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -26, 6, 0, 1, 0 } },  /* 53 = 2.11 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -25, -20, 0, 1, 0 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -26, 6, 0, 1, 0 } },  /* 54 = 2.12 */
	{ { 0, 0, 1, 1, -24, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 0 },
	  { 0, 0, 1, 1, -17, 1, -18, 0, 0, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -24, -26, 6, 0, 1, 0 } },  /* 55 = 2.13 */
	{ { 0, 0, 1, 1, -24, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 0 },
	  { 0, 0, 1, 1, -17, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -24, -26, 6, 0, 1, 0 } },  /* 56 = 2.14 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 0 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -26, 6, 0, 1, 0 } },  /* 57 = 2.15 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 0 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -26, 6, 0, 1, 0 } },  /* 58 = 2.16 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 0 },
	  { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 0 } },  /* 59 = 2.17 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 0 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -26, 6, 0, 1, 0 } },  /* 60 = 2.18 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, -26, 6, 9, -23, 6, 0, 1, 1 } },  /* 61 = 2.19 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9, -26, 6, 8, -23, 6, 0, 1, 1 } },  /* 62 = 2.20 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, -23, -20, 9, -26, -19, 0, 1, 1 },
	  { 0, 0, 1, 0, 0, 1, -23, 0, 0, 0, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, -26, 6, 9, -23, 6, 0, 1, 1 } },  /* 63 = 2.21 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 },
	  { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 6, 15, 0, 0, 0, 0, 1 } },  /* 64 = 2.22 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, -14, 6, 15, -14, 6, 0, 1, 1 } },  /* 65 = 2.23 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 },
	  { 0, 1, 0, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9, -26, 6, 9, -23, 6, 0, 1, 1 } },  /* 66 = 2.24 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, -14, 6, 15, -14, 6, 0, 1, 1 } },  /* 67 = 2.25 */
};
_Static_assert(ARRAY_LEN(ev_map) == 68, "one action map per rule");

/* stock2 0x4394f4 (no __FUNCTION__ string; named by its prints "match: test rule", "found rule", "no match", "multi match")
 * — CORRECTED vs 4.5.0 omci_api_find_ext_vlan_rule (its table and codes are 4.5.0's): exactly one rule must match. */
int omci_api_ext_vlan_find_rule(const u32 f[EVF_NUM])
{
	int found = -1;
	u32 count = 0;
	for (u32 i = 0; i < EV_NRULES; i++) {
		const s16 *p = ev_rules[i].p;
		u32 v;
		if ((s32)p[EVF_T_REMOVE] != (s32)f[EVF_T_REMOVE])
			continue;
		v = f[EVF_ETYPE];
		if (p[EVF_ETYPE] == -42) {   /* 0 (no filter) .. EV_ETY_CODES (stock2 0..4) */
			if (v > EV_ETY_CODES)
				continue;
		} else if (p[EVF_ETYPE] == -44) {   /* an Ethertype filter 1 .. EV_ETY_CODES (stock2 1..4) */
			if (v - 1u >= EV_ETY_CODES)
				continue;
		} else if ((s32)p[EVF_ETYPE] != (s32)v)
			continue;
		if (p[EVF_O_PRIO] == -15 || p[EVF_O_PRIO] == -41) {
			if (f[EVF_O_PRIO] >= 8)
				continue;
		} else if ((s32)p[EVF_O_PRIO] != (s32)f[EVF_O_PRIO])
			continue;
		if (p[EVF_I_PRIO] == -6) {
			if (f[EVF_I_PRIO] >= 8)
				continue;
		} else if ((s32)p[EVF_I_PRIO] != (s32)f[EVF_I_PRIO])
			continue;
		if (p[EVF_O_PRIO] < 15) {   /*@ the outer tag is a filter (@0x4396b8) */
			if (p[EVF_O_VID] == -3) {
				if (f[EVF_O_VID] >= 4096)
					continue;
			} else if ((s32)p[EVF_O_VID] != (s32)f[EVF_O_VID])
				continue;
			if (p[EVF_O_TPID] == -43) {
				if (f[EVF_O_TPID] >= 8 || !((1u << f[EVF_O_TPID]) & 0xf1u))
					continue;
			} else if ((s32)p[EVF_O_TPID] != (s32)f[EVF_O_TPID])
				continue;
		}
		if (p[EVF_I_PRIO] < 15) {   /*@ the inner tag is a filter (@0x4396be) */
			if (p[EVF_I_VID] == -2) {
				if (f[EVF_I_VID] >= 4096)
					continue;
			} else if ((s32)p[EVF_I_VID] != (s32)f[EVF_I_VID])
				continue;
			if (p[EVF_I_TPID] == -43) {
				if (f[EVF_I_TPID] >= 8 || !((1u << f[EVF_I_TPID]) & 0xf1u))
					continue;
			} else if ((s32)p[EVF_I_TPID] != (s32)f[EVF_I_TPID])
				continue;
		}
		if (p[EVF_T_REMOVE] != 3) {   /*@ a drop rule ignores the treatment (@0x43976c) */
			s32 tp;
			if (p[EVF_T_O_PRIO] == -41) {
				if (f[EVF_T_O_PRIO] >= 8)
					continue;
			} else if ((s32)p[EVF_T_O_PRIO] != (s32)f[EVF_T_O_PRIO])
				continue;
			tp = p[EVF_T_I_PRIO];
			if (tp == -7 || tp == -41) {
				if (f[EVF_T_I_PRIO] >= 8)
					continue;
			} else if (tp == 8 || tp == 9) {
				if (f[EVF_T_I_PRIO] != 8 && f[EVF_T_I_PRIO] != 9)
					continue;
			} else if (tp != (s32)f[EVF_T_I_PRIO])
				continue;
			if (f[EVF_T_O_PRIO] != 15 && f[EVF_T_O_VID] >= 4096)
				continue;   /*@ @0x4398cc */
			if (f[EVF_T_I_PRIO] != 15) {   /*@ @0x43990e */
				v = f[EVF_T_I_VID];
				if (v == 4095 || v >= 4098)
					continue;
				if (p[EVF_T_I_VID] == -4) {
					if (v >= 4096)
						continue;   /* a real VID required */
				} else if (v < 4095)
					continue;       /* a copy (4096/4097) required */
			}
		}
		count++;
		found = (int)i;
	}
	if (count == 0)
		return -1;
	if (count >= 2)
		return -2;
	return found;
}

/* the resolver 0x4394a0: -26..-17 name a filter field, anything else is the value itself */
static s32 ev_res(const u32 f[EVF_NUM], s32 v)
{
	static const u8 field[10] = { EVF_O_VID, EVF_T_O_VID, EVF_O_PRIO, EVF_I_VID, EVF_I_PRIO,
				      EVF_T_O_PRIO, EVF_T_O_TPID, EVF_T_I_TPID, EVF_T_I_VID, EVF_T_I_PRIO };
	if (v >= -26 && v <= -17)
		return (s32)f[field[v + 26]];
	return v;
}

static void a16(u8 *a, u32 off, s32 v) { a[off] = (u8)((u32)v >> 8); a[off + 1] = (u8)v; }

/*@ the TPID/DE filter enables a frame's TPID/DE code turns on (DATA: the jump tables @0x439bc4/@0x439bfc/@0x439c30 (US) and
 * @0x439de4/@0x439e28 (DS)): bytes base+0..3 = de_filter, de_enable, reg_tpid_enable, input_tpid_enable */
static void tpid_bits(u8 *a, u32 base, u32 code, bool ds)
{
	switch (code) {
	case 4: a[base + (ds ? 3u : 2u)] = 1; break;
	case 5: a[base + 3] = 1; break;
	case 6: a[base + 1] = 1; a[base + 3] = 1; break;
	case 7: a[base] = 1; a[base + 1] = 1; a[base + 3] = 1; break;
	default: break;
	}
}

static int ev_ethertype(u8 *a, u32 et)
{
	if (et == 0)
		return 0;
	a[EVA_DEF] = 0;   /*@ an Ethertype filter makes it a non-default rule (@0x439c52) */
	if (et >= 1 && et <= EV_ETY_CODES) {
		a[EVA_ETY1 + et - 1] = 1;
		return 0;
	}
	return OMCI_API_ERROR;
}

/* the common head of both maps: rule kind bytes; false = no action in this direction */
static bool ev_map_head(const s8 *v, u8 *a)
{
	a[EVA_ZERO] = (u8)v[0];
	a[EVA_ONE]  = (u8)v[1];
	a[EVA_TWO]  = (u8)v[2];
	a[EVA_DEF]  = (u8)v[22];
	if (!a[EVA_ONE] && !a[EVA_ZERO] && !a[EVA_TWO])
		return false;
	a[EVA_VALID] = 1;
	return true;
}

/* stock2 US map 0x439a94 (CORRECTED vs 4.5.0 omci_api_rule_us_map: the 7.5.1 action, not the GPE rule) */
static int ev_us_map(u32 rule, const u32 f[EVF_NUM], u8 *a)
{
	const s8 *v = ev_map[rule][0];
	s32 t35, t30;
	memset(a, 0, EVA_SIZE);
	if (!ev_map_head(v, a))
		return 0;
	a[EVA_O_VID_EN] = (u8)v[5];
	a16(a, EVA_O_VID, ev_res(f, v[6]));
	a[EVA_O_PRIO_EN] = (u8)v[3];
	a[EVA_O_PRIO] = (u8)ev_res(f, v[4]);
	a[EVA_I_VID_EN] = (u8)v[12];
	a16(a, EVA_I_VID, ev_res(f, v[13]));
	a[EVA_I_PRIO_EN] = (u8)v[10];
	a[EVA_I_PRIO] = (u8)ev_res(f, v[11]);
	a[EVA_TA] = (u8)ev_res(f, v[23]);
	a16(a, EVA_TA_VID, ev_res(f, v[24]));
	t35 = ev_res(f, v[25]);
	a[EVA_TA_TPID] = (u8)t35;
	a[EVA_TB] = (u8)ev_res(f, v[26]);
	a16(a, EVA_TB_VID, ev_res(f, v[27]));
	t30 = ev_res(f, v[28]);
	a[EVA_TB_TPID] = (u8)t30;
	a[EVA_OUTER_NOT_GEN] = (u8)v[30];
	a[EVA_INNER_NOT_GEN] = (u8)v[31];
	a[EVA_DISCARD] = (u8)v[29];
	if (v[0]) {   /*@ untagged rules: a TPID taken from a frame code becomes 0x8100 (4) / 0x88a8 (6) (@0x439b66-0x439ba6) */
		if ((u8)t35 < 6)
			a[EVA_TA_TPID] = (u8)(((1u << t35) & 0x23u) ? 4 : ((1u << t35) & 0x0cu) ? 6 : a[EVA_TA_TPID]);
		if ((u8)t30 < 6)
			a[EVA_TB_TPID] = (u8)(((1u << t30) & 0x23u) ? 4 : ((1u << t30) & 0x0cu) ? 6 : a[EVA_TB_TPID]);
	}
	if (v[1])
		tpid_bits(a, EVA_O_DE_FILTER, f[EVF_I_TPID], false);
	if (v[2]) {
		tpid_bits(a, EVA_I_DE_FILTER, f[EVF_I_TPID], false);
		tpid_bits(a, EVA_O_DE_FILTER, f[EVF_O_TPID], false);
	}
	return ev_ethertype(a, f[EVF_ETYPE]);
}

/*@ stock2 DS map 0x439c98: the rule's reverse; rule N.3 with DS mode < 5 takes rule N.1's (idx - 2, @0x439cbe); DS modes
 * 3/6 match the VIDs only, 4/7 the priorities only, the others both; mode 8 discards (@0x439db6). */
static int ev_ds_map(u32 rule, u8 ds_mode, const u32 f[EVF_NUM], u8 *a)
{
	const s8 *v = ev_map[rule][1];
	bool vid, prio;
	memset(a, 0, EVA_SIZE);
	if (ev_rules[rule].num == 3 && ds_mode < 5 && rule >= 2)
		v = ev_map[rule - 2][1];
	if (!ev_map_head(v, a))
		return 0;
	vid = !(ds_mode == 4 || ds_mode == 7);
	prio = !(ds_mode == 3 || ds_mode == 6);
	if (vid) {
		a[EVA_O_VID_EN] = (u8)v[5];
		a16(a, EVA_O_VID, ev_res(f, v[6]));
		a[EVA_I_VID_EN] = (u8)v[12];
		a16(a, EVA_I_VID, ev_res(f, v[13]));
	}
	if (prio) {
		a[EVA_O_PRIO_EN] = (u8)v[3];
		a[EVA_O_PRIO] = (u8)ev_res(f, v[4]);
		a[EVA_I_PRIO_EN] = (u8)v[10];
		a[EVA_I_PRIO] = (u8)ev_res(f, v[11]);
	}
	a[EVA_TA] = (u8)ev_res(f, v[23]);
	a16(a, EVA_TA_VID, ev_res(f, v[24]));
	a[EVA_TA_TPID] = (u8)ev_res(f, v[25]);
	a[EVA_TB] = (u8)ev_res(f, v[26]);
	a16(a, EVA_TB_VID, ev_res(f, v[27]));
	a[EVA_TB_TPID] = (u8)ev_res(f, v[28]);
	a[EVA_OUTER_NOT_GEN] = (u8)v[30];
	a[EVA_INNER_NOT_GEN] = (u8)v[31];
	a[EVA_DISCARD] = ds_mode == 8 ? 1u : (u8)v[29];
	if (v[1])
		tpid_bits(a, EVA_O_DE_FILTER, f[EVF_I_TPID], true);
	if (v[2]) {
		if (f[EVF_I_TPID] == 6)
			a[EVA_I_DE_EN] = 1;
		else if (f[EVF_I_TPID] == 7) {
			a[EVA_I_DE_FILTER] = 1;
			a[EVA_I_DE_EN] = 1;
		}
		tpid_bits(a, EVA_O_DE_FILTER, f[EVF_O_TPID], true);
	}
	return ev_ethertype(a, f[EVF_ETYPE]);
}

/*@ stock2 omci_api_ext_vlan_filter2action @0x4390a0: no rule (or several) -> 0 with both actions invalid ("can't find
 * rule"); the US map; DS mode 1 -> no DS action; else the DS map. */
int omci_api_ext_vlan_filter2action(struct omci_ctx *ctx, u8 ds_mode, const u32 f[EVF_NUM], u8 ds[EVA_SIZE], u8 us[EVA_SIZE])
{
	int rule, rc;
	(void)ctx;
	memset(us, 0, EVA_SIZE);
	memset(ds, 0, EVA_SIZE);
	rule = omci_api_ext_vlan_find_rule(f);
	if (rule < 0)
		return 0;
	rc = ev_us_map((u32)rule, f, us);
	if (rc != 0 || ds_mode == 1)
		return rc;
	return ev_ds_map((u32)rule, ds_mode, f, ds);
}

/* the action's Ethertype filter code: the one ETYn flag ev_ethertype set, 0 = none */
static u32 ev_ety_code(const u8 *a)
{
	for (u32 n = 1; n <= EV_ETY_CODES; n++)
		if (a[EVA_ETY1 + n - 1])
			return n;
	return 0;
}

/*@ the custom Ethertype of filter code n (1..5), in slot n — OMCID-FIX(ety slot) (above EV_ETY_CODES); 0 or OMCI_API_ERROR */
static int ev_custom_ety(struct omci_ctx *ctx, u32 n)
{
	/*@ the 32-B gpe_ext_vlan_custom, GET and SET alike. W874 (TASKS #648 / W871 §6 (b)): this was a 84-B buffer handed to
	 * CUSTOM_SET whole ("so the driver's copy never reads past it") where stock2 hands 32 — DATA, the 7.5.1 oracle mod_onu.ko:
	 * the gpe_table dispatcher copies min(hdr.length, size_in) bytes in (0x4bf34-0x4bfb0: `sltu $3,$2,$6` on hdr.length vs the
	 * entry's size_in, 84 for nr 0x14 — gpe_table_function_table entry 20 @.rodata+0x1ae44), and gpe_ext_vlan_custom_set
	 * 0x2cc64 reads exactly 8 words of its input (lwl/lwr @0x2cc98, $16 += 4, $17 = 0x300 .. 0x307 -> cop_write) and copies
	 * nothing back (size_out 0): a 32-B exchange is the whole request, and the driver never reads past what the caller says.
	 * So ours now matches stock2's 32 (the 52 extra bytes reached the driver's buffer and were never read). */
	u32 w[8], v = ev_ety_val[n];
	memset(w, 0, sizeof w);
	if (omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET, w, 32) != 0)
		return OMCI_API_ERROR;   /* "can't read custom vlan" */
	if ((w[n] & 0xffffu) == v)   /* w[n] = word 0x300 + n (DWARF gpe_ext_vlan_custom: ety1..5 = words 1..5) */
		return OMCI_API_SUCCESS;
	if ((w[n] & 0xffffu) != 0)
		return OMCI_API_ERROR;   /* slot n holds another Ethertype */
	w[n] = (w[n] & 0xffff0000u) | v;   /* the upper half (a mask: tse5.bin seeds 0xFFFF) and the other words as read */
	return omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET, w, 32u) != 0 ? OMCI_API_ERROR : 0;
}

/*@ stock2 omci_api_ext_vlan_action_add @0x43a130 (CORRECTED vs 4.5.0 ext_vlan_rule_add: the action is already mapped; no
 * "keep the existing default rule" check): entry >= 64 -> -1; the (key, dir) entry; the Ethertype registered; one rule +
 * treatment packed (bit positions = our DWARF gpe_vlan_rule_table / gpe_vlan_treatment_table) and written at `entry` when
 * it exists, else appended (when fewer than 64); SET. */
int omci_api_ext_vlan_action_add(struct omci_ctx *ctx, u32 key, u8 ds, u32 entry, const u8 a[EVA_SIZE])
{
	struct gpe_ext_vlan_buf b;
	u32 idx, et, r0, r1, t0, t1;
	int rc;
	if (entry >= OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	rc = omci_api_ext_vlan_idx_get(ctx, key, ds, &idx);
	if (rc != 0)
		return rc;
	rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	et = ev_ety_code(a);
	if (et && ev_custom_ety(ctx, et) != 0)   /*@ OMCID-FIX(ety slot) */
		return OMCI_API_ERROR;
	r0 = (u32)(a[EVA_O_DE_FILTER] & 1) << 28 | (u32)(a[EVA_O_DE_EN] & 1) << 27 | (u32)(a[EVA_O_REG_TPID] & 1) << 26 |
	     (u32)(a[EVA_O_IN_TPID] & 1) << 25 | (get_be16(a + EVA_O_VID) & 0xfffu) << 13 | (u32)(a[EVA_O_VID_EN] & 1) << 12 |
	     (u32)(a[EVA_O_PRIO] & 7) << 9 | (u32)(a[EVA_O_PRIO_EN] & 1) << 8 | (u32)(a[EVA_TWO] & 1) << 2 |
	     (u32)(a[EVA_ONE] & 1) << 1 | (u32)(a[EVA_ZERO] & 1);
	r1 = (u32)(a[EVA_VALID] & 1) << 31 | (u32)(a[EVA_DEF] & 1) << 29 | (u32)(a[EVA_ETY5] & 1) << 25 |
	     (u32)(a[EVA_ETY4] & 1) << 24 | (u32)(a[EVA_ETY3] & 1) << 23 | (u32)(a[EVA_ETY2] & 1) << 22 |
	     (u32)(a[EVA_ETY1] & 1) << 21 | (u32)(a[EVA_I_DE_FILTER] & 1) << 20 | (u32)(a[EVA_I_DE_EN] & 1) << 19 |
	     (u32)(a[EVA_I_REG_TPID] & 1) << 18 | (u32)(a[EVA_I_IN_TPID] & 1) << 17 | (get_be16(a + EVA_I_VID) & 0xfffu) << 5 |
	     (u32)(a[EVA_I_VID_EN] & 1) << 4 | (u32)(a[EVA_I_PRIO] & 7) << 1 | (u32)(a[EVA_I_PRIO_EN] & 1);
	t0 = (u32)(a[EVA_TB_TPID] & 7) << 17 | (get_be16(a + EVA_TB_VID) & 0x1fffu) << 4 | (a[EVA_TB] & 15u);
	t1 = (u32)(a[EVA_VALID] & 1) << 31 | (u32)(a[EVA_INNER_NOT_GEN] & 1) << 26 | (u32)(a[EVA_OUTER_NOT_GEN] & 1) << 25 |
	     (u32)(a[EVA_DISCARD] & 1) << 24 | (u32)(a[EVA_TA_TPID] & 7) << 17 | (get_be16(a + EVA_TA_VID) & 0x1fffu) << 4 |
	     (a[EVA_TA] & 15u);
	if (entry < b.num_valid_rules)
		idx = entry;                                   /* "replace existing %s rule %d" */
	else if (b.num_valid_rules < OMCID_EXT_VLAN_RULES)
		idx = b.num_valid_rules++;                     /* "add new %s rule" */
	else
		idx = OMCID_EXT_VLAN_RULES;                    /* full: nothing written, SET anyway */
	if (idx < OMCID_EXT_VLAN_RULES) {
		b.rule[idx][0] = r0;
		b.rule[idx][1] = r1;
		b.treat[idx][0] = t0;
		b.treat[idx][1] = t1;
	}
	return ev_set(ctx, &b);
}

/*@ TASKS #730 (2) (W1160, ours — OMCID-FIX(me78 merge)): k rule slots opened at the HEAD of (key, dir)'s entry — its rules move
 * up k, num_valid_rules + k (created on first use, as action_add's index get) — so the caller's rules, written there with
 * action_add (entry < k: "replace"), come first in the entry's row order; more than OMCID_EXT_VLAN_RULES in all -> -1, nothing
 * written. *idx = the entry */
int omci_api_ext_vlan_rules_open(struct omci_ctx *ctx, u32 key, u8 ds, u32 k, u32 *idx)
{
	struct gpe_ext_vlan_buf b;
	int rc = omci_api_ext_vlan_idx_get(ctx, key, ds, idx);
	if (rc != 0)
		return rc;
	rc = ev_get(ctx, *idx, &b);
	if (rc != 0)
		return rc;
	if (b.num_valid_rules + k > OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	/*@ OMCID-FIX(tpid unset): the set of a direction the ME 78's mode leaves 0 is opened fresh here (TPIDs 0: stock2's
	 * builders give 0x8100 / 0x8100 only to the sets a mode programs, ev78_get) — the owner's rows run with 0x8100 there */
	b.evt[0] = (u32)ev_tpid((u16)(b.evt[0] >> 16)) << 16 | ev_tpid((u16)b.evt[0]);
	for (u32 i = b.num_valid_rules; i-- > 0;) {
		memcpy(b.rule[i + k], b.rule[i], sizeof b.rule[0]);
		memcpy(b.treat[i + k], b.treat[i], sizeof b.treat[0]);
	}
	for (u32 i = 0; i < k; i++) {
		memset(b.rule[i], 0, sizeof b.rule[0]);
		memset(b.treat[i], 0, sizeof b.treat[0]);
	}
	b.num_valid_rules = (u16)(b.num_valid_rules + k);
	return ev_set(ctx, &b);
}

/* ... and the k head slots closed again (the rules after them move down; the freed tail zeroed). An entry the key does not
 * map: nothing to do (0) */
int omci_api_ext_vlan_rules_close(struct omci_ctx *ctx, u32 key, u8 ds, u32 k)
{
	struct gpe_ext_vlan_buf b;
	u32 idx, n;
	int rc;
	if (!k || vmap_get(ds ? VM_EV_DS : VM_EV_US, key, &idx) != OMCI_API_SUCCESS)
		return 0;
	rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	n = b.num_valid_rules;
	if (k > n)
		k = n;
	for (u32 i = 0; i + k < n; i++) {
		memcpy(b.rule[i], b.rule[i + k], sizeof b.rule[0]);
		memcpy(b.treat[i], b.treat[i + k], sizeof b.treat[0]);
	}
	for (u32 i = n - k; i < n; i++) {
		memset(b.rule[i], 0, sizeof b.rule[0]);
		memset(b.treat[i], 0, sizeof b.treat[0]);
	}
	b.num_valid_rules = (u16)(n - k);
	return ev_set(ctx, &b);
}

/* ====================================================================== LAN-port / GEM-port / bridge-port == */
/* stock2 0x446334 (no 4.5.0 counterpart under this name — 4.5.0 programs the LAN table inside the ME code): RMW LAN-port row
 * `lan`: ext_vlan egress enable/index, ingress enable/index, incremental (word 3, DWARF). */
int omci_api_lan_port_ext_vlan_set(struct omci_ctx *ctx, u32 lan, u8 egress_en, u8 egress_idx, u8 ingress_en,
				   u8 ingress_idx, u8 incremental)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LP_EXT_VLAN_ENABLE_EGRESS, egress_en);
	gte_set(&e, LP_EXT_VLAN_INDEX_EGRESS, egress_idx);
	gte_set(&e, LP_EXT_VLAN_ENABLE_INGRESS, ingress_en);
	gte_set(&e, LP_EXT_VLAN_INDEX_INGRESS, ingress_idx);
	gte_set(&e, LP_EXT_VLAN_INCREMENTAL, incremental);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

/* stock2 0x445734: RMW US GEM-port row gpix: ext_vlan enable, index, incremental */
int omci_api_us_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx, u8 incremental)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix & 0xffffu, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, USG_EXT_VLAN_ENABLE, en);
	gte_set(&e, USG_EXT_VLAN_INDEX, idx);
	gte_set(&e, USG_EXT_VLAN_INCREMENTAL, incremental);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
}

/* stock2 0x445878: RMW DS GEM-port row gpix: ext_vlan enable, index */
int omci_api_ds_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix & 0xffffu, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_EXT_VLAN_ENABLE, en);
	gte_set(&e, DSG_EXT_VLAN_INDEX, idx);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

/*@ stock2 bridge-port resolve 0x444f40: map 1 (group 2's bridge-port map; a miss -> -1 after the "can't find" print), then
 * the bridge-port row: kind = {0 LAN, -1, 2 p-mapper, 1 GEM}[tp_type] (DATA: the table @0x490ac8), conn = tp_pointer. */
static int bp_resolve(struct omci_ctx *ctx, u16 bp_me, s32 *kind, u32 *conn)
{
	static const s32 kinds[4] = { 0, -1, 2, 1 };
	struct gpe_table_entry e;
	u32 bp;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, bp_me, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp & 0xffu, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	*kind = kinds[gte_get(&e, BP_TP_TYPE)];
	*conn = gte_get(&e, BP_TP_POINTER);
	return OMCI_API_SUCCESS;
}

/* stock2 p-mapper get 0x446a20 (the itp ids only, as ME 171 calls it): invalid row -> -1 */
static int pm_itp_get(struct omci_ctx *ctx, u32 pm, u32 itp[8])
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm & 0xffffu, OMCID_GPE_SZ_PMAPPER, &e) != 0 ||
	    !gte_get(&e, PM_VALID))
		return OMCI_API_ERROR;
	for (u32 i = 0; i < 8; i++)
		itp[i] = gte_pm_itp_get(&e, i);
	return OMCI_API_SUCCESS;
}

/*@ ======================================================================================== ME 171 api ==
 * stock2 omci_api_ext_vlan_cfg_data_update @0x438b4c (string 0x4847d4). D6: args (ctx, assoc a1, me_id a2, ptr a3, in_tpid
 * sp+16, out_tpid sp+20, dscp map sp+24, ds_mode sp+28) CONFIRMED against ME 171 me_update @0x4167c6 (data[0], instance,
 * data[24..25], data[3..4], data[5..6], data+26, data[7]). CORRECTED vs 4.5.0 (l.467-703): no mc_enable argument (and no
 * multicast entries), a DSCP profile + TPID modify per direction (DS swaps input/output), the parser's tpid[3] = input TPID,
 * association 10 = VEIP (map 30, the same code as type 2 from @0x438dd6 — W679 §1.3), 7/8/9 refused; the ext-VLAN fields
 * then written per the associated port's kind. */
int omci_api_ext_vlan_cfg_data_update(struct omci_ctx *ctx, u8 assoc, u16 me_id, u16 ptr, u16 in_tpid, u16 out_tpid,
				      const u8 dscp_map[24], u8 ds_mode)
{
	u32 key = omci_ext_vlan_key(171, me_id), idx[2] = { 0, 0 }, conn = 0, lan;
	u32 ndir = ds_mode == 1 ? 1u : 2u;   /*@ DATA: 2 - (ds_mode == 1) @0x438b72 */
	s32 kind = 0;
	u32 pc[5];
	int rc;

	in_tpid = ev_tpid(in_tpid);     /*@ OMCID-FIX(tpid unset): an unset TPID (0) leaves the MIB for the hardware as 0x8100 */
	out_tpid = ev_tpid(out_tpid);
	for (u32 d = 0; d < ndir; d++) {
		u8 profile;
		rc = omci_api_ext_vlan_idx_get(ctx, key, (u8)d, &idx[d]);
		if (rc != 0)
			return rc;
		profile = omci_api_dscp_profile_create(ctx, dscp_map);
		if (profile < OMCID_DSCP_PROFILES)
			(void)omci_api_dscp_profile_add(ctx, profile);
		/* else stock prints "no more free dscp entries" and modifies with 255 (pointer unchanged) */
		rc = d == 0 ? ev_modify(ctx, idx[d], in_tpid, out_tpid, profile)
			    : ev_modify(ctx, idx[d], out_tpid, in_tpid, profile);
		if (rc != 0)
			return rc;   /* "Ext VLAN table modify failed" */
		ev_dscp_take(ctx, idx[d], profile);   /*@ OMCID-FIX(extvlan dscp ref) */
	}
	/*@ the parser: tpid[3] = the input TPID (DATA @0x438cb6-0x438cf2; CONFIRMED vs 4.5.0 parser_cfg_update) */
	memset(pc, 0, sizeof pc);
	if (omci_api_issue(ctx, OMCID_IOC_GPE_PARSER_CFG_GET, pc, (u32)sizeof pc) != 0)
		return OMCI_API_ERROR;   /* "Parser config update failed" */
	pc[3] = in_tpid;
	if (omci_api_issue(ctx, OMCID_IOC_GPE_PARSER_CFG_SET, pc, (u32)sizeof pc) != 0)
		return OMCI_API_ERROR;

	switch (assoc) {   /*@ the jump table @0x438d40 */
	case 0:
		rc = bp_resolve(ctx, ptr, &kind, &conn);
		if (rc != 0)
			return rc;
		conn &= 0xffu;
		break;
	case 1:
		kind = 2;
		rc = omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, ptr, &conn);
		if (rc != 0)
			return rc;
		break;
	case 5:
		rc = omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, ptr, &conn);
		if (rc != 0)
			return rc;
		kind = 1;
		break;
	case 6: {
		u32 ctp;
		rc = omci_mcast_map22_get(ptr, &ctp);   /*@ map 22 @0x438da8: MC GEM IWTP -> GEM CTP (multicast group) */
		if (rc == 0)   /*@ map 19 @0x438db8 = the QoS group's GEM CTP map (GPID << 16 | GPIX: the low half used) */
			rc = omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, ctp, &conn);
		if (rc != 0)
			return rc;
		conn &= 0xffffu;
		kind = 1;
		break;
	}
	case 2: case 3: case 4: case 10:
		if (assoc == 3) {
			conn = 4;   /*@ IP host: LAN index 4 (DATA @0x438d88) */
		} else {
			rc = assoc == 2 ? omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, ptr, &conn)
					: foreign_map_get(assoc == 4 ? 31u : 30u, ptr, &conn);
			if (rc != 0)
				return rc;
		}
		if (vmap_get(VM_EV_LAN, key, &lan) != OMCI_API_SUCCESS) {
			rc = vmap_explicit(VM_EV_LAN, key, conn);
			if (rc != 0)
				return rc;
		}
		break;
	default:
		return OMCI_API_ERROR;   /* 7, 8, 9: "Unsupported Association Type %u" */
	}

	if (assoc == 0)
		(void)vmap_remove(VM_EV_LAN, key);   /* (a bridge port's table holds no slot: one the placement gives back leaves its own) */
	/* the association moved: a LAN port it leaves names this table no longer */
	for (lan = 0; lan < EV_LANS; lan++)
		if (ev_lan_run[lan] == key && !(kind == 0 && lan == conn)) {
			rc = ev_lan_write(ctx, 0, lan, 0, 0, 0, 0, 0);
			if (rc != 0)
				return rc;
		}
	if (kind == 1) {
		rc = ev_gems_leave(ctx, key, &conn, 1);
		return rc != 0 ? rc : ev_gem_write(ctx, key, conn & 0xffffu, 1, (u8)idx[0], 1, ndir == 2u, (u8)idx[1]);
	}
	if (kind == 2) {
		u32 itp[8];
		rc = pm_itp_get(ctx, conn & 0xffffu, itp);
		if (rc != 0)
			return rc;   /* "pMapper at index %u get failed" */
		rc = ev_gems_leave(ctx, key, itp, 8);
		for (u32 i = 0; i < 8 && rc == 0; i++)
			if (itp[i] != 255)
				rc = ev_gem_write(ctx, key, itp[i], 1, (u8)idx[0], 1, ndir == 2u, (u8)idx[1]);
		if (rc != 0)
			return rc;
		return 0;
	}
	rc = ev_gems_leave(ctx, key, NULL, 0);
	if (rc != 0)
		return rc;
	if (kind == 0)
		return ev_lan_write(ctx, key, conn & 0xffffu, ds_mode != 1, (u8)idx[1], 1, (u8)idx[0], 1);
	return 0;
}

/*@ stock2 omci_api_ext_vlan_cfg_data_destroy @0x438fc0 — CORRECTED vs 4.5.0 (l.705-761): the US then DS entry unmapped and
 * deleted (an error returned), then the LAN map 41: absent -> 0; else the LAN port's ext-VLAN fields cleared and the map
 * entry dropped. (The GEM rows and a bridge-port LAN, never put in map 41, keep their stale index — stock.) */
static int ev_destroy(struct omci_ctx *ctx, u32 key, bool absent_lan_is_error)
{
	u32 idx, lan;
	int rc;
	for (u32 m = VM_EV_US; m <= VM_EV_DS; m++)
		if (vmap_get(m, key, &idx) == OMCI_API_SUCCESS) {
			(void)vmap_remove(m, key);
			rc = omci_api_ext_vlan_delete(ctx, idx);
			if (rc != 0)
				return rc;
		}
	for (lan = 0; lan < EV_LANS; lan++)
		if (ev_lan_run[lan] == key) {
			rc = ev_lan_write(ctx, 0, lan, 0, 0, 0, 0, 0);
			if (rc != 0)
				return rc;
		}
	rc = ev_gems_leave(ctx, key, NULL, 0);
	if (rc != 0)
		return rc;
	if (vmap_get(VM_EV_LAN, key, &lan) != OMCI_API_SUCCESS)
		return absent_lan_is_error ? OMCI_API_NOT_FOUND : 0;
	(void)vmap_remove(VM_EV_LAN, key);
	return 0;
}

int omci_api_ext_vlan_cfg_data_destroy(struct omci_ctx *ctx, u16 me_id)
{
	return ev_destroy(ctx, omci_ext_vlan_key(171, me_id), false);
}

/*@ stock2 tag_oper_table_entry_remove @0x439364 (string 0x484714) — CONFIRMED vs 4.5.0 (l.1190-1223): entry >= 64 -> -1;
 * the rule removed from the US entry and, unless DS mode 1, the DS entry. */
int omci_api_ext_vlan_tag_oper_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 entry, u8 ds_mode)
{
	u32 key = omci_ext_vlan_key(171, me_id);
	if (entry >= OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	for (u32 d = 0; d < (ds_mode == 1 ? 1u : 2u); d++) {
		int rc = omci_api_ext_vlan_rule_delete(ctx, key, (u8)d, entry);
		if (rc != 0)
			return rc;
	}
	return 0;
}

/*@ stock2 tag_oper_table_clear @0x439408 (string 0x4846dc) — CONFIRMED vs 4.5.0 (l.1225-1250): each direction's entry
 * (created on first use) cleared; an index error returned, a clear error ignored. */
int omci_api_ext_vlan_tag_oper_table_clear(struct omci_ctx *ctx, u16 me_id, u8 ds_mode)
{
	u32 key = omci_ext_vlan_key(171, me_id), idx;
	int rc = 0;
	for (u32 d = 0; d < (ds_mode == 1 ? 1u : 2u); d++) {
		rc = omci_api_ext_vlan_idx_get(ctx, key, (u8)d, &idx);
		if (rc != 0)
			return rc;
		(void)omci_api_ext_vlan_rule_clear(ctx, (u8)d, idx);
	}
	return rc;
}

/*@ stock2 0x446ba0 — SCE constants: common_ip_handling_en = (en != 0), meter_l2_only_enable = 1 (offsets 96 / 80, DWARF
 * gpe_sce_constants; W679 §2.4 confirmed, the second field is unconditional). */
int omci_api_sce_common_ip_handling(struct omci_ctx *ctx, u8 en)
{
	u32 sc[44];
	int rc;
	memset(sc, 0, sizeof sc);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sc, (u32)sizeof sc);
	if (rc != 0)
		return rc;
	sc[96 / 4] = en != 0;
	sc[80 / 4] = 1;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sc, (u32)sizeof sc);
}

/*@ ========================================================================================= ME 84 api ==
 * The forward-operation tables (DATA: 34 words each @0x48fc24 (OMCC versions with bit 0x380: 0xA0-A2 / 0xB0-B2) and
 * @0x48fcac (the others), chosen by `0x4334e8(api, 896)` @0x442a02): byte 0 = the op, bytes 1..2 = the TCI mask, byte 3 =
 * flags: bits 3/4 = ingress/egress filtering (swapped on an ANI-side port), bit 2 = untagged frames pass (clear ->
 * both untagged-drop bits set), bits 5/6/7 = pass_on_match / tagged_drop / tagged_pass of the filter header. */
static const u32 tf_ops_a[34] = {
	0x000000a4, 0x0100005c, 0x02000098, 0x030fff3c, 0x040fff38, 0x050fff0c, 0x060fff08, 0x07e0003c, 0x08e00038,
	0x09e0000c, 0x0ae00008, 0x0befff3c, 0x0cefff38, 0x0defff0c, 0x0eefff08, 0x0f0fff3c, 0x100fff38, 0x11e0003c,
	0x12e00038, 0x13efff3c, 0x14efff38, 0x150000b8, 0x160fff34, 0x170fff30, 0x18e00034, 0x19e00030, 0x1aefff34,
	0x1befff30, 0x1c0fff3c, 0x1d0fff38, 0x1ee0003c, 0x1fe00038, 0x20efff3c, 0x21efff38,
};
static const u32 tf_ops_b[34] = {
	0x000000a4, 0x0100005c, 0x02000098, 0x030fff34, 0x040fff30, 0x050fff0c, 0x060fff08, 0x07e00034, 0x08e00030,
	0x09e0000c, 0x0ae00008, 0x0befff34, 0x0cefff30, 0x0defff0c, 0x0eefff08, 0x0f0fff34, 0x100fff30, 0x11e00034,
	0x12e00030, 0x13efff34, 0x14efff30, 0x150000b0, 0x160fff34, 0x170fff30, 0x18e00034, 0x19e00030, 0x1aefff34,
	0x1befff30, 0x1c0fff3c, 0x1d0fff38, 0x1ee0003c, 0x1fe00038, 0x20efff3c, 0x21efff38,
};

/* the forward operation's TCI mask and flag byte from the table this file programs the filter with —
 * PURE, shared with the Service Map's placement reader (omcid_place.c port_takes), so both read one table. An op >= 34 reads
 * as op 0 (as the update does). flags: may be NULL */ /*@ W998 (G5, TASKS #672) */
u16 omcid_tf_op_mask(u8 fwd_op, u32 omcc_mask, u8 *flags)
{
	const u32 *ops = (omcc_mask & 0x380u) ? tf_ops_a : tf_ops_b;
	u32 w = ops[fwd_op < 34 ? fwd_op : 0];
	if (flags)
		*flags = (u8)(w & 0xffu);
	return (u16)((w >> 8) & 0xffffu);
}

/*@ stock2 omci_api_vlan_tagging_filter_data_update @0x44293c (string 0x48fbf8) — D6 args (api, me_id, tci list, count,
 * fwd_op) CONFIRMED against ME 84 me_update @0x424bcc (W723 §2.2, re-read here). CORRECTED vs 4.5.0 (l.19-140): a CHANGE
 * of filter is DELETE + CREATE (the driver's SET/GET are never used — W723 §1.3), the op tables are 7.5.1's (34 ops, two
 * tables by OMCC version), the bridge-port row gets both directions, the ANI-side swap and the untagged-drop pair.
 * Kept faithful (W723 §4, the GPE semantics a correct replacement needs are not decoded): count 0 -> return 0 with NO
 * ioctl — the previous filter stays programmed while the MIB says empty (#556's VID 111); see the report. */
int omci_api_vlan_tagging_filter_data_update(struct omci_ctx *ctx, u16 me_id, const u8 *tci_be, u8 count, u8 fwd_op,
					     u32 omcc_mask)
{
	struct gpe_tagging_filter_create c;
	struct gpe_table_entry e;
	u32 bp, old, dir, flags;
	u16 mask;
	u8 fl;
	int rc;

	if (count == 0)
		return 0;                           /*@ @0x442990 */
	if (count >= 13)
		return OMCI_API_ERROR;              /*@ @0x442998: -1 */
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return -2;                          /*@ "MAPPER_MACBRIDGEPORT_MEID_TO_IDX: can't find" -> -2 (@0x4429c4) */
	rc = vmap_get(VM_TFILTER, me_id, &old);
	if (rc == OMCI_API_SUCCESS) {           /*@ the old filter deleted first (@0x4429d2-0x4429f2) */
		u32 w = old;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TAGGING_FILTER_DELETE, &w, (u32)sizeof w);
		if (rc != 0)
			return rc;
		(void)vmap_remove(VM_TFILTER, me_id);
	}
	mask = omcid_tf_op_mask(fwd_op, omcc_mask, &fl);   /* the table by OMCC version, an op >= 34 as op 0 */
	memset(&c, 0, sizeof c);
	c.count = count;
	for (u32 k = 0; k < count; k++)
		c.tci[k] = mask & ((u32)tci_be[2 * k] << 8 | tci_be[2 * k + 1]);
	c.tci_mask = mask;
	flags = fl;
	c.pass_on_match = (flags >> 5) & 1u;
	c.tagged_drop = (flags >> 6) & 1u;
	c.tagged_pass = flags >> 7;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_TAGGING_FILTER_CREATE, &c, (u32)sizeof c);
	if (rc != 0)
		return rc;                          /* "VLAN tagging filter create failed, ret=%d" — the old one is gone */
	rc = vmap_explicit(VM_TFILTER, me_id, c.index);
	if (rc != 0)
		return rc;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp & 0xffffu, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return -6;
	dir = (flags >> 3) & 3u;
	if (gte_get(&e, BP_TP_TYPE) & 2u)      /*@ an ANI-side port: ingress <-> egress (@0x442afc-0x442b20) */
		dir = (dir >> 1) | ((dir & 1u) << 1);
	gte_set(&e, BP_INGRESS_UNTAGGED_DROP, (flags & 4u) ? 0u : 1u);
	gte_set(&e, BP_EGRESS_UNTAGGED_DROP, (flags & 4u) ? 0u : 1u);
	if (dir & 1u) {
		gte_set(&e, BP_TAGGING_FILTER_INGRESS, c.index);
		gte_set(&e, BP_TAGGING_INGRESS_EN, 1);
	} else {
		gte_set(&e, BP_TAGGING_INGRESS_EN, 0);
	}
	if (dir & 2u) {
		gte_set(&e, BP_TAGGING_FILTER_EGRESS, c.index);
		gte_set(&e, BP_TAGGING_EGRESS_EN, 1);
	} else {
		gte_set(&e, BP_TAGGING_EGRESS_EN, 0);
	}
	if (omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return -7;
	return 0;
}

/*@ stock2 omci_api_vlan_tagging_filter_data_destroy @0x442c04 — CONFIRMED vs 4.5.0 (l.142-226) in shape: the bridge-port
 * row's ingress/egress filter enables cleared (a map miss skips it; read error -3, write error -4), then the mapped filter
 * DELETEd and unmapped; no filter -> 0; an unmap error -> -7.
 * OMCID-FIX(bridge port row keeps other programming) — who owns a field clears it: every field of the row the update above
 * writes (both filter indexes, both enables, the untagged-drop pair) goes back to a port's without ME 84 (a fresh row's: 0).
 * stock2 clears the two enables only, and its next ME 47 update wrote a fresh row, which cleared the untagged-drop pair; ours
 * keeps every field another ME owns across that update (omcid_api_bridge.c bp_update_owned), so the pair the OLT's ME 84 set
 * stayed after the OLT deleted the filter: the port dropped untagged frames both ways for good (the r684 review's LATER-2;
 * t_place_bp_filter84_gone). */
int omci_api_vlan_tagging_filter_data_destroy(struct omci_ctx *ctx, u16 me_id)
{
	struct gpe_table_entry e;
	u32 bp, idx;
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) == OMCI_API_SUCCESS) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp & 0xffffu, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
			return -3;
		gte_set(&e, BP_TAGGING_INGRESS_EN, 0);
		gte_set(&e, BP_TAGGING_EGRESS_EN, 0);
		gte_set(&e, BP_TAGGING_FILTER_INGRESS, 0);
		gte_set(&e, BP_TAGGING_FILTER_EGRESS, 0);
		gte_set(&e, BP_INGRESS_UNTAGGED_DROP, 0);
		gte_set(&e, BP_EGRESS_UNTAGGED_DROP, 0);
		if (omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
			return -4;
	}
	if (vmap_get(VM_TFILTER, me_id, &idx) != OMCI_API_SUCCESS)
		return 0;
	{
		u32 w = idx;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TAGGING_FILTER_DELETE, &w, (u32)sizeof w);
		if (rc != 0)
			return rc;
	}
	return vmap_remove(VM_TFILTER, me_id) == OMCI_API_SUCCESS ? 0 : -7;
}

/* ========================================================================================= ME 78 api ==
 * The three rule builders (stock2 0x442d10 / 0x442e24 / 0x442fb0) — CORRECTED vs 4.5.0 (l.19-170, which memset a fresh
 * struct): 7.5.1 GETs the entry (invalid -> -1) and modifies it in place: num_valid_rules, both TPIDs 0x8100, the DSCP
 * pointer 0, and ORs its rule/treatment bits over whatever the entry held (a stock quirk kept: bits of an earlier mode
 * survive a mode change). No valid bit is set in the rule or treatment words (stock neither). */
static int ev78_get(struct omci_ctx *ctx, u32 idx, struct gpe_ext_vlan_buf *b, u16 num)
{
	int rc = ev_get(ctx, idx, b);
	if (rc != 0)
		return rc;
	if (!(b->evt[1] >> 31))
		return OMCI_API_ERROR;
	b->num_valid_rules = num;
	b->evt[0] = 0x81008100u;
	b->evt[1] &= ~7u;
	return 0;
}

/* treatment (T0, T1) "add one tag = tci": tagb 15, tagb TPID/VID 0; taga TPID 4, VID tci & 0xfff, prio tci >> 13 */
static void ev78_add_tag(struct gpe_ext_vlan_buf *b, u32 i, u16 tci, bool outer_not_generate)
{
	b->treat[i][0] = (b->treat[i][0] & ~(7u << 17) & 0xfffe000fu & ~0xfu) | 15u;
	b->treat[i][1] |= 1u << 26;                                  /* inner_not_generate */
	if (outer_not_generate)
		b->treat[i][1] |= 1u << 25;
	else
		b->treat[i][1] &= ~(1u << 25);
	b->treat[i][1] &= ~(1u << 24);                               /* discard 0 */
	b->treat[i][1] = (b->treat[i][1] & ~(7u << 17)) | (4u << 17);
	b->treat[i][1] = (b->treat[i][1] & 0xfffe000fu) | ((u32)(tci & 0xfffu) << 4);
	b->treat[i][1] = (b->treat[i][1] & ~0xfu) | ((u32)tci >> 13);
}

static int ev78_us_mode_1(struct omci_ctx *ctx, u32 idx, u16 tci)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev78_get(ctx, idx, &b, 1);
	if (rc != 0)
		return rc;
	b.rule[0][0] |= 1u | 2u;          /* zero_enable | one_enable */
	b.rule[0][1] |= 1u << 29;         /* def */
	ev78_add_tag(&b, 0, tci, true);
	return ev_set(ctx, &b);
}

static int ev78_us_mode_2(struct omci_ctx *ctx, u32 idx, u16 tci)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev78_get(ctx, idx, &b, 2);
	if (rc != 0)
		return rc;
	b.rule[0][0] |= 1u;               /* untagged */
	b.rule[0][1] |= 1u << 29;
	ev78_add_tag(&b, 0, tci, true);
	b.rule[1][0] |= 2u;               /* single tagged: the tag kept (outer generated), a new one added */
	b.rule[1][1] |= 1u << 29;
	ev78_add_tag(&b, 1, tci, false);
	return ev_set(ctx, &b);
}

static int ev78_ds_mode_1(struct omci_ctx *ctx, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev78_get(ctx, idx, &b, 3);
	if (rc != 0)
		return rc;
	b.rule[0][0] |= 1u;  b.rule[0][1] |= 1u << 29;
	b.rule[1][0] |= 2u;  b.rule[1][1] |= 1u << 29;
	b.rule[2][0] |= 4u;  b.rule[2][1] |= 1u << 29;
	for (u32 i = 0; i < 3; i++) {
		b.treat[i][0] |= 15u;                               /* tagb 15 */
		b.treat[i][1] |= 15u;                               /* taga 15 */
		b.treat[i][1] |= (i < 2 ? (1u << 26) : 0u) | (1u << 25);
		if (i == 2)
			b.treat[i][1] &= ~(1u << 26);                   /* double tagged: the inner tag generated */
	}
	return ev_set(ctx, &b);
}

/*@ stock2 omci_api_vlan_tagging_operation_conf_data_update @0x4430dc (string 0x48fde8) — D6 args (api, me_id, us_mode,
 * us_tci, ds_mode, assoc, ptr) CONFIRMED against ME 78 me_update @0x424ef8 (data[0], data[1..2], data[3], data[4],
 * data[5..6]). CORRECTED vs 4.5.0 (l.282-460: own rule groups at fixed pointers + MC N+1 entries): 7.5.1 uses the ext-VLAN
 * entries of key 0x004e0000 | me_id (maps 39/40, created on first use) and the 7.5.1 association table: 0 and 10 -> the
 * PPTP UNI map with the ME's OWN id (not the pointer — kept, see the report), 1 -> LAN 4, 3 -> the bridge port's kind,
 * 4 -> the xDSL map (own id), 11 -> the VEIP map (own id), others nothing. Quirks kept: a US-mode error is overwritten by
 * a successful DS step; the GEM path also runs for a bridge port whose TP is a p-mapper (its index taken as a gpix). */
int omci_api_vlan_tagging_operation_conf_data_update(struct omci_ctx *ctx, u16 me_id, u8 us_mode, u16 us_tci,
						     u8 ds_mode, u8 assoc, u16 ptr)
{
	u32 key = omci_ext_vlan_key(78, me_id), us = 0, ds = 0, lan = 0xffffffffu, gpix = 0xffffffffu, tmp;
	int rc = 0;

	if (us_mode != 0) {
		if (omci_api_ext_vlan_idx_get(ctx, key, 0, &us) != 0)
			return OMCI_API_ERROR;          /*@ the same "ExtVLAN index get failed" exit -> -1 (@0x44316c -> 0x4431a8) */
		if (us_mode == 1)
			rc = ev78_us_mode_1(ctx, us, us_tci);
		else if (us_mode == 2)
			rc = ev78_us_mode_2(ctx, us, us_tci);
	}
	if (ds_mode != 0) {
		if (omci_api_ext_vlan_idx_get(ctx, key, 1, &ds) != 0)
			return OMCI_API_ERROR;          /* "ExtVLAN index get failed" -> -1 */
		rc = ds_mode == 1 ? ev78_ds_mode_1(ctx, ds) : 0;
	}
	switch (assoc) {                             /*@ the jump table @0x443208 */
	case 0: case 10:
		if (omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &lan) != OMCI_API_SUCCESS)
			return OMCI_API_NOT_FOUND;
		rc = 0;                                  /*@ `li s0,0` @0x443232: the mode steps' result dropped */
		break;
	case 4: case 11:
		if (foreign_map_get(assoc == 4 ? 31u : 30u, me_id, &tmp) != OMCI_API_SUCCESS)
			return OMCI_API_NOT_FOUND;
		lan = tmp;
		rc = 0;
		break;
	case 1:
		lan = 4;
		break;
	case 3: {
		s32 kind;
		u32 conn;
		rc = bp_resolve(ctx, ptr, &kind, &conn);
		if (rc != 0)
			return rc;
		if (kind == 0)
			lan = conn;
		else
			gpix = conn;
		rc = 0;
		break;
	}
	default:
		break;
	}
	/*@ OMCID-FIX(ds idx uninit) twin: a mode left 0 leaves stock's index slot unwritten (stack); its field is written with
	 * enable 0 — ours writes index 0 there. */
	if (lan != 0xffffffffu) {
		rc = ev_lan_write(ctx, key, lan & 0xffffu, ds_mode != 0, (u8)ds, us_mode != 0, (u8)us, 1);
		if (rc != 0)
			return rc;
		if (vmap_get(VM_EV_LAN, key, &tmp) != OMCI_API_SUCCESS) {
			rc = vmap_explicit(VM_EV_LAN, key, lan);
			if (rc != 0)
				return rc;
		}
	}
	if (gpix != 0xffffffffu) {
		return ev_gem_write(ctx, key, gpix & 0xffffu, us_mode != 0, (u8)us, 1, ds_mode != 0, (u8)ds);
	}
	return rc;
}

/*@ stock2 omci_api_vlan_tagging_operation_conf_data_destroy @0x443320 — the ME 171 destroy with key 0x004e0000 | me_id,
 * except an absent LAN mapping returns the map's -2 (logged by the caller; the Delete still succeeds — quirk kept). */
int omci_api_vlan_tagging_operation_conf_data_destroy(struct omci_ctx *ctx, u16 me_id)
{
	return ev_destroy(ctx, omci_ext_vlan_key(78, me_id), true);
}

