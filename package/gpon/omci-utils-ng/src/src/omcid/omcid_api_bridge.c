/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_api_bridge.c — the MAC-bridge group's omci_api layer (PURE tier, host + mips) — TASKS #375 handler group 2.
 *
 * Copies omcid_api_gem.c (group 1): each function builds the driver data and reaches /dev/onu0 ONLY through
 * omci_api_issue -> ctx->dev_issue (daemon: dev_ctl; test: the capture shim). Everything here is a read-modify-write of
 * one GPE table row through the generic TABLE_ENTRY_GET/SET pair (SPEC_ioctl_abi.md §3), plus AGING_TIME_SET.
 *
 * D6 (brief): every body below was re-derived from STOCK2's shipped omcid (md5 5a40144b, MIPS16e, base 0x400000;
 * `port_scoping/scripts/mips16_dis.py`), anchored by its __FUNCTION__ / DBG strings (stock2 VA cited at each function) and
 * compared with the 4.5.0 source (external_repos/MrLenin_8311-lantiq-firmware/omcid/gpon_omci_api-4.5.0/src/me/
 * omci_api_mac_bridge_*.c, omci_api_dot1p_mapper.c, omci_api_table_access.c). Each function carries CONFIRMED (stock2 ==
 * 4.5.0), CORRECTED (stock2 differs from 4.5.0 — stock2 followed), or OMCID-FIX (a stock2 defect we do not copy).
 * Table fields are {data word, shift, mask} from OUR mod_onu DWARF (omcid.h); every one was cross-checked against the
 * byte/shift stock2 uses at the cited site.
 *
 * The mapper lives here too (the bridge group is its first user; group 1's GEM-IWTP now feeds it): it is the daemon's
 * own ME-id <-> driver-index bookkeeping (no ioctl), shaped like 4.5.0 omci_api_mapper.c.
 */
#include "omcid.h"
#include "omcid_place.h"   /*@ TASKS #672 R1: the LAN owner (W973) */
#include "omcid_overlay.h" /*@ TV281: a LOCAL TP-6 port's destroy (OMCID-FIX(mc implicit port unlisted)) */
#include "omcid_qos.h"   /* the QoS group's TD records + meter calls the bridge-port meter legs use */
#include "omcid_uni.h"   /* the UNI group's LAN-port table helpers + the tp 4/7/11 legs */ /*@ TASKS #375 */
#include "omcid_mcast.h" /* map 22 (multicast GEM IWTP -> CTP) for the TP type 6 leg */
#include "omcid_misc.h"  /*@ omci_api_mac_mc_port_modify (stock2 @0x444238) for the well-known MAC entries */
#include "base/base.h"
#include <string.h>

/* ================================================================================================ the mapper == */
static struct omci_map *map_of(struct omci_ctx *ctx, enum omci_map_type t)
{
	if (!ctx || (u32)t >= OMCI_MAP_TYPES)
		return NULL;
	return &ctx->api.map[t];
}

/*@ the index range of each map (DATA: 4.5.0 omci_api_mapper.c m_entry[]: MACBRIDGE 0..ONU_GPE_MAX_BRIDGES-1,
 * MACBRIDGEPORT 0..capability.max_bridge_port-1, DOT1PMAPPER 0..ONU_GPE_PMAPPER_TABLE_SIZE-1, GEMITP->GPIX 0..0xffff).
 * The other types are filled by explicit maps from later groups; their range is the generic 0..0xffff.
 * MACBRIDGEPORT (stock2 0x4344d0, the range hook of the "MAC Bridge Port -> IDX" mapper entry @0x4a2c60, which the
 * mapper init calls through the entry): `lw v0,5188(a0); addiu v0,-1; sw v0,20(a1)` — the index maximum is
 * FIO_GPE_CAPABILITY_GET's max_bridge_port (api+5188 = capability word 4, stored by omci_api_init) minus 1, read from
 * the driver, not a constant.
 * DATA: our driver answers 88 (drv_onu_gpe.c, 7.5.1 @0x2a548), so the range is 0..87; a capability of 0 wraps to
 * 0xffffffff in both daemons (unsigned). Until 2026-10-15 ours used our driver's compile-time 126 (0..125). */
static u32 map_max_idx(const struct omci_ctx *ctx, enum omci_map_type t)
{
	switch (t) {
	case OMCI_MAP_MACBRIDGE:     return OMCID_GPE_MAX_BRIDGES - 1u;
	case OMCI_MAP_MACBRIDGEPORT: return ctx->run.cap[OMCID_CAP_MAX_BRIDGE_PORT] - 1u;
	case OMCI_MAP_DOT1PMAPPER:   return OMCID_GPE_PMAPPER_TABLE_SIZE - 1u;
	case OMCI_MAP_TRAFFDESCR:    return 0x20u;   /*@ QoS group: stock2 mapper table @0x492b20, type 24 idx 0..0x20 (4.5.0 0..32) */
	default:                     return 0xffffu;
	}
}

static int map_find_id(const struct omci_map *m, u32 id)
{
	for (u32 i = 0; i < m->n; i++)
		if (m->id[i] == id)
			return (int)i;
	return -1;
}

static int map_find_idx(const struct omci_map *m, u32 idx)
{
	for (u32 i = 0; i < m->n; i++)
		if (m->idx[i] == idx)
			return (int)i;
	return -1;
}

static int map_add(struct omci_map *m, u32 id, u32 idx)
{
	if (m->n >= OMCID_MAP_CAP)
		return OMCI_API_ERROR;
	m->id[m->n] = id;
	m->idx[m->n] = idx;
	m->n++;
	return OMCI_API_SUCCESS;
}

static void map_drop(struct omci_map *m, u32 pos)
{
	m->n--;
	m->id[pos] = m->id[m->n];
	m->idx[pos] = m->idx[m->n];
}

int omci_map_index_get(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 *idx)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;   /* DATA: 4.5.0 index_get "is not found" -> OMCI_API_NOT_FOUND */
	*idx = m->idx[pos];
	return OMCI_API_SUCCESS;
}

int omci_map_id_get(struct omci_ctx *ctx, enum omci_map_type t, u32 *id, u32 idx)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_idx(m, idx);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	*id = m->id[pos];
	return OMCI_API_SUCCESS;
}

/* DATA (4.5.0 id_map + free_key_find): an id already mapped is an error; the index is the LOWEST free one. */
int omci_map_id_map(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 *idx)
{
	struct omci_map *m = map_of(ctx, t);
	u32 max;
	if (!m || map_find_id(m, id) >= 0)
		return OMCI_API_ERROR;
	max = map_max_idx(ctx, t);
	for (u32 v = 0; v <= max; v++)
		if (map_find_idx(m, v) < 0) {
			if (map_add(m, id, v) != OMCI_API_SUCCESS)
				return OMCI_API_ERROR;
			*idx = v;
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_ERROR;           /* no free index (4.5.0 "No free key") */
}

/* DATA (4.5.0 explicit_map): both keys must be free and the index in range. */
int omci_map_explicit(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 idx)
{
	struct omci_map *m = map_of(ctx, t);
	if (!m || idx > map_max_idx(ctx, t) || map_find_id(m, id) >= 0 || map_find_idx(m, idx) >= 0)
		return OMCI_API_ERROR;
	return map_add(m, id, idx);
}

int omci_map_id_remove(struct omci_ctx *ctx, enum omci_map_type t, u32 id)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	map_drop(m, (u32)pos);
	return OMCI_API_SUCCESS;
}

int omci_map_index_remove(struct omci_ctx *ctx, enum omci_map_type t, u32 idx)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_idx(m, idx);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	map_drop(m, (u32)pos);
	return OMCI_API_SUCCESS;
}

void omci_api_mapper_reset(struct omci_ctx *ctx)
{
	if (ctx)
		memset(&ctx->api, 0, sizeof ctx->api);
}

/* ===================================================================================== generic table access == */
/*@ the exchange length of a table-entry call: the 16-byte entry header + the table's data size (DATA: stock2 table_read
 * `addiu v0,16` @0x444116 on its size argument, table_write `addiu v1,16` @0x4441a8) — the driver copies min(length,
 * size_in) bytes (7.5.1 dispatcher 0x4bf34), so this is what reaches it. Bounded by the entry (ours). */
static u32 table_xlen(u32 size)
{
	return size <= (u32)sizeof(struct gpe_table_entry) - 16u ? 16u + size : (u32)sizeof(struct gpe_table_entry);
}

/*@ DATA (stock2 table_read @0x4440c0, = 4.5.0 table_access.c l.29-51): the entry is cleared, id/index set, instance
 * = 1 for a PE table (id >= 64) else 0, then FIO_GPE_TABLE_ENTRY_GET (0xc0540501) with length 16 + size. stock2 clears
 * only `size` bytes (memset @0x4440d0); we clear the whole 84-B entry (every byte the driver can read is defined). */
int omci_api_table_read(struct omci_ctx *ctx, u32 id, u32 idx, u32 size, struct gpe_table_entry *e)
{
	memset(e, 0, sizeof *e);
	e->id = id;
	e->instance = id >= OMCID_GPE_PE_TABLE_MIN ? 1u : 0u;
	e->index = idx;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TABLE_ENTRY_GET, e, table_xlen(size));
}

/*@ DATA (stock2 table_write @0x444174, = 4.5.0 l.53-71): instance = 0x3F for a PE table else 0, then
 * FIO_GPE_TABLE_ENTRY_SET (0x80540500) with length 16 + size; id/index come from the entry (normally the preceding
 * table_read). */
int omci_api_table_write(struct omci_ctx *ctx, u32 size, struct gpe_table_entry *e)
{
	e->instance = e->id >= OMCID_GPE_PE_TABLE_MIN ? 0x3Fu : 0u;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TABLE_ENTRY_SET, e, table_xlen(size));
}

/* ============================================================ the well-known multicast forwarding entries == */
/*@ stock2 omci_api_bridge_init @0x4445c0 (0x444608-0x44475c) DELETES, and omci_api_bridge_flooding_modify @0x444314
 * (0x44445e-0x444572) ADDS for the slot it just enabled, the same three sets of link-local multicast entries (DATA: the
 * .rodata tables below, read from stock2's file at the cited VAs; the loop bounds are the literal-pool words
 * @0x44476c/0x444770 IPv4, @0x444788/0x44478c IPv6, @0x444798/0x44479c MAC, + the three single MACs @0x4447a0-0x4447a8;
 * flooding_modify's pool @0x444594-0x4445bc names the same addresses). INFERENCE: the control groups (all-hosts /
 * all-routers / IGMPv3 / OSPF / RIP / PIM / NTP; ff02::1/2/5/6/9/a/16; 802.1D reserved / NetBIOS / IPX MACs) that must
 * reach every flooded bridge port whatever IGMP snooping decides. */

/*@ FIO_GPE_SHORT_FWD_DELETE (abi751 GPE_TABLE nr 17, _IOW gpe_table_entry 84 B) — stock2 literal @0x444774 / @0x444060;
 * stock2 passes dev_ctl length 32 (`li v0,32` @0x444658 / @0x443ffc): the 16-B header + the 16-B short-fwd row. */
#define OMCID_IOC_GPE_SHORT_FWD_DELETE          0x80540511u
/*@ FIO_GPE_LONG_FWD_DELETE (abi751 nr 14, _IOW 48 B: the gpe_table_entry prefix — instance = bridge index, data word 4..7 =
 * the IPv6 address; our drv_onu_gpe.c gpe_long_fwd_delete) — stock2 literal @0x444790, length 48 (`li v0,48` @0x4446d2) */
#define OMCID_IOC_GPE_LONG_FWD_DELETE           0x8030050eu
/*@ FIO_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY (abi751 nr 46, _IOW 28 B gpe_ipv4_mc_port_modify) — stock2 literal @0x444300 */
#define OMCID_IOC_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY 0x801c052eu
/*@ FIO_GPE_LONG_FWD_IPV6_MC_PORT_MODIFY (abi751 nr 56, _IOW 36 B) — stock2 literal @0x4445a4, length 36 (`li v0,36` @0x4444bc) */
#define OMCID_IOC_GPE_LONG_FWD_IPV6_MC_PORT_MODIFY  0x80240538u
#define OMCID_SZ_SHORT_FWD_DELETE   32u
#define OMCID_SZ_LONG_FWD_DELETE    48u
#define OMCID_SZ_IPV4_MC_PORT_MOD   28u
#define OMCID_SZ_IPV6_MC_PORT_MOD   36u

/*@ gpe_ipv4_mc_port_modify (DATA: struct_offset --dump, 28 B: dir@0 bridge_index@4 port_map_index@8 port_add@0xc fid@0x10
 * igmp@0x14 ip@0x18) */
struct gpe_ipv4_mc_port_modify {
	u32 dir;
	u32 bridge_index;
	u32 port_map_index;
	u32 port_add;
	u32 fid;
	u32 igmp;
	u8  ip[4];
};
/*@ the 36-B IPv6 port modify (no DWARF struct on our side; our drv_onu_gpe.c gpe_long_fwd_ipv6_mc_port_modify reads
 * b[0] (stock2 fills it with the table's 17th byte), bridge_index @4, port_map_index @8, fid @0xc, igmp @0x10, the
 * address @0x14) */
struct gpe_ipv6_mc_port_modify {
	u32 dir;
	u32 bridge_index;
	u32 port_map_index;
	u32 fid;
	u32 igmp;
	u8  ip[16];
};

/*@ stock2 .rodata @0x490bb0..0x490c00: 16 x {IPv4 address, the `dir` byte flooding_modify passes (`lbu v0,0(s1)` @0x444474)}
 * (generated from stock2's file, never hand-typed) */
static const u8 wk_ipv4[16][5] = {
	{ 0xe0, 0x00, 0x00, 0x01, 0x01 },   /*@ @0x490bb0 */
	{ 0xe0, 0x00, 0x00, 0x02, 0x02 },   /*@ @0x490bb5 */
	{ 0xe0, 0x00, 0x00, 0x16, 0x01 },   /*@ @0x490bba */
	{ 0xe0, 0x00, 0x00, 0x16, 0x02 },   /*@ @0x490bbf */
	{ 0xe0, 0x00, 0x00, 0x04, 0x01 },   /*@ @0x490bc4 */
	{ 0xe0, 0x00, 0x00, 0x04, 0x02 },   /*@ @0x490bc9 */
	{ 0xe0, 0x00, 0x00, 0x05, 0x01 },   /*@ @0x490bce */
	{ 0xe0, 0x00, 0x00, 0x05, 0x02 },   /*@ @0x490bd3 */
	{ 0xe0, 0x00, 0x00, 0x06, 0x01 },   /*@ @0x490bd8 */
	{ 0xe0, 0x00, 0x00, 0x06, 0x02 },   /*@ @0x490bdd */
	{ 0xe0, 0x00, 0x00, 0x09, 0x01 },   /*@ @0x490be2 */
	{ 0xe0, 0x00, 0x00, 0x09, 0x02 },   /*@ @0x490be7 */
	{ 0xe0, 0x00, 0x00, 0x0d, 0x01 },   /*@ @0x490bec */
	{ 0xe0, 0x00, 0x00, 0x0d, 0x02 },   /*@ @0x490bf1 */
	{ 0xe0, 0x00, 0x01, 0x01, 0x01 },   /*@ @0x490bf6 */
	{ 0xe0, 0x00, 0x01, 0x01, 0x02 },   /*@ @0x490bfb */
};
/*@ stock2 .rodata @0x490ad8..0x490bb0: 12 x {IPv6 address, `dir` (`lbu v1,16(s1)` @0x444494), an unread byte} */
static const u8 wk_ipv6[12][18] = {
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00 },   /*@ @0x490ad8 */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x00 },   /*@ @0x490aea */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00 },   /*@ @0x490afc */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00 },   /*@ @0x490b0e */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00 },   /*@ @0x490b20 */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00 },   /*@ @0x490b32 */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00 },   /*@ @0x490b44 */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00 },   /*@ @0x490b56 */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00 },   /*@ @0x490b68 */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00 },   /*@ @0x490b7a */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x02, 0x00 },   /*@ @0x490b8c */
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x01, 0x00 },   /*@ @0x490b9e */
};
/*@ the six MACs in stock2's call order (both functions): the loop over @0x490c0c..0x490c1e, then @0x490c20, @0x490c00,
 * @0x490c06 (pool words @0x4447a0-0x4447a8 / @0x4445b4-0x4445bc) */
static const u8 wk_mac[6][6] = {
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x00 },   /*@ @0x490c0c */
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x03 },   /*@ @0x490c12 */
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x0e },   /*@ @0x490c18 */
	{ 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 },   /*@ @0x490c20 */
	{ 0x09, 0x00, 0x1b, 0xff, 0xff, 0xff },   /*@ @0x490c00 */
	{ 0x09, 0x00, 0x4e, 0x00, 0x00, 0x02 },   /*@ @0x490c06 */
};

/*@ stock2 @0x443f8c (MAC MC entry delete): an 84-B entry cleared (memset @0x443f9a), the short-fwd MAC row's key filled —
 * mac_address_low = mac[2..5] (sw entry+16 @0x443fca), mac_address_high = mac[0..1] (sh entry+22 @0x443faa),
 * bridge_index = bridge & 7 (sb entry+20 @0x443fde, key_code 0), entry byte 25 |= 0x20 (unused3 = 1, @0x444002), entry
 * byte 27 = 0x81 (`li 127; neg` @0x443fec: zero_port_map_indicator + bridge_port_index 1) — FIO_GPE_SHORT_FWD_DELETE,
 * length 32; returns dev_ctl's code (the caller ignores it). */
static int wk_mac_delete(struct omci_ctx *ctx, u32 bridge_idx, const u8 mac[6])
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.data[0] = (u32)mac[2] << 24 | (u32)mac[3] << 16 | (u32)mac[4] << 8 | mac[5];
	e.data[1] = (bridge_idx & 7u) << 24 | (u32)mac[0] << 8 | mac[1];
	e.data[2] = 0x00200081u;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_DELETE, &e, OMCID_SZ_SHORT_FWD_DELETE);
}

/*@ stock2 omci_api_bridge_init @0x4445c0, 0x444608-0x44475c (after the bridge row's table_write @0x444600, whose code it
 * returns): for each IPv4 address an 84-B entry cleared (memset @0x444614), ip_address = the 4 bytes (sw entry+16
 * @0x444638), entry byte 20 = (bridge & 7) | 0x40 (key_code 4 + bridge_index, sb @0x444644), byte 27 = 0x81 (sb
 * @0x44464c) -> FIO_GPE_SHORT_FWD_DELETE length 32; for each IPv6 address a 48-B entry cleared (@0x4446b4), instance =
 * bridge (zeb, sw entry+4 @0x4446c4), the address at entry+32 (memcpy @0x4446c0) -> FIO_GPE_LONG_FWD_DELETE length 48;
 * then the six MACs through @0x443f8c. Every return code is ignored (only a debug print depends on it). Each IPv4
 * address appears twice in the table (dir 1 / 2), so stock2 deletes it twice — copied. */
static void wk_entries_delete(struct omci_ctx *ctx, u32 bridge_idx)
{
	struct gpe_table_entry e;
	for (u32 i = 0; i < 16u; i++) {
		memset(&e, 0, sizeof e);
		e.data[0] = (u32)wk_ipv4[i][0] << 24 | (u32)wk_ipv4[i][1] << 16 | (u32)wk_ipv4[i][2] << 8 | wk_ipv4[i][3];
		e.data[1] = ((bridge_idx & 7u) | 0x40u) << 24;
		e.data[2] = 0x81u;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_DELETE, &e, OMCID_SZ_SHORT_FWD_DELETE);
	}
	for (u32 i = 0; i < 12u; i++) {
		memset(&e, 0, sizeof e);
		e.instance = bridge_idx & 0xffu;
		memcpy(&e.data[4], wk_ipv6[i], 16);
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_LONG_FWD_DELETE, &e, OMCID_SZ_LONG_FWD_DELETE);
	}
	for (u32 i = 0; i < 6u; i++)
		(void)wk_mac_delete(ctx, bridge_idx & 0xffu, wk_mac[i]);
}

/*@ stock2 @0x444278 (IPv4 MC port-map modify): {dir (arg 6), bridge (zeb), port_map_index = slot (zeb), port_add (zeb),
 * fid 0 (`li a0,0; sw a0,48(sp)`), igmp (arg 5), ip[4] (memcpy 4 B @0x4442a0)} -> FIO_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY,
 * length 28 (`li v0,28` @0x4442a6); returns dev_ctl's code. */
static int wk_ipv4_port_modify(struct omci_ctx *ctx, u32 bridge_idx, u32 slot, u32 port_add, u32 igmp, u32 dir,
			       const u8 ip[4])
{
	struct gpe_ipv4_mc_port_modify m;
	memset(&m, 0, sizeof m);
	m.dir = dir & 0xffu;
	m.bridge_index = bridge_idx & 0xffu;
	m.port_map_index = slot & 0xffu;
	m.port_add = port_add & 0xffu;
	m.fid = 0;
	m.igmp = igmp & 0xffu;
	memcpy(m.ip, ip, 4);
	return omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY, &m, OMCID_SZ_IPV4_MC_PORT_MOD);
}

/*@ stock2 omci_api_bridge_flooding_modify @0x444314, 0x44445e-0x444572 (after the bridge row's table_write @0x444456,
 * whose code it returns): for the slot it just enabled, the 16 IPv4 entries through @0x444278 (bridge zeb, slot,
 * port_add 1, igmp 0, dir = the table's 5th byte), the 12 IPv6 entries inline ({dir = byte 16, bridge, slot, fid 0,
 * igmp 0, address} -> FIO_GPE_LONG_FWD_IPV6_MC_PORT_MODIFY length 36, @0x444492-0x4444c4), then the six MACs through
 * @0x444238 (bridge, slot, port_add 1, igmp 0). Every return code is ignored. */
static void wk_entries_add(struct omci_ctx *ctx, u32 bridge_idx, u32 slot)
{
	struct gpe_ipv6_mc_port_modify m6;
	for (u32 i = 0; i < 16u; i++)
		(void)wk_ipv4_port_modify(ctx, bridge_idx, slot, 1, 0, wk_ipv4[i][4], wk_ipv4[i]);
	for (u32 i = 0; i < 12u; i++) {
		memset(&m6, 0, sizeof m6);
		m6.dir = wk_ipv6[i][16];
		m6.bridge_index = bridge_idx & 0xffu;
		m6.port_map_index = slot;
		m6.fid = 0;
		m6.igmp = 0;
		memcpy(m6.ip, wk_ipv6[i], 16);
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_LONG_FWD_IPV6_MC_PORT_MODIFY, &m6, OMCID_SZ_IPV6_MC_PORT_MOD);
	}
	for (u32 i = 0; i < 6u; i++)
		(void)omci_api_mac_mc_port_modify(ctx, bridge_idx, slot, 1, 0, wk_mac[i]);
}

/* ============================================================================= bridge table (PE 76) helpers == */
/*@ CORRECTED vs 4.5.0 (stock2 omci_api_bridge_init @0x4445c0): a third argument — the bridge pinned for ME 45 instance
 * 0x8000 (`internal`) gets egress_bridge_port_index<i> = i (0x4445e6-0x4445f8: `bnez v0` skips the `li a2,127`);
 * every other bridge 127 (4.5.0 l.307-323). flooding_bridge_port_enable = 0 (sh @0x4445e0). The table_write result is
 * returned. */
static int bridge_init(struct omci_ctx *ctx, u32 bridge_idx, bool internal)
{
	struct gpe_table_entry e;
	int ret;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BR_FLOODING_EN, 0);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++)
		gte_bridge_egress_set(&e, i, internal ? i : 127u);
	/*@ the egress loop's setter is stock2's @0x443e18 (`jal 0x443e19` @0x4445f2) = gte_bridge_egress_set */
	ret = omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
	/* stock2 0x444608-0x44475c: this bridge's well-known multicast entries deleted (4.5.0 deleted 3 IPv4 only) */
	wk_entries_delete(ctx, bridge_idx);
	return ret;
}

/*@ CONFIRMED (stock2 omci_api_bridge_get @0x4447ac; 4.5.0 l.336-371): the 16 egress bridge-port indexes, bit 7 set on
 * each slot whose flooding enable is on. */
static int bridge_get(struct omci_ctx *ctx, u32 bridge_idx, u8 port[OMCID_BRIDGE_FLOOD_SLOTS])
{
	struct gpe_table_entry e;
	u32 en;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	en = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++) {
		port[i] = (u8)gte_bridge_egress_get(&e, i);
		if (en & (1u << i))
			port[i] |= 0x80u;
	}
	return OMCI_API_SUCCESS;
}

/*@ CONFIRMED (stock2 omci_api_bridge_flooding_modify @0x444314; 4.5.0 l.161-293): a UNI port may take only its own slot
 * (lan_port, < 4); any other port the first free slot of 4..15. Already listed -> 0; no free slot -> -1; else set
 * the slot's index + flooding enable bit and write. */
static int bridge_flooding_modify(struct omci_ctx *ctx, bool is_uni, u8 lan_port, u32 bridge_idx, u32 bp_idx)
{
	struct gpe_table_entry e;
	u32 s, last, en;
	int empty = -1, ret;
	if (is_uni && lan_port >= OMCID_GPE_MAX_UNI)
		return OMCI_API_ERROR;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	s = is_uni ? lan_port : OMCID_GPE_MAX_UNI;
	last = is_uni ? lan_port : OMCID_BRIDGE_FLOOD_SLOTS - 1u;
	en = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = s; i <= last; i++) {
		if (en & (1u << i)) {
			if (gte_bridge_egress_get(&e, i) == bp_idx)   /*@ stock2 @0x443d90 (`jal 0x443d91` @0x4443a6) */
				return OMCI_API_SUCCESS;
			continue;
		}
		empty = (int)i;
		break;
	}
	if (empty < 0)
		return OMCI_API_ERROR;
	gte_bridge_egress_set(&e, (u32)empty, bp_idx & 0xffu);   /*@ stock2 @0x443e18 (`jal 0x443e19` @0x44440a) */
	gte_set(&e, BR_FLOODING_EN, en | (1u << empty));
	ret = omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
	/* stock2 0x44445e-0x444572: the well-known multicast entries added for this slot, whatever the write returned */
	wk_entries_add(ctx, bridge_idx, (u32)empty);
	return ret;
}

/*@ OMCID-FIX(a non-router port binds nothing) — W1334 part K2: LAN `lan`'s own flooding slot (slot index = the LAN number, the
 * UNI slot flooding_modify gives a UNI port) is cleared in every bridge but `bridge_idx` (egress index 127, its flooding enable
 * off: as bridge_init leaves a slot). Called by the LAN owner's bind (bp_uni_core), so the LAN floods from the router's bridge
 * alone — stock2 binds every UNI-like port (its slot in its own bridge, @0x444314), and a port that held the LAN before the
 * plan moved, or a slot left naming an index the driver gave another port since, kept the router's LAN in another bridge's
 * flooding: that bridge's broadcasts and unknown unicast left at the router while the router's frames never entered it
 * (DATA, W1334 part K2: the six two-point anime4000 end states, both configurations — bridge 0's slot 0 enabled next to the
 * router's bridge 4; every other corpus end state none). One read per bridge, a write only where a slot is cleared */
/* bridge port `bp`'s flooding slots in bridge `bridge_idx` cleared (egress index 127,
 * the enable off: as bridge_init leaves a slot). The vendor's program only ever adds a slot: a port whose ME 47 names another bridge stayed in
 * the flooding list of the one it left, so frames of that bridge were still offered to it — and to whichever port got its index
 * after its delete. One read, a write only where a slot is cleared */
static void bridge_flood_leave(struct omci_ctx *ctx, u32 bridge_idx, u32 bp)
{
	struct gpe_table_entry e;
	u32 en, was;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return;
	en = was = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++)
		if ((en & (1u << i)) && gte_bridge_egress_get(&e, i) == bp) {
			gte_bridge_egress_set(&e, i, 127u);
			en &= ~(1u << i);
		}
	if (en == was)
		return;
	gte_set(&e, BR_FLOODING_EN, en);
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
}

static void lan_slot_take(struct omci_ctx *ctx, u8 lan, u32 bridge_idx)
{
	for (u32 b = 0; b < OMCID_GPE_MAX_BRIDGES; b++) {
		struct gpe_table_entry e;
		u32 en;
		if (b == bridge_idx || omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, b, OMCID_GPE_SZ_BRIDGE, &e) != 0)
			continue;
		en = gte_get(&e, BR_FLOODING_EN);
		if (!(en & (1u << lan)))
			continue;
		gte_bridge_egress_set(&e, lan, 127u);
		gte_set(&e, BR_FLOODING_EN, en & ~(1u << lan));
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
	}
}

/* ======================================================================== bridge-port table (PE 65) helpers == */
static int bp_read(struct omci_ctx *ctx, u32 bp_idx, struct gpe_table_entry *e)
{
	return omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp_idx, OMCID_GPE_SZ_BRIDGE_PORT, e) != 0
		? OMCI_API_ERROR : OMCI_API_SUCCESS;
}

/*@ CONFIRMED (stock2 omci_api_bridge_port_add @0x445504; 4.5.0 l.846-869): a fresh row — data cleared, valid = 1
 * (sb 0x80 @0x44555e), bridge_index (sb @0x44556a), forwarding_method 0 — written, never read first.
 * OMCID-FIX(bridge port row keeps other programming): `keep` (NULL = none) = the row as it was when the port exists (valid).
 * The fresh row is that row with every field THE ME 47 UPDATE WRITES cleared (bp_update_owned: the update below rewrites
 * them, each branch its own) — every other field is another ME's programming and stays: ME 84's VLAN filter (both indexes,
 * both enables, the untagged-drop pair: omci_api_vlan_tagging_filter_data_update), the MAC filters (pointer + mode, DA / SA:
 * ME 49, and the IP-host port's own DA filter its create puts after its update, @0x41a2d4), ME 79's egress filter mask.
 * stock2 clears them all and nothing writes them again: an OLT Set of a bridge port, or any other re-run of its update, left
 * the port filtering nothing in the GPE while the MIB, the OLT and the Service Map held the filters (W1334 part V2:
 * t_place_bp_filter_kept, the router's port 0x0004 of thaad's line; part K: t_iphost_filter_kept, the IP host's DA filter and
 * egress mask). A port not there yet (its row not valid) is written as stock2 writes it */
static void bp_update_owned(struct gpe_table_entry *e)
{
	gte_set(e, BP_TP_TYPE, 0);              /* the TP-type helpers */
	gte_set(e, BP_TP_POINTER, 0);
	gte_set(e, BP_METER_ID_EGRESS, 0);      /* bp_meter_add, both directions */
	gte_set(e, BP_METER_EGRESS_EN, 0);
	gte_set(e, BP_METER_ID_INGRESS, 0);
	gte_set(e, BP_METER_INGRESS_EN, 0);
	gte_set(e, BP_INGRESS_COLOR, 0);        /* the UNI-like and p-mapper helpers */
	gte_set(e, BP_LEARNING_EN, 0);          /* the four calls after the switch */
	gte_set(e, BP_LOCAL_SWITCHING, 0);
	gte_set(e, BP_UUC_FLOOD_DIS, 0);
	gte_set(e, BP_UMC_FLOOD_DIS, 0);
	gte_set(e, BP_UMC_FLOOD_DIS_IPV6, 0);
}

static int bridge_port_add(struct omci_ctx *ctx, u32 bp_idx, u32 bridge_idx, const struct gpe_table_entry *keep)
{
	struct gpe_table_entry e;
	if (keep) {
		e = *keep;
		bp_update_owned(&e);
	} else {
		memset(&e, 0, sizeof e);
	}
	e.id = OMCID_GPE_TBL_BRIDGE_PORT;
	e.index = bp_idx;
	gte_set(&e, BP_VALID, 1);
	gte_set(&e, BP_BRIDGE_INDEX, bridge_idx);
	gte_set(&e, BP_FORWARDING_METHOD, 0);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0 ? OMCI_API_ERROR : OMCI_API_SUCCESS;
}

/*@ CONFIRMED (stock2 omci_api_bridge_port_delete @0x445594; 4.5.0 l.871-890): the row written all-zero. */
static int bridge_port_delete(struct omci_ctx *ctx, u32 bp_idx)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_BRIDGE_PORT;
	e.index = bp_idx;
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0 ? OMCI_API_ERROR : OMCI_API_SUCCESS;
}

/*@ CONFIRMED (stock2 @0x444964; 4.5.0 l.440-483): LEARNING_LIMITATION row: limit = learning ? (depth ?: 0x3ff) : 0x3ff
 * (sh @0x444998/0x4449a2), written; then the bridge-port row's learning_enable = learning_ind (byte 63 bit 0). */
static int bp_learning_limitation_modify(struct omci_ctx *ctx, u32 bp_idx, u8 learning_ind, u8 depth)
{
	struct gpe_table_entry e;
	u32 limit = learning_ind ? (depth ? depth : 0x3ffu) : 0x3ffu;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LEARNING_LIMIT, bp_idx, OMCID_GPE_SZ_LEARNING_LIMIT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LL_LEARNING_LIMIT, limit);
	if (omci_api_table_write(ctx, OMCID_GPE_SZ_LEARNING_LIMIT, &e) != 0)
		return OMCI_API_ERROR;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_LEARNING_EN, learning_ind);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

/*@ CONFIRMED (stock2 @0x444a68; 4.5.0 l.486-507): local_switching_enable = port_bridging_ind & 1 (byte 62 bit 0). */
static int bp_local_switching_modify(struct omci_ctx *ctx, u32 bp_idx, u8 port_bridging_ind)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_LOCAL_SWITCHING, port_bridging_ind);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

/*@ CONFIRMED (stock2 @0x444b28; 4.5.0 l.510-531): uuc_flood_disable = (unknown_mac_discard != 0) (byte 63 bit 3). */
static int bp_uuc_mac_flood_modify(struct omci_ctx *ctx, u32 bp_idx, u8 unknown_mac_discard)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_UUC_FLOOD_DIS, unknown_mac_discard ? 1u : 0u);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x444b78 — the 7.5.1 form MrLenin's tree carries): two flags, umc_flood_disable
 * (byte 63 bit 4) = flag1 != 0 and umc_flood_disable_ipv6 (byte 62 bit 2) = flag2 != 0. */
static int bp_umc_mac_flood_modify(struct omci_ctx *ctx, u32 bp_idx, u8 flag1, u8 flag2)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_UMC_FLOOD_DIS, flag1 ? 1u : 0u);
	gte_set(&e, BP_UMC_FLOOD_DIS_IPV6, flag2 ? 1u : 0u);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

/*@ CONFIRMED (stock2 @0x444bec; 4.5.0 l.561-586): tp_type (byte 50 bits 0-1) + tp_pointer (byte 51). */
static int bp_tp_modify(struct omci_ctx *ctx, u32 bp_idx, u32 tp_type, u32 tp_pointer)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_TP_TYPE, tp_type);
	gte_set(&e, BP_TP_POINTER, tp_pointer);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

/*@ CONFIRMED (stock2 @0x44480c; 4.5.0 l.374-395): ingress_color_marking (byte 60 bits 1-3). */
static int bp_ingress_color_marking_modify(struct omci_ctx *ctx, u32 bp_idx, u8 color_marking)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_INGRESS_COLOR, color_marking);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

/*@ CORRECTED vs 4.5.0 (stock2 @0x444d18 ingress / @0x444dc0 egress): meter_id_<dir> = idx (halfword @56 / @54,
 * `(h & 0x7f) | idx << 7`) and meter_<dir>_enable = enable (byte 63 bit 5 / byte 62 bit 1). ⚠ 4.5.0 l.637-638 / 662-663
 * assigned `enable` to meter_id_<dir> a second time and never set the enable bit — a 4.5.0 bug 7.5.1 fixed; ours is
 * 7.5.1's. */
static int bp_meter_set(struct omci_ctx *ctx, u32 bp_idx, bool ingress, u8 idx, u8 enable)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	if (ingress) {
		gte_set(&e, BP_METER_ID_INGRESS, idx);
		gte_set(&e, BP_METER_INGRESS_EN, enable);
	} else {
		gte_set(&e, BP_METER_ID_EGRESS, idx);
		gte_set(&e, BP_METER_EGRESS_EN, enable);
	}
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

/*@ CORRECTED vs 4.5.0 (stock2 omci_api_bridge_port_meter_delete @0x445f58 — 7.5.1 takes no td pointer): disable the
 * port's meter in the row (meter_set(0, 0)), then look up the port's meter map; a miss returns that error. */
static int bp_meter_delete(struct omci_ctx *ctx, u32 bp_idx, u16 me_id, bool ingress)
{
	u32 meter;
	enum omci_map_type t = ingress ? OMCI_MAP_BP_INGRESS_METER : OMCI_MAP_BP_EGRESS_METER;
	int rc = bp_meter_set(ctx, bp_idx, ingress, 0, 0);
	if (rc != 0)
		return rc;
	rc = omci_map_index_get(ctx, t, me_id, &meter);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	/*@ the meter release (QoS group, stock2 0x445f9c-0x445fb8): meter_detach @0x441eec (every TD drops this meter index),
	 * FIO_GPE_METER_DELETE @0x445ad8 (both on the index's low byte, as stock), id_remove; 0 whatever id_remove says. */
	(void)omci_api_traffic_descriptor_meter_detach(ctx, (u8)meter);
	(void)omci_api_meter_delete(ctx, (u8)meter);
	(void)omci_map_id_remove(ctx, t, me_id);
	return OMCI_API_SUCCESS;
}

/*@ stock2 omci_api_bridge_port_meter_add @0x445fc0: the traffic-descriptor pointer is looked up in the TD map; a miss
 * (any null / unknown pointer) runs meter_delete and returns the miss. A hit (QoS group, stock2 0x44600c-0x4460f6):
 * td_get, the port's meter map (create + map on a miss) and meter_attach (omci_api_bridge_port_meter_attach), then the
 * row's meter_id = meter & 0xff + enable 1 (@0x4460d6 ingress / @0x4460ee egress; failure returned), then meter_set with
 * the TD's rates, whose result is returned. */
static int bp_meter_add(struct omci_ctx *ctx, u32 bp_idx, u16 me_id, u16 td_ptr, bool ingress)
{
	u32 td, meter = 0;
	struct omci_qos_td rec;
	int rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, td_ptr, &td);
	if (rc != OMCI_API_SUCCESS) {
		(void)bp_meter_delete(ctx, bp_idx, me_id, ingress);
		return rc;
	}
	rc = omci_api_traffic_descriptor_get(ctx, td, &rec);
	if (rc != 0)
		return rc;
	rc = omci_api_bridge_port_meter_attach(ctx, td, me_id, ingress, &meter);
	if (rc != 0)
		return rc;
	rc = bp_meter_set(ctx, bp_idx, ingress, (u8)(meter & 0xffu), 1);
	if (rc != 0)
		return rc;
	return omci_api_meter_set(ctx, (u16)meter, &rec);
}

/* ========================================================================== GEM-port table (COP) helpers ===== */
/*@ CONFIRMED (stock2 omci_api_gem_port_interworking_modify @0x445160; 4.5.0 l.711-808): DS_GEM_PORT row (COP 25):
 * interworking option 1/5/6 only (else -1); interworking_option + gem_port_type; option 1: bridge_port_index0 =
 * port, max_bridge_index 0; option 5: lan_port_index = port; option 6: append port to bridge_port_index0..7 unless
 * listed (a not-yet-valid row restarts the list); valid = 1; write; 0 / -1.
 * ⚠ The option-6 list holds 8: a 9th distinct port wraps max_bridge_index to 0 and overwrites index0 (stock2
 * `and v1,7` @0x445312; 4.5.0 the same). Kept faithful: in G.988 terms 8 bridge ports per downstream GEM is the
 * hardware's own limit, and refusing the 9th would hand the OLT an error stock never returns — residual noted. */
static int gem_port_interworking_modify(struct omci_ctx *ctx, u32 gpix, u32 iwo, u8 gem_port_type, u8 port_index)
{
	struct gpe_table_entry e;
	if (!(iwo == 1 || iwo == 5 || iwo == 6))
		return OMCI_API_ERROR;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_INTERWORKING_OPT, iwo);
	gte_set(&e, DSG_GEM_PORT_TYPE, gem_port_type);
	if (iwo == 1) {
		gte_dsg_bp_set(&e, 0, port_index);
		gte_set(&e, DSG_MAX_BRIDGE_INDEX, 0);
	} else if (iwo == 5) {
		gte_set(&e, DSG_LAN_PORT_INDEX, port_index);
	} else {
		bool add = true;
		u32 max = 0;
		if (gte_get(&e, DSG_VALID)) {
			u32 n = gte_get(&e, DSG_MAX_BRIDGE_INDEX) + 1u;
			for (u32 i = 0; i < n; i++)
				if (gte_dsg_bp_get(&e, i) == port_index) {
					add = false;
					break;
				}
			max = n;   /* the max_bridge_index after the append (3-bit field: 8 wraps to 0, see above) */
		}
		if (add) {
			gte_set(&e, DSG_MAX_BRIDGE_INDEX, max);
			gte_dsg_bp_set(&e, gte_get(&e, DSG_MAX_BRIDGE_INDEX), port_index);
		}
	}
	gte_set(&e, DSG_VALID, 1);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e) == 0 ? OMCI_API_SUCCESS : OMCI_API_ERROR;
}

/*@ CONFIRMED (stock2 @0x4457b4; 4.5.0 l.1035-1050): the US_GEM_PORT row's valid bit (byte 52 bit 7). */
static int gem_port_us_info_get(struct omci_ctx *ctx, u32 gpix, u8 *valid)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	*valid = (u8)gte_get(&e, USG_VALID);
	return OMCI_API_SUCCESS;
}

/*@ CONFIRMED (stock2 @0x445944; 4.5.0 l.1118-1137): DS_GEM_PORT ingress_color_marking (byte 56 bits 2-4). */
static int gem_port_ds_ingress_color_marking_modify(struct omci_ctx *ctx, u32 gpix, u8 cm)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_INGRESS_COLOR, cm);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

/*@ CONFIRMED (stock2 @0x445a14; 4.5.0 l.1164-1183): US_GEM_PORT queue_marking_mode (halfword 48 bits 6-8). */
static int gem_port_us_queue_marking_mode_modify(struct omci_ctx *ctx, u32 gpix, u8 mode)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, USG_QUEUE_MARKING, mode);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
}

/*@ CONFIRMED (stock2 omci_api_priority_queue_drop_precedence_color_marking_get @0x43ff0c): lan < 4, direction 1 = US
 * (ctx+15040), 2 = DS (ctx+15044); anything else -3. */
static int color_marking_get(struct omci_ctx *ctx, u8 dir, u8 lan, u8 *cm)
{
	if (!ctx || lan >= OMCID_GPE_MAX_UNI)
		return -3;
	if (dir == 1)
		*cm = ctx->api.color_marking_us[lan];
	else if (dir == 2)
		*cm = ctx->api.color_marking_ds[lan];
	else
		return -3;
	return OMCI_API_SUCCESS;
}

/* =================================================================================== per-bridge data (ctx) == */
/*@ CONFIRMED (stock2 mac_bridge_data_set @0x43da20; 4.5.0 _intern.c l.40-89): bridge < 8; the four values + valid
 * stored (ctx+5264 + idx*6); then every flooding port of the bridge gets learning-limit / local-switching / uuc
 * flood re-applied. Returns the bridge_get result. */
static int mac_bridge_data_set(struct omci_ctx *ctx, u32 bridge_idx, u8 learning_ind, u8 port_bridging_ind,
			       u8 unknown_mac_discard, u8 mac_learning_depth)
{
	struct omci_bridge_data *b;
	u8 port[OMCID_BRIDGE_FLOOD_SLOTS];
	if (!ctx || bridge_idx >= OMCID_GPE_MAX_BRIDGES)
		return OMCI_API_ERROR;
	b = &ctx->api.bridge[bridge_idx];
	b->learning_ind = learning_ind;
	b->port_bridging_ind = port_bridging_ind;
	b->unknown_mac_discard = unknown_mac_discard;
	b->mac_learning_depth = mac_learning_depth;
	b->valid = 1;
	if (bridge_get(ctx, bridge_idx, port) != 0)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++) {
		u32 bp;
		if (!(port[i] & 0x80u))
			continue;
		bp = port[i] & 0x7fu;
		(void)bp_learning_limitation_modify(ctx, bp, learning_ind, mac_learning_depth);
		(void)bp_local_switching_modify(ctx, bp, port_bridging_ind);
		(void)bp_uuc_mac_flood_modify(ctx, bp, unknown_mac_discard);
	}
	return OMCI_API_SUCCESS;
}

/*@ CONFIRMED (stock2 @0x43db40 / clear @0x43dbf4 / direction_set @0x43dc60 / direction_get @0x43dc78). The direction
 * pair has no bound in stock (the index always comes from the 0..7 bridge map); ours bounds it anyway — the array is
 * ours and no valid input reaches the bound. */
static int mac_bridge_data_get(struct omci_ctx *ctx, u32 bridge_idx, u8 *learning_ind, u8 *port_bridging_ind,
			       u8 *unknown_mac_discard, u8 *mac_learning_depth)
{
	const struct omci_bridge_data *b;
	if (!ctx || bridge_idx >= OMCID_GPE_MAX_BRIDGES || !ctx->api.bridge[bridge_idx].valid)
		return OMCI_API_ERROR;
	b = &ctx->api.bridge[bridge_idx];
	*learning_ind = b->learning_ind;
	*port_bridging_ind = b->port_bridging_ind;
	*unknown_mac_discard = b->unknown_mac_discard;
	*mac_learning_depth = b->mac_learning_depth;
	return OMCI_API_SUCCESS;
}

static int mac_bridge_data_clear(struct omci_ctx *ctx, u32 bridge_idx)
{
	if (!ctx || bridge_idx >= OMCID_GPE_MAX_BRIDGES)
		return OMCI_API_ERROR;
	ctx->api.bridge[bridge_idx].direction = 0;
	ctx->api.bridge[bridge_idx].valid = 0;
	return OMCI_API_SUCCESS;
}

static void mac_bridge_direction_set(struct omci_ctx *ctx, u32 bridge_idx, u8 dir)
{
	if (ctx && bridge_idx < OMCID_GPE_MAX_BRIDGES)
		ctx->api.bridge[bridge_idx].direction |= dir;
}

/*@ the same, for the GEM interworking TP's api (omcid_api_gem.c, stock2 @0x43b2f2) */
void omci_api_mac_bridge_direction_set(struct omci_ctx *ctx, u32 bridge_idx, u8 dir)
{
	mac_bridge_direction_set(ctx, bridge_idx, dir);
}

/*@ stock2 bridge_idx_get (inlined copies @0x43c3f0 / @0x43d5f0): a map miss is -1 (logged "can't find %d id"). */
static int bridge_idx_get(struct omci_ctx *ctx, u16 bridge_me_id, u32 *bridge_idx)
{
	return omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, bridge_me_id, bridge_idx) == OMCI_API_SUCCESS
		? OMCI_API_SUCCESS : OMCI_API_ERROR;
}

/* ================================================================ MAC bridge service profile (45) — api ====== */
/*@ stock2 omci_api_mac_bridge_service_profile_init @0x43d838 (no __FUNCTION__ string: located as the only function
 * referencing "MAPPER_MACBRIDGE_MEID_TO_IDX: map failed" @0x48dbdc, litpool 0x43d8c0, and called from ME 45's me_init
 * @0x41b79a). CORRECTED vs 4.5.0 (l.22-36): instance 0x8000 is pinned to bridge 7 by explicit_map (0x43d840-0x43d85c)
 * and initialised as the `internal` bridge; any other id takes the lowest free bridge (id_map). Then bridge_init; its
 * result is ignored (returns 0 @0x43d8a8, as 4.5.0). A map failure is -1.
 * INFERENCE (purpose unverified): 0x8000 / port 0x081F (see bp_idx_get_or_map) are vendor-reserved instances of an
 * omcid-internal bridge; no stock2 MIB template creates them. Ported as decoded. */
int omci_api_mac_bridge_service_profile_init(struct omci_ctx *ctx, u16 me_id)
{
	u32 bridge_idx = 0;
	bool internal = me_id == 0x8000u;
	int rc;
	if (internal) {
		bridge_idx = 7u;
		rc = omci_map_explicit(ctx, OMCI_MAP_MACBRIDGE, 0x8000u, 7u);
	} else {
		rc = omci_map_id_map(ctx, OMCI_MAP_MACBRIDGE, me_id, &bridge_idx);
	}
	if (rc != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	(void)bridge_init(ctx, bridge_idx, internal);
	return OMCI_API_SUCCESS;
}

/*@ CONFIRMED (stock2 @0x43d8c4, string 0x48dcb4; 4.5.0 l.39-76): arg order (me_id, learning_ind, port_bridging_ind,
 * unknown_mac_discard, mac_learning_depth, mac_aging_time) = the stack/register order at 0x43d8c4-0x43d8e0; bridge
 * map miss -1; mac_bridge_data_set; then FIO_GPE_AGING_TIME_SET (0x8004051b, litpool 0x43d98c) with aging_time =
 * mac_aging_time ?: 300 (`li v0,255; addiu v0,45` @0x43d954), 4 B; its result returned. */
int omci_api_mac_bridge_service_profile_update(struct omci_ctx *ctx, u16 me_id, u8 learning_ind, u8 port_bridging_ind,
					       u8 unknown_mac_discard, u8 mac_learning_depth, u32 mac_aging_time)
{
	u32 bridge_idx = 0;
	u32 aging;
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	rc = mac_bridge_data_set(ctx, bridge_idx, learning_ind, port_bridging_ind, unknown_mac_discard,
				 mac_learning_depth);
	if (rc != 0)
		return rc;
	aging = mac_aging_time ? mac_aging_time : 300u;   /* struct sce_aging_time { u32 aging_time; } (DWARF 4 B) */
	return omci_api_issue(ctx, OMCID_IOC_GPE_AGING_TIME_SET, &aging, (u32)sizeof aging);
}

/*@ CONFIRMED (stock2 @0x43d990, string 0x48dc88; 4.5.0 l.78-106): bridge map miss -1; clear the bridge data; drop the
 * map. No ioctl (the bridge row is left as programmed — stock does the same). */
int omci_api_mac_bridge_service_profile_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 bridge_idx = 0;
	int rc;
	if (bridge_idx_get(ctx, me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	rc = mac_bridge_data_clear(ctx, bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	return omci_map_id_remove(ctx, OMCI_MAP_MACBRIDGE, me_id);
}

/*@ stock2 omci_api_refresh_mbp_mac_learning_depth @0x43d650 (7.5.1 ONLY — absent from 4.5.0; strings 0x48db30/0x48db70).
 * Run by ME 45's me_update when learning_ind == 1, after the update: for each listed port of the bridge whose OWN
 * mac_learning_depth is non-zero and whose bridge-port index is mapped, re-apply learning_limitation_modify with the
 * port's depth; learning = the GEM port's US valid bit for a GEM-IWTP port (tp_type 5; gp_valid starts 1 and is kept
 * across ports, as stock's single stack byte @sp+52), off for a multicast GEM-IWTP port (6), on otherwise. */
int omci_api_refresh_mbp_mac_learning_depth(struct omci_ctx *ctx, const struct omci_mbp_list *l)
{
	u32 bridge_idx = 0;
	u8 li, pb, umd, depth;
	u8 gp_valid = 1;
	if (bridge_idx_get(ctx, l->bridge_me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (mac_bridge_data_get(ctx, bridge_idx, &li, &pb, &umd, &depth) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (!li)
		return OMCI_API_SUCCESS;
	for (u32 i = 0; i < l->count && i < OMCID_MBP_REFRESH_PORTS; i++) {
		const struct omci_mbp_port *p = &l->port[i];
		u32 bp = 0, gpix = 0;
		u8 learning;
		if (!p->mac_learning_depth)
			continue;
		if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, p->me_id, &bp) != OMCI_API_SUCCESS)
			continue;
		if (p->tp_type == 5) {
			if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, p->tp_ptr, &gpix) != OMCI_API_SUCCESS)
				continue;
			(void)gem_port_us_info_get(ctx, gpix & 0xffffu, &gp_valid);
			learning = gp_valid;
		} else {
			learning = p->tp_type != 6 ? 1u : 0u;
		}
		(void)bp_learning_limitation_modify(ctx, bp & 0xffffu, learning, p->mac_learning_depth);
	}
	return OMCI_API_SUCCESS;
}

/* ================================================================== MAC bridge configuration data (46) ===== */
/*@ CONFIRMED (stock2 omci_api_bridge_port_count_get @0x445430, called by ME 46's attribute-5 get hook @0x419560;
 * 4.5.0 l.816-844): bridge map miss -1; else read all 128 bridge-port rows and count the valid ones of this bridge. */
int omci_api_bridge_port_count_get(struct omci_ctx *ctx, u16 bridge_me_id, u8 *count)
{
	u32 bridge_idx = 0, k = 0;
	struct gpe_table_entry e;
	if (bridge_idx_get(ctx, bridge_me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < 128u; i++) {
		if (bp_read(ctx, i, &e) != 0)
			continue;
		if (!gte_get(&e, BP_VALID))
			continue;
		if (gte_get(&e, BP_BRIDGE_INDEX) == bridge_idx)
			k++;
	}
	*count = (u8)k;
	return OMCI_API_SUCCESS;
}

/* ========================================================= MAC bridge port configuration data (47) — api ==== */
/*@ stock2 @0x43c270 (7.5.1): index_get(MACBRIDGEPORT); a NOT_FOUND maps — instance 0x081F explicitly to bridge port 31
 * (`cmpi s0,2079` @0x43c28e, explicit_map @0x43c2a0), any other id the lowest free port (id_map); any other error is
 * returned. 4.5.0 l.281-295 had no reserved instance. */
static int bp_idx_get_or_map(struct omci_ctx *ctx, u16 me_id, u32 *bp_idx)
{
	int rc = omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, bp_idx);
	if (rc != OMCI_API_NOT_FOUND)
		return rc;
	if (me_id == 0x081Fu) {
		*bp_idx = 31u;
		return omci_map_explicit(ctx, OMCI_MAP_MACBRIDGEPORT, 0x081Fu, 31u);
	}
	return omci_map_id_map(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, bp_idx);
}

/*@ the UNI-like port core (UNI group, DATA: stock2 @0x43c2b8; args bridge index, bridge-port index, LAN index, LAN-port base
 * queue): when the bridge's direction is 3 the LAN-port row is bound to the bridge port (interworking: base queue, option 0,
 * index = port, @0x446234); the bridge port's TP = (type 0, pointer = the LAN index) (@0x444bec); the port takes the LAN's
 * own flooding slot (@0x444314, UNI); the US / DS drop-precedence colour markings of that LAN (@0x43ff0c; either failing ->
 * -1, before any further write); the LAN-port row's queue marking = the DS colour (@0x446110); the bridge port's ingress
 * colour = the US colour (@0x44480c). 0. The writes before the colour lookups ignore their results, as stock. */
/*@ TASKS #672 R1 (W970 §1.1, W973) — OMCID-FIX(lan owner): the LAN port's own row (its ONE upstream bridge port and its queue
 * marking) is written only for the bridge port the placement names the LAN owner — the port whose TP is the router point P
 * (omcid_place_lan_owner). stock2 writes it for every UNI-like port, so the LAST port written owns the LAN: on a line whose OLT
 * puts a port on another UNI as well (anime4000: a UNI-1 bridge beside the VEIP bridge, both on LAN 0), any later write to the
 * other port moved the router's traffic into the wrong bridge.
 * W1334 part K2 — OMCID-FIX(a non-router port binds nothing): the LAN's flooding slot in its bridge is the owner's too.
 * stock2 takes it for every UNI-like port (flooding_modify @0x43c322, after the direction test @0x43c2d6: DATA, mips16_dis.py),
 * so a UNI-side port of a bridge that is not the router's flooded that bridge's downstream to the router — a half service: its
 * broadcasts and unknown unicast reached the router, the router's frames never entered that bridge (the LAN row names one
 * bridge port). The owner takes the LAN's slot from every other bridge (lan_slot_take: a port that held it before the plan
 * moved, or a slot naming an index the driver re-used); a non-owner does not take it. Every port still writes its TP as stock2
 * does (bp_tp_modify @0x43c306: type 0, its LAN): on a non-owner it carries nothing to the LAN — no flooding slot names it, and
 * no entry is learned on it, the LAN's frames entering its bridge through the owner's port alone (the LAN row) — so leaving it
 * unwritten changed no frame (W1334 part KF: the row a non-owner keeps then reads TP type 0, pointer 0, LAN 0 whatever its LAN,
 * omcid_api_pm.c / api_vlan.c bp_resolve). Its ingress colour stays (inside its own bridge). */
static int bp_uni_core(struct omci_ctx *ctx, u32 bridge_idx, u32 bp, u32 lan, u32 base_queue, u16 bp_me_id)
{
	u8 cm_us = 0, cm_ds = 0;
	/*@ mac_bridge_direction_get @0x43dc78 has no bound; ours has one — unreachable (the index comes from the 0..7 map) */
	u8 dir = bridge_idx < OMCID_GPE_MAX_BRIDGES ? ctx->api.bridge[bridge_idx].direction : 0;
	bool owner = omcid_place_lan_owner(ctx, bp_me_id);
	if (dir == 3 && owner)
		(void)omci_api_lan_port_interworking_modify(ctx, (u16)lan, (u8)base_queue, 0, (u8)bp);
	(void)bp_tp_modify(ctx, bp & 0xffffu, 0, lan & 0xffffu);
	if (owner) {
		if (lan < OMCID_GPE_MAX_UNI)
			lan_slot_take(ctx, (u8)lan, bridge_idx);
		(void)bridge_flooding_modify(ctx, true, (u8)lan, bridge_idx & 0xffffu, bp);
	}
	if (color_marking_get(ctx, 1, (u8)lan, &cm_us) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;   /* "US Color Marking get failed, lport=0x%02X, ret=%d" (0x48d354) */
	if (color_marking_get(ctx, 2, (u8)lan, &cm_ds) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;   /* "DS Color Marking get failed ..." (0x48d388) */
	if (owner) {
		(void)omci_api_lan_port_queue_marking_modify(ctx, (u16)lan, cm_ds);
		omcid_place_lan_bound(ctx, bp_me_id);   /* the compile re-runs the port it names when another holds the LAN */ /*@ TASKS #696 */
	}
	(void)bp_ingress_color_marking_modify(ctx, bp, cm_us);
	return OMCI_API_SUCCESS;
}

/*@ tp_type 1 (UNI group, DATA: stock2 omci_api_mac_bridge_port_config_data_uni @0x43c674): the PPTP-Ethernet-UNI map (27) for
 * the TP pointer, the bridge index, the bridge-port index (map or create), each miss returned in that order; then the core
 * with base queue (lan + 16) * 8 = 0x80 + 8 * lan (@0x43c6b0-0x43c6b4); the core's result returned. */
int omci_api_mac_bridge_port_config_data_uni(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id, u16 tp_ptr)
{
	u32 lan = 0, bridge_idx = 0, bp = 0;
	int rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, tp_ptr, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bridge_idx_get(ctx, bridge_me_id, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bp_idx_get_or_map(ctx, bp_me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	return bp_uni_core(ctx, bridge_idx, bp, lan, (lan + 16u) << 3, bp_me_id);
}

/*@ tp_type 7 = PPTP xDSL UNI part 1 (UNI group, DATA: stock2 @0x43c6c8 — the same as tp 1 through map 31 "PPTP xDSL UNI ->
 * IDX"). ⚠ group 2's "tp 7 IPv6 host" label is REFUTED: G.988's TP type 7 is xDSL, and stock2's map name says so. No class
 * 98 exists in stock2's 7.5.1 model (DATA: model class list), so nothing fills map 31: always a miss before any write. */
int omci_api_mac_bridge_port_config_data_xdsl(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id, u16 tp_ptr)
{
	u32 lan = 0, bridge_idx = 0, bp = 0;
	int rc = omcid_uni_map_index_get(OMCID_UNI_MAP_XDSL, tp_ptr, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bridge_idx_get(ctx, bridge_me_id, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bp_idx_get_or_map(ctx, bp_me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	return bp_uni_core(ctx, bridge_idx, bp, lan, (lan + 16u) << 3, bp_me_id);
}

/*@ tp_type 11 = VEIP (UNI group, DATA: stock2 @0x43c71c): bridge index, bridge-port index (map or CREATE) and only then the
 * VEIP map (30) — so a VEIP miss leaves a freshly mapped bridge-port index behind, as stock; then the core like a UNI with
 * the VEIP's LAN index. 7.5.1 returns the VEIP-map result (`move v0,s0` @0x43c76e), not the core's. 4.5.0 only did the
 * non-UNI flooding here — CORRECTED. */
int omci_api_mac_bridge_port_config_data_veip(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id, u16 tp_ptr)
{
	u32 lan = 0, bridge_idx = 0, bp = 0;
	int rc = bridge_idx_get(ctx, bridge_me_id, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bp_idx_get_or_map(ctx, bp_me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, tp_ptr, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	(void)bp_uni_core(ctx, bridge_idx, bp, lan, (lan + 16u) << 3, bp_me_id);
	return rc;
}

/*@ tp_type 4 = IP host config data (UNI group, DATA: stock2 @0x43c774; W779 §1.3 re-derived — its "resolve GEM/CTP" call
 * @0x43c7c6 is mac_bridge_direction_get @0x43dc78, REFUTED): bridge index, bridge-port index (map or create), each miss
 * returned; the bridge port's TP = (type 0, pointer 4 = LAN port 4, the CPU / "host" port) (@0x43c7a4); non-UNI flooding
 * (@0x43c7b6); then, only when the bridge's direction is 3: LAN port 4 bound to this bridge port with base queue 160 (0xa0)
 * (@0x43c7e2), its row made valid (@0x43c7ec) and its dot1_xstate set (`(4, 0)` @0x43c7f6). 0. */
int omci_api_mac_bridge_port_config_data_ip_host(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id)
{
	u32 bridge_idx = 0, bp = 0;
	int rc = bridge_idx_get(ctx, bridge_me_id, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bp_idx_get_or_map(ctx, bp_me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	(void)bp_tp_modify(ctx, bp & 0xffffu, 0, 4);
	(void)bridge_flooding_modify(ctx, false, 0xff, bridge_idx & 0xffffu, bp & 0xffffu);
	if (bridge_idx >= OMCID_GPE_MAX_BRIDGES || ctx->api.bridge[bridge_idx].direction != 3)
		return OMCI_API_SUCCESS;
	(void)omci_api_lan_port_interworking_modify(ctx, 4, 160, 0, (u8)bp);
	(void)omci_api_lan_port_valid_set(ctx, 4, 1);
	(void)omci_api_lan_port_dot1x_state_set(ctx, 4, 0);
	return OMCI_API_SUCCESS;
}

/*@ CORRECTED vs 4.5.0 (stock2 omci_api_mac_bridge_port_config_data_pmapper @0x43c450, strings 0x48d3bc/0x48d3f0; 4.5.0
 * l.25-125): bridge-port map, p-mapper map ("is not valid (yet), please fix the OLT software" on a miss), bridge map —
 * each miss returns. The first mapped Ethernet UNI 0..3 gives the colour markings (none mapped -> that miss is
 * returned, before any table write). Then tp_modify(2, pmapper_idx); flooding (non-UNI); for each valid gpix of the
 * p-mapper row: gem_port_interworking_modify(6, 0, port), DS ingress colour marking = 3 (7.5.1: `li a2,3` @0x445632 —
 * 4.5.0 passed 1), US queue marking = the US colour; finally the port's ingress colour = the DS colour. */
int omci_api_mac_bridge_port_config_data_pmapper(struct omci_ctx *ctx, u16 bridge_me_id, u16 bridge_port_me_id,
						 u16 pmapper_me_id)
{
	u32 bp = 0, pm = 0, bridge_idx = 0, uni = 0, gpix[8];
	u8 lan, cm_us = 0, cm_ds = 0;
	struct gpe_table_entry e;
	int rc;
	rc = omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, bridge_port_me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, pmapper_me_id, &pm);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bridge_idx_get(ctx, bridge_me_id, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	for (lan = 0; lan < OMCID_GPE_MAX_UNI; lan++) {
		rc = omci_map_id_get(ctx, OMCI_MAP_PPTPETHUNI, &uni, lan);
		if (rc == OMCI_API_SUCCESS)
			break;
	}
	if (rc != OMCI_API_SUCCESS)
		return rc;
	if (color_marking_get(ctx, 1, lan, &cm_us) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (color_marking_get(ctx, 2, lan, &cm_ds) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	(void)bp_tp_modify(ctx, bp, 2, pm);
	(void)bridge_flooding_modify(ctx, false, 0xff, bridge_idx, bp);
	/*@ omci_api_pmapper_get @0x446a20 with only the gpix list wanted */
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) == 0 &&
	    gte_get(&e, PM_VALID)) {
		for (u32 i = 0; i < 8; i++)
			gpix[i] = gte_pm_itp_get(&e, i);
		for (u32 i = 0; i < 8; i++) {
			if (gpix[i] == 255u)
				continue;
			(void)gem_port_interworking_modify(ctx, gpix[i] & 0xffffu, 6, 0, (u8)bp);
			(void)gem_port_ds_ingress_color_marking_modify(ctx, gpix[i], 3);
			(void)gem_port_us_queue_marking_mode_modify(ctx, gpix[i], cm_us);
		}
	}
	(void)bp_ingress_color_marking_modify(ctx, bp, cm_ds);
	return OMCI_API_SUCCESS;
}

/*@ stock2 omci_api_mac_bridge_port_config_data_update @0x43c804 (string 0x48d698; DBG format 0x48d4bc names the 7.5.1
 * arguments). D6 — arg order: (me_id a1, bridge_id_ptr a2, port_num a3, tp_type sp+16, tp_ptr +20, outbound_td_ptr +24,
 * inbound_td_ptr +28, mac_learning_depth +32, mcc_ipv4_enabled +36, mcc_ipv6_enabled +40) — CONFIRMED against the
 * caller ME 47 me_update @0x41a0ee (data bytes 0-1, 2, 3, 4-5, 19-20, 21-22, 23; mcc flags = 1, 1). Body CONFIRMED vs
 * 4.5.0 l.237-448 in shape: bridge map (-1), bridge-port map-or-create, bridge_port_add, ingress + egress meter, the
 * tp_type switch, then the bridge data (-1 if absent) -> learning (off when no_learning), local switching, uuc and umc
 * flood on the port. CORRECTED: the 7.5.1 reserved port 0x081F; umc flags = (mcc_ipv4 != 0, mcc_ipv6 != 0) only for
 * tp_type 6, else 0; tp_types 4/7/11 go through helpers (below). */
int omci_api_mac_bridge_port_config_data_update(struct omci_ctx *ctx, u16 me_id, u16 bridge_id_ptr, u8 port_num,
						u8 tp_type, u16 tp_ptr, u16 outbound_td_ptr, u16 inbound_td_ptr,
						u8 mac_learning_depth, u8 mcc_ipv4_enabled, u8 mcc_ipv6_enabled)
{
	u32 bridge_idx = 0, bp = 0, gpix = 0;
	u8 gp_valid = 1, no_learning = 0, umc1 = 0, umc2 = 0;
	u8 li = 0, pb = 0, umd = 0, depth = 0;
	struct gpe_table_entry old;
	bool keep, existed;
	int rc;
	(void)port_num;   /*@ 7.5.1 dropped 4.5.0's port_num == 0x88 special case (MrLenin's note; no compare in stock2) */
	rc = bridge_idx_get(ctx, bridge_id_ptr, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	existed = omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) == OMCI_API_SUCCESS;
	rc = bp_idx_get_or_map(ctx, me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	/*@ OMCID-FIX(bridge port row keeps other programming): a port that has its bridge-port index already (a later update: an
	 * OLT Set, a refresh) keeps every field its update does not write — one read of its row; a port's first update (its
	 * Create: the index just mapped, nothing else programmed into the row yet) is stock2's stream, no read */
	keep = existed && bp_read(ctx, bp, &old) == OMCI_API_SUCCESS && gte_get(&old, BP_VALID);
	if (keep && gte_get(&old, BP_BRIDGE_INDEX) != bridge_idx)
		bridge_flood_leave(ctx, gte_get(&old, BP_BRIDGE_INDEX), bp);
	(void)bridge_port_add(ctx, bp, bridge_idx, keep ? &old : NULL);
	(void)bp_meter_add(ctx, bp, me_id, inbound_td_ptr, true);     /* stock2 0x43c900: dir 1 = inbound/ingress */
	(void)bp_meter_add(ctx, bp, me_id, outbound_td_ptr, false);   /* stock2 0x43c91a: dir 0 = outbound/egress */
	switch (tp_type) {
	case 1:     /* PPTP Ethernet UNI */
		(void)omci_api_mac_bridge_port_config_data_uni(ctx, bridge_id_ptr, me_id, tp_ptr);
		break;
	case 3:     /* IEEE 802.1p mapper service profile */
		(void)omci_api_mac_bridge_port_config_data_pmapper(ctx, bridge_id_ptr, me_id, tp_ptr);
		mac_bridge_direction_set(ctx, bridge_idx, 3);
		break;
	case 4:     /*@ IP host config data (UNI group): stock2 helper @0x43c774, called from 0x43c9c4 */
		(void)omci_api_mac_bridge_port_config_data_ip_host(ctx, bridge_id_ptr, me_id);
		break;
	case 5:     /* GEM interworking TP: stock2 0x43c9cc-0x43ca44 */
		if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, tp_ptr, &gpix) == OMCI_API_SUCCESS) {
			gpix &= 0xffffu;
			(void)gem_port_interworking_modify(ctx, gpix, 6, 0, (u8)bp);
			(void)bp_tp_modify(ctx, bp, 3, gpix);
			(void)gem_port_us_info_get(ctx, gpix, &gp_valid);
			no_learning = gp_valid != 1 ? 1u : 0u;
			(void)bridge_flooding_modify(ctx, false, 0xff, bridge_idx, bp);
		}
		/* else: stock2 logs "...: CTP missing" (0x43ca46, string 0x48d57c) and carries on */
		break;
	case 6: {   /*@ multicast GEM IWTP (the multicast group, 2026-10-14) — stock2 0x43ca78-0x43cbec, not in 4.5.0's shape:
		     * map 22 (MC IWTP -> CTP, filled by ME 281's update) — a miss logs "CTP missing" and leaves the flags 0;
		     * map 19 (CTP -> GPID << 16 | GPIX, the QoS group's) — a miss logs "GPIX missing", flags 0;
		     * FIO_GPE_GEM_PORT_GET {GPID} (28 B) — a failure logs "GEM port %d missing", flags 0; gem_port_is_mc = 1,
		     * FIO_GPE_GEM_PORT_SET (a failure only logged); interworking_modify(gpix, 6, type 1, bp); then
		     * umc flags = (mcc_ipv4 != 0, mcc_ipv6 != 0) (`neg; srl 31` @0x43cbca-0x43cbd4), tp_modify(bp, 3, gpix)
		     * and no_learning = 1 (`li v1,1` @0x43cbea -> sp+112). */
		u32 ctp = 0, gp = 0;
		struct gpe_gem_port g;
		if (omci_mcast_map22_get(tp_ptr, &ctp) != OMCI_API_SUCCESS ||
		    omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, ctp, &gp) != OMCI_API_SUCCESS)
			break;
		memset(&g, 0, sizeof g);
		g.gem_port_id = gp >> 16;
		if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &g, (u32)sizeof g) != 0)
			break;
		g.gem_port_is_mc = 1;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_SET, &g, (u32)sizeof g);
		(void)gem_port_interworking_modify(ctx, gp & 0xffffu, 6, 1, (u8)bp);
		umc1 = mcc_ipv4_enabled != 0 ? 1u : 0u;
		umc2 = mcc_ipv6_enabled != 0 ? 1u : 0u;
		(void)bp_tp_modify(ctx, bp & 0xffffu, 3, gp & 0xffffu);
		no_learning = 1;
		break;
	}
	case 7:    /*@ PPTP xDSL UNI part 1 (UNI group): stock2 helper @0x43c6c8, called from 0x43cbf4 */
		(void)omci_api_mac_bridge_port_config_data_xdsl(ctx, bridge_id_ptr, me_id, tp_ptr);
		break;
	case 11:    /*@ VEIP (UNI group): stock2 helper @0x43c71c, called from 0x43cc02 */
		(void)omci_api_mac_bridge_port_config_data_veip(ctx, bridge_id_ptr, me_id, tp_ptr);
		break;
	case 0xFF:  /* internal bridge port: stock2 0x43c95c-0x43c9a4 (= 4.5.0 l.412-419) */
		mac_bridge_direction_set(ctx, bridge_idx, 3);
		(void)bridge_flooding_modify(ctx, true, 2, bridge_idx, bp);
		(void)bp_tp_modify(ctx, bp, 1, 0);
		/*@ TODO (UNI group): omci_api_lan_port_interworking_modify(3, 0x90, 0, port) @0x446234 — the LAN-port
		 * table (PE 67) helper lands with the PPTP-UNI group. */
		break;
	default:
		break;
	}
	if (mac_bridge_data_get(ctx, bridge_idx, &li, &pb, &umd, &depth) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (no_learning)
		li = 0;
	(void)bp_learning_limitation_modify(ctx, bp, li, mac_learning_depth);
	(void)bp_local_switching_modify(ctx, bp, pb);
	(void)bp_uuc_mac_flood_modify(ctx, bp, umd);
	(void)bp_umc_mac_flood_modify(ctx, bp, umc1, umc2);
	return OMCI_API_SUCCESS;
}

/*@ CORRECTED vs 4.5.0 (stock2 omci_api_mac_bridge_port_config_data_destroy @0x43ccf4, string 0x48d668): 7.5.1 reads only
 * (me_id, tp_type, tp_ptr) — no td pointers (4.5.0 l.451-484 took them). Port map miss -1; ingress then egress meter
 * delete; bridge_port_delete; index_remove (-1 on failure). */
/*@ TV281 — OMCID-FIX(mc implicit port unlisted): a LOCAL bridge port of TP type 6 (omcid_place.c place_mc_attach: the multicast
 * GEM IW TP a service profile pointer attaches) that goes takes its index out of the downstream GEM row its update appended it to
 * (gem_port_interworking_modify, option 6). stock2's destroy leaves the row as it is — an index a later port re-uses would then
 * receive the multicast GEM's frames; ours withdraws the implicit attachment whole when the OLT's own TP-6 port arrives
 * (omcid_place_olt_bp) or its cause goes. The GEM is the bridge-port row's own TP pointer (bp_tp_modify(bp, 3, gpix)), read before
 * the row is cleared (the ME 281 and its CTP map may be gone already); the last index out leaves the row invalid, its state before
 * any port named the GEM (DATA: the filed 0x80 lines' vlan_hw, GEM 4095 `ds` null). An OLT port's destroy is stock2's */
static void gem_port_bp_unlist(struct omci_ctx *ctx, u32 bp)
{
	struct gpe_table_entry b, e;
	u32 gpix, n, w = 0, keep[8];
	if (bp_read(ctx, bp, &b) != OMCI_API_SUCCESS || !gte_get(&b, BP_VALID) || gte_get(&b, BP_TP_TYPE) != 3)
		return;
	gpix = gte_get(&b, BP_TP_POINTER);
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0 || !gte_get(&e, DSG_VALID) ||
	    gte_get(&e, DSG_INTERWORKING_OPT) != 6)
		return;
	n = gte_get(&e, DSG_MAX_BRIDGE_INDEX) + 1u;
	for (u32 i = 0; i < n; i++)
		if (gte_dsg_bp_get(&e, i) != bp)
			keep[w++] = gte_dsg_bp_get(&e, i);
	if (w == n)
		return;   /* (not listed: nothing to take out) */
	for (u32 i = 0; i < 8u; i++)
		gte_dsg_bp_set(&e, i, i < w ? keep[i] : 0);
	gte_set(&e, DSG_MAX_BRIDGE_INDEX, w ? w - 1u : 0);
	if (!w)
		gte_set(&e, DSG_VALID, 0);
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

int omci_api_mac_bridge_port_config_data_destroy(struct omci_ctx *ctx, u16 me_id, u8 tp_type, u16 tp_ptr)
{
	u32 bp = 0;
	(void)tp_ptr;   /* forwarded to meter_delete by stock, which never reads it */
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (tp_type == 6 && omcid_overlay_is_local(47, me_id))
		gem_port_bp_unlist(ctx, bp);
	{
		struct gpe_table_entry e;
		u8 olt[2];
		/* a port the module joined to the router's bridge leaves its flooding list with its delete: the OLT never put it there */
		if (omcid_overlay_olt_value(47, me_id, 1, olt, sizeof olt) && bp_read(ctx, bp, &e) == OMCI_API_SUCCESS && gte_get(&e, BP_VALID))
			bridge_flood_leave(ctx, gte_get(&e, BP_BRIDGE_INDEX), bp);
	}
	(void)bp_meter_delete(ctx, bp, me_id, true);
	(void)bp_meter_delete(ctx, bp, me_id, false);
	(void)bridge_port_delete(ctx, bp);
	if (omci_map_index_remove(ctx, OMCI_MAP_MACBRIDGEPORT, bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	return OMCI_API_SUCCESS;
}

/* ============================================================= IEEE 802.1p mapper service profile (130) ==== */
/*@ CONFIRMED (stock2 omci_api_pmapper_add @0x446904; 4.5.0 l.1780-1817): read the row; valid = 1; itp_id0..7 = gpix
 * (truncated to 8 bits: an unused 0xffff becomes 0xff, which pmapper_get readers skip); unmarked_frame_option,
 * default_pcp, dscp_table_pointer (3 bits); write; always 0 after a successful read. */
static int pmapper_add(struct omci_ctx *ctx, u32 pm, const u32 gpix[8], u8 unmarked, u8 default_pcp, u8 dscp_idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, PM_VALID, 1);
	for (u32 i = 0; i < 8; i++)
		gte_pm_itp_set(&e, i, gpix[i]);
	gte_set(&e, PM_UNMARKED_OPT, unmarked);
	gte_set(&e, PM_DEFAULT_PCP, default_pcp);
	gte_set(&e, PM_DSCP_TABLE_PTR, dscp_idx);
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_PMAPPER, &e);
	return OMCI_API_SUCCESS;
}

/*@ CONFIRMED (stock2 omci_api_pmapper_remove @0x446abc; 4.5.0 l.1862-1878): read, data words 0-2 cleared, write. */
static int pmapper_remove(struct omci_ctx *ctx, u32 pm)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) != 0)
		return OMCI_API_ERROR;
	e.data[0] = e.data[1] = e.data[2] = 0;
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_PMAPPER, &e);
	return OMCI_API_SUCCESS;
}

/*@ CONFIRMED (stock2 dscp_profile_create @0x4330a0 — map2pcp inlined; 4.5.0 omci_api.c l.1128-1199): reuse a profile
 * with the same 24-byte DSCP->P-bit map (refcount + 1), else take the first free one (refcount 1) and expand the map
 * to 64 3-bit PCPs (bit 3g = 4, 3g+1 = 2, 3g+2 = 1, MSB first); 255 when all 8 are taken. */
static u8 dscp_profile_create(struct omci_ctx *ctx, const u8 map[24])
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
		if (map[bit / 8u] & (0x80u >> (bit % 8u)))
			v |= 4;
		bit++;
		if (map[bit / 8u] & (0x80u >> (bit % 8u)))
			v |= 2;
		bit++;
		if (map[bit / 8u] & (0x80u >> (bit % 8u)))
			v |= 1;
		ctx->api.pcp[free_idx][g] = v;
	}
	return free_idx;
}

/*@ CONFIRMED (stock2 dscp_profile_delete @0x4331a0; 4.5.0 l.1201-1205): profile < 8 with a reference -> refcount - 1. */
static void dscp_profile_delete(struct omci_ctx *ctx, u8 profile)
{
	if (profile < OMCID_DSCP_PROFILES && ctx->api.dscp[profile].ref)
		ctx->api.dscp[profile].ref--;
}

/*@ CONFIRMED (stock2 omci_api_dscp_profile_add @0x446af4; 4.5.0 l.1881-1909): the 64 DSCP_DECODING rows
 * (profile << 6 | dscp): pcp = the profile's PCP, colour 0, de 0 — read-modify-write each (128 ioctls). */
static int dscp_profile_add(struct omci_ctx *ctx, u8 profile, const u8 pcp[64])
{
	struct gpe_table_entry e;
	for (u32 i = 0; i < 64; i++) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DSCP_DECODING, ((u32)profile << 6) | i,
					OMCID_GPE_SZ_DSCP_DECODING, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, DSCP_PCP, pcp[i]);
		gte_set(&e, DSCP_COLOR, 0);
		gte_set(&e, DSCP_DE, 0);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DSCP_DECODING, &e);
	}
	return OMCI_API_SUCCESS;
}

/*@ OMCID-FIX(dscp profile ref) — a stock2 defect NOT copied (4.5.0 has it too):
 *   stock2 omci_api_8021p_mapper_service_profile_update @0x4364b0 takes a NEW profile reference (dscp_profile_create
 *   @0x4365b8, refcount + 1) on EVERY update with unmarked_frame_option 0 — the Create and every later Set — and never
 *   releases the one it held; destroy @0x436648 releases exactly one, and releases it by the row's dscp_table_pointer
 *   read back from the hardware (pmapper_get @0x4366a2 -> dscp_profile_delete @0x4366b0) even when the mapper never took
 *   one (unmarked option 1 writes pointer 0 -> profile 0 loses a reference it was never given). Effects: a mapper Set
 *   twice in DSCP mode pins its profile forever (8 exist; once all are pinned every new DSCP map gets 255 -> pointer 7,
 *   someone else's profile), and deleting a default-P-bit mapper can free profile 0 under a live DSCP mapper, whose
 *   map is then overwritten by the next new one.
 *   Ours records the reference each p-mapper row holds (ctx->api.pmapper_dscp_ref): an update takes the new reference
 *   FIRST and then releases the old one (so an unchanged map keeps its profile — same index, same table writes), a
 *   default-P-bit update releases any held one, destroy releases only what is held and no longer reads the row back.
 *   Hardware writes are otherwise identical to stock (same profile index on a first update, the same 64 DSCP rows, the
 *   same p-mapper row). Residual (kept): with all 8 profiles referenced, a new map still gets 255 -> pointer 7 (stock).
 *   ⚠ Not yet a DEVIATIONS.md §G row: our omcid is build-only (not in the image); the row is due when it ships. */
static void pmapper_dscp_ref_set(struct omci_ctx *ctx, u32 pm, u8 profile)
{
	u8 old;
	if (pm >= OMCID_GPE_PMAPPER_TABLE_SIZE)
		return;
	old = ctx->api.pmapper_dscp_ref[pm];
	ctx->api.pmapper_dscp_ref[pm] = profile < OMCID_DSCP_PROFILES ? (u8)(profile + 1u) : 0u;
	if (old)
		dscp_profile_delete(ctx, (u8)(old - 1u));
}

/*@ stock2 omci_api_8021p_mapper_service_profile_update @0x4364b0 (string 0x483864). D6 — arg order (me_id a1,
 * tp_pointer a2, gem_port_id[8] a3, unmarked_frame_opt sp+16, dscp_prio_map sp+20, default_priority_marking sp+24,
 * tp_pointer_type sp+28) CONFIRMED against the caller ME 130 me_update @0x411bd4 (data 0-1, the 8 ptrs from data
 * 2-17, data 18, data+19, data 43, data 44). Body CONFIRMED vs 4.5.0 l.23-104: tp_type != 0 -> -1 ("wrong
 * tp_pointer_type"); p-mapper map (a NOT_FOUND maps the lowest free row; another error carries on); each interwork TP
 * != 0xffff resolved through the GEMITP->GPIX map (a miss leaves 0xffff); unmarked option 0 -> DSCP profile
 * create + its 64 rows when < 8 ("no more free dscp entries" otherwise); pmapper_add; 0.
 * OMCID-FIX(dscp profile ref) on the reference bookkeeping (above). */
int omci_api_8021p_mapper_service_profile_update(struct omci_ctx *ctx, u16 me_id, u16 tp_ptr, const u16 gem_port_id[8],
						 u8 unmarked_frame_opt, const u8 dscp_prio_map[24],
						 u8 default_priority_marking, u8 tp_type)
{
	u32 pm = 0, gpix[8];
	u8 profile = 0;
	int rc;
	(void)tp_ptr;
	if (!ctx || tp_type != 0)
		return OMCI_API_ERROR;
	rc = omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, me_id, &pm);
	if (rc == OMCI_API_NOT_FOUND) {
		rc = omci_map_id_map(ctx, OMCI_MAP_DOT1PMAPPER, me_id, &pm);
		if (rc != OMCI_API_SUCCESS)
			return rc;
	}
	for (u32 i = 0; i < 8; i++) {
		u32 tmp;
		gpix[i] = 0xffffu;
		if (gem_port_id[i] == 0xffffu)
			continue;
		if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, gem_port_id[i], &tmp) == OMCI_API_SUCCESS)
			gpix[i] = tmp;
	}
	if (unmarked_frame_opt == 0) {
		profile = dscp_profile_create(ctx, dscp_prio_map);
		if (profile < OMCID_DSCP_PROFILES)
			(void)dscp_profile_add(ctx, profile, ctx->api.pcp[profile]);
		/* else stock logs "no more free dscp entries" (string 0x4837e8) and writes 255 & 7 */
		pmapper_dscp_ref_set(ctx, pm, profile);           /*@ OMCID-FIX(dscp profile ref) */
	} else {
		pmapper_dscp_ref_set(ctx, pm, 255);               /*@ OMCID-FIX(dscp profile ref): release a held one */
	}
	(void)pmapper_add(ctx, pm, gpix, unmarked_frame_opt, default_priority_marking, profile);
	return OMCI_API_SUCCESS;
}

/*@ stock2 omci_api_8021p_mapper_service_profile_destroy @0x436648 (string 0x483834). D6 — args (me_id, tp_pointer 0,
 * tp_pointer_type) CONFIRMED against ME 130 me_shutdown @0x411e36. Body CONFIRMED vs 4.5.0 l.106-136 (map miss
 * returned; the DSCP reference released; pmapper_remove; index_remove, its error returned), except the
 * OMCID-FIX(dscp profile ref) release (above). */
int omci_api_8021p_mapper_service_profile_destroy(struct omci_ctx *ctx, u16 me_id, u16 tp_ptr, u8 tp_type)
{
	u32 pm = 0;
	int rc;
	(void)tp_ptr; (void)tp_type;
	rc = omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, me_id, &pm);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	{
		/*@ stock2 reads the row first (omci_api_pmapper_get @0x446a20, called @0x4366a2) for the DSCP profile pointer it then
		 * drops (dscp_profile_delete @0x4331a0); the release below drops the RECORDED one instead, but the read stays so the
		 * driver sees stock2's calls (#375 2026-10-14: r605 + --then-reset, the MIB reset's table-66 reads 2 vs 1) */
		struct gpe_table_entry e;
		(void)omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e);
	}
	pmapper_dscp_ref_set(ctx, pm, 255);                       /*@ OMCID-FIX(dscp profile ref) */
	(void)pmapper_remove(ctx, pm);
	return omci_map_index_remove(ctx, OMCI_MAP_DOT1PMAPPER, pm);
}

/* almd (stock2 AL_MapperDump 0x435694 over the api context's map lists, the command pipe's `almd`): every pair the maps
 * kept in ctx->api hold — this file's and the QoS group's — with stock2's mapper type number */
void omci_api_maps_visit(struct omci_ctx *ctx, omci_map_visit_fn fn, void *user)
{
	static const u32 central[OMCI_MAP_TYPES] = { 10, 1, 16, 42, 27, 24, 13, 14 };   /* the enum's stock2 types (omcid.h) */
	static const u32 qtype[5] = { 0, 19, 20, 21, 48 };                              /* omcid.h struct omci_qos_state */
	const struct omci_map *qos[5];
	if (!ctx || !fn)
		return;
	for (u32 t = 0; t < OMCI_MAP_TYPES; t++)
		for (u32 i = 0; i < ctx->api.map[t].n; i++)
			fn(user, central[t], ctx->api.map[t].id[i], ctx->api.map[t].idx[i]);
	qos[0] = &ctx->api.qos.tcont;
	qos[1] = &ctx->api.qos.gemctp;
	qos[2] = &ctx->api.qos.ds_meter;
	qos[3] = &ctx->api.qos.us_meter;
	qos[4] = &ctx->api.qos.pq_tbs;
	for (u32 t = 0; t < 5; t++)
		for (u32 i = 0; i < qos[t]->n; i++)
			fn(user, qtype[t], qos[t]->id[i], qos[t]->idx[i]);
}
