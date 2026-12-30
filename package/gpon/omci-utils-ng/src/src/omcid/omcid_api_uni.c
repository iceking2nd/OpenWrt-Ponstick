/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_api_uni.c — the UNI / VEIP / IP-host group's omci_api layer (PURE tier, host + mips) — TASKS #375.
 *
 * Copies omcid_api_gem.c / omcid_api_bridge.c: every driver access goes through omci_api_issue (/dev/onu0); every
 * table row through omci_api_table_read/_write (omcid_api_bridge.c); UCI and netifd through omcid_uni.h's host seam.
 * Nothing here calls a syscall.
 *
 * D6: each body was re-derived from STOCK2's shipped omcid (md5 5a40144b, MIPS16e; port_scoping/scripts/mips16_dis.py),
 * located by its __FUNCTION__ strings (0x48e918..0x48ea60 for omci_api_pptp_ethernet_uni_*), and compared with
 * MrLenin's forward-ported 4.5.0 source (external_repos/MrLenin_8311-lantiq-firmware/omcid/gpon_omci_api-4.5.0/src/me/
 * omci_api_pptp_ethernet_uni.c, omci_api_veip.c). Each function says CONFIRMED (stock2 == that source), CORRECTED (stock2
 * differs — stock2 followed) or OMCID-FIX (a stock2 defect not copied).
 */
#include "omcid_uni.h"
#include "omcid_misc.h"   /* omci_api_dotx_port_ext_pkg_pptp_eth_uni_update (one copy) */
#include "omcid_qos.h"   /* omci_api_uni2lan / omci_api_lport2port (one copy) */
#include "../common/omng_host_lane.h"   /*@ the 0x00 lane's six values: THE host lane (W1441 LP) */
#include "gpon/pon_hal.h"   /* PON_HAL_LAN_SPEED_10000: the backend's 10G, the same number as ours */
_Static_assert(OMCID_LAN_SPEED_10000 == PON_HAL_LAN_SPEED_10000, "the 10G LAN speed: omcid's and the PRX300 backend's");
#include "base/base.h"
#include <string.h>

/* ============================================================================================ the host seam == */
static struct omcid_uni_host g_host;
static bool g_host_set;

void omcid_uni_host_set(const struct omcid_uni_host *h)
{
	if (h) {
		g_host = *h;
		g_host_set = true;
	} else {
		memset(&g_host, 0, sizeof g_host);
		g_host_set = false;
	}
}

const struct omcid_uni_host *omcid_uni_host_get(void)
{
	return g_host_set ? &g_host : NULL;
}

/*@ (2026-10-14) omci_api_shell_issue is gone: stock2's omci_api_scmd_run @0x4339a0 (a usock shell command, len + 1 < 257)
 * carried only ME 134 / 347's `ifup`; OUR omcid hands the OLT's addressing to netifd as a dynamic interface instead (the host
 * seam's net_set / net_remove, OMCID-FIX(ip host via netifd) in omcid_me_uni.c); MCC's "ifconfig exc up" was already an ioctl
 * (OMCID-FIX(mcc exc up ioctl)). */

/* ===================================================================================== portmap + uni2lan == */
/*@ The port map lives in ctx->portmap (omcid.h) and uni2lan / lport2port in omcid_api_qos.c — ONE copy of stock2's
 * @0x433390 / @0x4333b0 (merge 2026-10-13: the QoS and UNI groups had each built them, the UNI copy on a file-static). */

/*@ DATA (stock2 omci_api_init @0x432538, ioctl site 0x4329e8): FIO_ONU_PORTMAP_GET 0x400c0111 (12 B) once at init. */
int omci_api_uni_portmap_init(struct omci_ctx *ctx)
{
	struct onu_portmap pm;
	int rc;
	memset(&pm, 0, sizeof pm);
	rc = omci_api_issue(ctx, OMCID_IOC_ONU_PORTMAP_GET, &pm, (u32)sizeof pm);
	if (rc != 0)
		return rc;
	_Static_assert(sizeof pm == sizeof ctx->portmap, "onu_portmap == omcid_portmap");
	memcpy(&ctx->portmap, &pm, sizeof pm);
	if (ctx->portmap.cnt_lport > sizeof ctx->portmap.map)
		ctx->portmap.cnt_lport = (u8)sizeof ctx->portmap.map;   /* ours: the map holds 11 (the driver clamps to 11 too) */
	return 0;
}

/* ==================================================================================== the private maps == */
static struct omci_map g_map[OMCID_UNI_MAPS];

static int umap_find_id(const struct omci_map *m, u32 id)
{
	for (u32 i = 0; i < m->n; i++)
		if (m->id[i] == id)
			return (int)i;
	return -1;
}

int omcid_uni_map_index_get(enum omcid_uni_map t, u32 id, u32 *idx)
{
	int pos;
	if ((u32)t >= OMCID_UNI_MAPS)
		return OMCI_API_ERROR;
	pos = umap_find_id(&g_map[t], id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	*idx = g_map[t].idx[pos];
	return OMCI_API_SUCCESS;
}

/* DATA shape (4.5.0 explicit_map, as omci_map_explicit): both keys free, else an error. */
int omcid_uni_map_explicit(enum omcid_uni_map t, u32 id, u32 idx)
{
	struct omci_map *m;
	if ((u32)t >= OMCID_UNI_MAPS)
		return OMCI_API_ERROR;
	m = &g_map[t];
	if (umap_find_id(m, id) >= 0 || m->n >= OMCID_MAP_CAP)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < m->n; i++)
		if (m->idx[i] == idx)
			return OMCI_API_ERROR;
	m->id[m->n] = id;
	m->idx[m->n] = idx;
	m->n++;
	return OMCI_API_SUCCESS;
}

int omcid_uni_map_id_remove(enum omcid_uni_map t, u32 id)
{
	struct omci_map *m;
	int pos;
	if ((u32)t >= OMCID_UNI_MAPS)
		return OMCI_API_ERROR;
	m = &g_map[t];
	pos = umap_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	m->n--;
	m->id[pos] = m->id[m->n];
	m->idx[pos] = m->idx[m->n];
	return OMCI_API_SUCCESS;
}

/* MIB build / MIB reset (4.5.0 omci_api_mapper_reset empties every map). The portmap is init-time capability: kept. */
void omcid_uni_api_reset(void)
{
	memset(g_map, 0, sizeof g_map);
}

/* ========================================================================== GPE LAN-port table (PE 67) == */
/*@ each helper: table_read(67, lan, 32) -> -1 on failure; modify; table_write — its result returned. stock2 skips the
 * write when api->remote (@0x44668a / @0x446724): our omcid has no remote mode, so the write always happens. */
static int lp_rmw(struct omci_ctx *ctx, u16 lan, u32 w, u32 shift, u32 mask, u32 v)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, w, shift, mask, v);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

/*@ stock2 @0x446624 (MrLenin's "table_0x43_enable"): valid = v (byte 0 = (byte & 0x7f) | v << 7). */
int omci_api_lan_port_valid_set(struct omci_ctx *ctx, u16 lan, u8 valid)
{
	return lp_rmw(ctx, lan, LP_VALID, valid & 1u);
}

/*@ stock2 @0x4465d4: data byte 20 bit 3 = v & 1 (MrLenin put it in a header "_v751_padding" — REFUTED: the 84-B entry has
 * no such field (ioctl size 84 = 16 + 32 + 32 + 4) and the byte stock2 writes is entry+36 = data word 5). */
int omci_api_lan_port_w5b27_set(struct omci_ctx *ctx, u16 lan, u8 v)
{
	return lp_rmw(ctx, lan, LP_W5_B27, v & 1u);
}

/*@ stock2 @0x4466b8: dot1_xstate = (v == 0) (`sltiu v0,1` @0x44670a). */
int omci_api_lan_port_dot1x_state_set(struct omci_ctx *ctx, u16 lan, u8 v)
{
	return lp_rmw(ctx, lan, LP_DOT1X_STATE, v == 0 ? 1u : 0u);
}

/*@ stock2 @0x4461a0 (called from the config with the PPPoE filter attribute): pppoe_filter_enable = enable & 1. */
int omci_api_lan_port_pppoe_modify(struct omci_ctx *ctx, u16 lan, u8 enable)
{
	return lp_rmw(ctx, lan, LP_PPPOE_FILTER, enable & 1u);
}

/*@ stock2 @0x446110: queue_marking_mode = cm & 7. */
int omci_api_lan_port_queue_marking_modify(struct omci_ctx *ctx, u16 lan, u8 cm)
{
	return lp_rmw(ctx, lan, LP_QUEUE_MARKING, cm & 7u);
}

/*@ stock2 @0x446234 (lan, b1, b2, b3 on the stack): base_queue_index = b1, interworking_option = b2 & 1 (byte 19 =
 * (b2 << 7) | ...), interworking_index = b3 & 0x7f. One read, one write. */
int omci_api_lan_port_interworking_modify(struct omci_ctx *ctx, u16 lan, u8 base_queue, u8 option, u8 index)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LP_BASE_QUEUE, base_queue);
	gte_set(&e, LP_IW_OPTION, option & 1u);
	gte_set(&e, LP_IW_INDEX, index & 0x7fu);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

/* ===================================================================================== PPTP Ethernet UNI == */
static int lan_cfg_get(struct omci_ctx *ctx, u8 port, struct lan_port_cfg_751 *c)
{
	memset(c, 0, sizeof *c);
	c->index = port;
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_GET, c, (u32)sizeof *c);
}

/*@ OMCID-FIX(owner outer tag size) — W1451 QQ3 (TASKS #822), ours: the LAN port's frame size limit is what ME 11 attribute 8 says
 * (stock2: max_frame_size straight into the port config, pptp_config below) PLUS the owner's outer tag while one is placed at the
 * router's port. DATA (the spare, r697, 2026-12-05, ~/ma5671a_scratch_keep/agents/REL/r698/maxsize/RESULT.md): ICTRLL port 0
 * MAXSIZE0 — written from this value by mod_onu's lan_port_cfg_set (ictrll_max_size_pdu_type0_set), not by gpe_cfg_set's
 * pdu_size_max_eth (ICTRLG alone) — passes a frame whose length ON THE WIRE, FCS and EVERY tag included, is <= MAXSIZE: 0, 1 and
 * 2 tags alike (1496 B + FCS passed at 1500, 1497 dropped). The owner's outer tag makes each of the router's upstream frames 4
 * bytes longer than the frame the OLT sized attribute 8 for (the OLT receives it 4 bytes shorter again, S taken off), so the port
 * takes the OLT's value + 4 while such a delivery exists. Only the programmed value moves: the MIB keeps and answers the OLT's
 * (attribute 8 is the ME's data; this is the copy pptp_config hands the driver), gpe_cfg's pdu_size_max_eth (the GEM side's
 * limit, ICTRLG) keeps it. Downstream the push lengthens frames after every ingress check (the MAC's own limit is raised, never
 * lowered, by lan_port_cfg_set from this value). */
#define LAN_FS_PORTS 4u        /* (ONU_GPE_MAX_ETH_UNI) */
#define LAN_FS_MAX   9990u     /* (mod_onu's ONU_GPE_MAX_ETHERNET_FRAME_LENGTH: lan_port_cfg_set refuses more) */
static struct { bool known; u16 base; u8 extra; } g_lan_fs[LAN_FS_PORTS];

static u16 lan_frame_size(u32 lan, u16 base)
{
	u32 v = base;
	if (lan < LAN_FS_PORTS) {
		g_lan_fs[lan].known = true;
		g_lan_fs[lan].base = base;
		v += g_lan_fs[lan].extra;
	}
	return (u16)(v > LAN_FS_MAX && base <= LAN_FS_MAX ? LAN_FS_MAX : v);
}

int omci_api_lan_frame_extra_set(struct omci_ctx *ctx, u32 lan, u32 extra)
{
	struct lan_port_cfg_751 cfg;
	u8 port;
	int rc;
	if (lan >= LAN_FS_PORTS || g_lan_fs[lan].extra == extra)
		return 0;
	g_lan_fs[lan].extra = (u8)extra;
	if (!g_lan_fs[lan].known)
		return 0;   /* (ME 11 has not configured the port yet: its configuration carries it) */
	rc = omci_api_lport2port(ctx, (u8)lan, &port);
	if (rc == 0)
		rc = lan_cfg_get(ctx, port, &cfg);
	if (rc != 0 || cfg.mode == 0)
		return rc;   /* (a port not configured yet: pptp_config skips it too) */
	cfg.max_frame_size = lan_frame_size(lan, g_lan_fs[lan].base);
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &cfg, (u32)sizeof cfg);
}

static int lan_status_get(struct omci_ctx *ctx, u8 port, struct lan_port_status *s)
{
	memset(s, 0, sizeof *s);
	s->index = port;
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_STATUS_GET, s, (u32)sizeof *s);
}

static int lan_port_idx_issue(struct omci_ctx *ctx, u32 cmd, u8 port)
{
	struct lan_port_index i = { port };
	return omci_api_issue(ctx, cmd, &i, (u32)sizeof i);
}

/*@ THE HOST LINK (W1023): the LAN port that carries the SFP stick's link to the router — the physical port of logical LAN 0 (the
 * port map; port 0 when it cannot be read; the port lan0_rescue enabled, TASKS #584). On this module it carries the subscriber's
 * traffic AND the only management path (the LCT: SSH, LuCI), so omcid never takes it down by itself: ME 11's teardown leaves it
 * on (omci_api_pptp_ethernet_uni_destroy, OMCID-FIX(host link kept)) and every exit switches it on again for the states an OLT
 * or the loop detection left (omci_api_uni_host_link_keep, OMCID-FIX(host link at exit)). */
static u8 host_port(struct omci_ctx *ctx)
{
	u8 port = 0;
	if (omci_api_lport2port(ctx, 0, &port) != 0)
		port = 0;
	return port;
}

/*@ TASKS #620 (replaces config_onu's lan0_rescue, TASKS #584): at PROCESS exit, after the MIB teardown, the host link's LAN port is
 * switched on again. W1023: ME 11's teardown no longer clears it (OMCID-FIX(host link kept)), so on the plain stop / restart
 * path this enable finds the port on and changes nothing; it is what puts the port back after a state omcid was ASKED for while
 * it ran — an OLT's admin LOCK of ME 11 / UNI-G (stock2's omci_api_pptp_ethernet_uni_disabled, unchanged) or a loop-detect
 * block (ME 65528) whose recovery timer dies with the process (OMCID-FIX(no timer drain at shutdown)) — and after a failed
 * start (TASKS #666). Only at exit: while omcid runs, the OLT's lock stays in force.
 * OMCID-FIX(host link at exit): stock2 leaves the port off when it exits. Returns the ioctl's result. */
int omci_api_uni_host_link_keep(struct omci_ctx *ctx)
{
	return lan_port_idx_issue(ctx, OMCID_IOC_LAN_PORT_ENABLE, host_port(ctx));
}

/*@ DATA (stock2 omci_api_pptp_ethernet_uni_lan_is_available @0x43f08c, string 0x48ea60; 7.5.1 only): uni2lan fails -> 0;
 * uni2port fails -> 1 (sic, `li v1,1` @0x43f11a); FIO_LAN_PORT_CFG_GET (physical port) fails -> 0; else (mode != OFF).
 * Its answer decides whether ME 11 is hidden from the MIB upload (ME 11 init @0x421ede). */
int omci_api_pptp_ethernet_uni_lan_is_available(struct omci_ctx *ctx, u16 me_id)
{
	struct lan_port_cfg_751 c;
	u8 lan, port;
	if (omci_api_uni2lan(ctx, me_id, &lan) != 0)
		return 0;
	if (omci_api_lport2port(ctx, lan, &port) != 0)
		return 1;
	if (lan_cfg_get(ctx, port, &c) != 0)
		return 0;
	return c.mode != 0 ? 1 : 0;
}

/*@ CONFIRMED (stock2 omci_api_pptp_ethernet_uni_create @0x43f300, string 0x48ea3c; = MrLenin l.413-436): uni2lan, then
 * explicit_map(PPTP Eth UNI -> IDX (27), me_id, lan) — its result returned. No ioctl. */
int omci_api_pptp_ethernet_uni_create(struct omci_ctx *ctx, u16 me_id)
{
	u8 lan;
	int rc = omci_api_uni2lan(ctx, me_id, &lan);
	if (rc != 0)
		return rc;
	return omci_map_explicit(ctx, OMCI_MAP_PPTPETHUNI, me_id, lan);
}

/*@ CORRECTED vs MrLenin (stock2 omci_api_pptp_ethernet_uni_destroy @0x43f36c, string 0x48ea18): map 27 lookup (miss ->
 * its error); uni2port (MrLenin used the logical index for the ioctls); valid bit cleared through the table helper
 * @0x446624 (result ignored); FIO_LAN_PORT_CFG_GET on the PHYSICAL port (failure returned); mode OFF -> "isn't configured
 * yet" and no SET; else uni_port_en = 0 + FIO_LAN_PORT_CFG_SET (failure returned); finally id_remove(27).
 * OMCID-FIX(host link kept) — W1023 (W1020 O4, W1022 20 / 53), W1035 (W1042 F1): on the HOST LINK's port (host_port above)
 * neither the GPE LAN-port row's valid clear (table 67: the row's RMW) nor the CFG_GET / uni_port_en = 0 CFG_SET pair is made —
 * only the map entry is removed. The UNI is still gone from the data path: its bridge, GEM and VLAN state is torn down by those
 * MEs' own shutdowns. W1023 kept the valid clear, and with the row invalid the GPE takes nothing in from the port: lct0's rx
 * froze at a stop of omcid and for a moment at every re-registration (W1042, measured on the spare: row 0 c0000040 ->
 * 40000040; writing it back to c0000040 with omcid still stopped brought ping and ssh back at once). Stock2 cleared both at
 * EVERY teardown: a stop of omcid, a crash-loop's every exit, and every in-process MIB rebuild (an OLT MIB reset, a
 * re-registration) took the router's link down — the port disabled, its SGMII module deactivated — and the router saw 1 -> 0
 * -> 1 for ~3 s at each re-registration (W1022 20, 53). The exit's re-enable (host_link_keep) only put it back afterwards, and
 * a re-enable re-activates the port only when the driver's cached link status was zeroed first (W795 §0: the per-port
 * handler's update is gated on the PON line flag): a remedy that depends on timing. Now no teardown takes the link down. */
int omci_api_pptp_ethernet_uni_destroy(struct omci_ctx *ctx, u16 me_id)
{
	struct lan_port_cfg_751 c;
	u32 idx = 0;
	u8 port;
	int rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_api_lport2port(ctx, (u8)idx, &port);
	if (rc != 0) {
		if (pon_hal_is_active())
			return omci_map_id_remove(ctx, OMCI_MAP_PPTPETHUNI, me_id);
		return rc;
	}
	if (port == host_port(ctx))
		return omci_map_id_remove(ctx, OMCI_MAP_PPTPETHUNI, me_id);   /*@ OMCID-FIX(host link kept) */
	(void)omci_api_lan_port_valid_set(ctx, (u16)idx, 0);
	rc = lan_cfg_get(ctx, port, &c);
	if (rc != 0)
		return rc;
	if (c.mode != 0) {
		c.uni_port_en = 0;
		rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &c, (u32)sizeof c);
		if (rc != 0)
			return rc;
	}
	return omci_map_id_remove(ctx, OMCI_MAP_PPTPETHUNI, me_id);
}

/*@ stock2 omci_api_pptp_ethernet_uni_config @0x43e870 (string 0x48e9d0), its args (lan, expected_type, auto_detect_cfg,
 * ethernet_loopback, max_frame_size, pppoe_filter) CONFIRMED against the caller _update @0x43f58e. Body CORRECTED vs
 * MrLenin's reconstruction in four places (stock2 followed):
 *   (1) the ioctls address the PHYSICAL port (uni2port) and the read order is CAPABILITY_GET, CFG_GET, (mode OFF -> 0),
 *       LOOP_GET, GPE_CFG_GET (DATA @0x43e8c2..0x43ea26; the harness trace ioctl #29-#33 shows the same order);
 *   (2) loopback 3 sets phy_egress_loop_en + mac_swap_en (mac_egress_loop_en when the port mode is 5, RGMII MAC), not
 *       phy_ingress_loop_en; loopback 0 clears the same fields (@0x43ea7e-0x43eaa8);
 *   (3) the EXPECTED TYPE is CHECKED against the port's configured speed_mode, not written: 0 any; 22 needs speed 1;
 *       23 speed 2-3; 24 speed 1-2; 47 speed 1-2 or 4-5; a mismatch or any other type -> -1 (@0x43eaf2-0x43eb3a);
 *   (4) the restore paths: a failed CFG_SET or CAPABILITY_SET (other than -6006 = not supported, which carries on)
 *       restores CFG + LOOP; a failed GPE_CFG_SET restores GPE + CAPABILITY + CFG + LOOP; a failed LOOP_SET restores
 *       LOOP; the failing call's code is returned.
 * The auto-detect table (CONFIRMED vs MrLenin's) writes the capability flags; 0x00 (auto) also forces TBI-PHY 2.5G full
 * (gmux 4, mode 15, duplex 1, flow 4, speed 5, autoneg 3) and 0x03 (1000 full) TBI-MAC 1G (gmux 4, mode 14, duplex 1,
 * flow 4, speed 4, autoneg 0) — the literal values @0x43ef56-0x43ef76 / @0x43eb90-0x43ebaa.
 * OMCID-FIX(host lane own) — W1433 AU6: on the HOST LINK's port (host_port: the router's SGMII lane) the lane omcid programs
 * is ALWAYS the 0x00 lane above (TBI auto-detect 2.5G), whatever attribute 3 holds or an OLT Sets it to: stock2 reached it
 * through the template's 0x00 at every MIB build, so every unit programs byte for byte what it did; only an OLT's non-zero
 * value differs — stock2's 0x03 dropped a 2.5G router lane to 1G fixed, the module's only management path and the
 * subscriber's traffic. The OLT's value is still stored and answered (ME 11 attribute 3) and still selects the capability
 * flags. The 0x00 lane's six values have ONE home, src/common/omng_host_lane.h (TASKS #868, W1441 LP): the boot programs the
 * same lane on this port when sgmii_mode is auto (config_onu boot, #CLONE-DELTA(native bring-up) D-34), so the CFG_SET below
 * equals the stored record outside max_frame_size and mod_onu skips the set-up (no disable / re-enable of the router's lane at
 * omcid's start; t_uni_boot_lane). An explicit sgmii_mode's lane is replaced here, as on stock2. Any other LAN port keeps
 * stock2's arms.
 * The PPPoE filter goes to the
 * LAN-port table (@0x43ebb0, result ignored) before the SETs; max_frame_size into the port config AND gpe_cfg's
 * pdu_size_max_eth. */
static int pptp_config(struct omci_ctx *ctx, u8 lan, u8 expected, u8 auto_detect, u8 loopback, u16 max_frame, u8 pppoe)
{
	struct lan_port_capability_cfg cap_old, cap;
	struct lan_port_cfg_751 cfg_old, cfg;
	struct lan_loop_cfg loop_old, loop;
	struct gpe_cfg gpe_old, gpe;
	u8 port;
	bool ok, host;
	int rc = omci_api_lport2port(ctx, lan, &port);
	if (rc != 0)
		return pon_hal_is_active() ? 0 : rc;
	memset(&cap_old, 0, sizeof cap_old);
	cap_old.index = port;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CAP_GET, &cap_old, (u32)sizeof cap_old);
	if (rc != 0)
		return rc;
	cap = cap_old;
	rc = lan_cfg_get(ctx, port, &cfg_old);
	if (rc != 0)
		return rc;
	cfg = cfg_old;
	if (cfg.mode == 0)
		return 0;                       /* "lan port %d isn't configured yet, skip configuration" (0x48e438) */
	memset(&loop_old, 0, sizeof loop_old);
	loop_old.index = port;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_CFG_GET, &loop_old, (u32)sizeof loop_old);
	if (rc != 0)
		return rc;
	loop = loop_old;
	memset(&gpe_old, 0, sizeof gpe_old);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_CFG_GET, &gpe_old, (u32)sizeof gpe_old);
	if (rc != 0)
		return rc;
	gpe = gpe_old;

	if (loopback == 0 || loopback == 3) {
		u32 v = loopback == 3 ? 1u : 0u;
		if (cfg.mode == 5) {
			loop.mac_egress_loop_en = v;
		} else {
			loop.phy_egress_loop_en = v;
			loop.mac_swap_en = v;
		}
	} else {
		return -1;                      /* "loopback error" */
	}

	switch (expected) {
	case 0:  ok = true; break;
	case 22: ok = cfg.speed_mode == 1; break;
	case 23: ok = cfg.speed_mode - 2u < 2u; break;
	case 24: ok = cfg.speed_mode - 1u < 2u; break;
	case 47: ok = cfg.speed_mode - 1u < 2u || cfg.speed_mode - 4u < 2u; break;
	default: return -1;                 /* "unsupported expected type" */
	}
	if (!ok)
		return -1;                      /* "expected type %d mismatches speed %d" */

#define CAP5(f, h, m10, m100, m1000) \
	do { cap.full_duplex = (f); cap.half_duplex = (h); cap.mbit_10 = (m10); cap.mbit_100 = (m100); cap.mbit_1000 = (m1000); } while (0)
#define LANE_TBI_AUTO() \
	do { cfg.gmux_mode = OMNG_HOST_LANE_GMUX; cfg.mode = OMNG_HOST_LANE_MODE; cfg.duplex_mode = OMNG_HOST_LANE_DUPLEX; \
	     cfg.flow_control_mode = OMNG_HOST_LANE_FLOW; cfg.speed_mode = OMNG_HOST_LANE_SPEED; \
	     cfg.autoneg_mode = OMNG_HOST_LANE_ANEG; } while (0)
	host = port == host_port(ctx);   /*@ OMCID-FIX(host lane own): the router's lane never follows the OLT's value */
	switch (auto_detect) {
	case 0x00:
		CAP5(1, 1, 1, 1, 1);
		LANE_TBI_AUTO();
		break;
	case 0x01: CAP5(1, 0, 1, 0, 0); break;
	case 0x02: CAP5(1, 0, 0, 1, 0); break;
	case 0x03:
		CAP5(1, 0, 0, 0, 1);
		cfg.gmux_mode = 4; cfg.mode = 14; cfg.duplex_mode = 1; cfg.flow_control_mode = 4; cfg.speed_mode = 4;
		cfg.autoneg_mode = 0;
		break;
	case 0x04: CAP5(1, 0, 1, 1, 1); break;
	case 0x10: CAP5(1, 1, 1, 0, 0); break;
	case 0x11: CAP5(0, 1, 1, 0, 0); break;
	case 0x12: CAP5(0, 1, 0, 1, 0); break;
	case 0x13: CAP5(0, 1, 0, 0, 1); break;
	case 0x14: CAP5(0, 1, 1, 1, 1); break;
	case 0x20: CAP5(1, 1, 0, 0, 1); break;
	case 0x30: CAP5(1, 1, 0, 1, 0); break;
	default:   return -1;               /* "auto_detect_cfg error" */
	}
#undef CAP5
	if (host)
		LANE_TBI_AUTO();   /*@ OMCID-FIX(host lane own): the 0x00 lane under every value */
#undef LANE_TBI_AUTO

	(void)omci_api_lan_port_pppoe_modify(ctx, lan, pppoe);
	cfg.max_frame_size = lan_frame_size(lan, max_frame);   /*@ OMCID-FIX(owner outer tag size): the OLT's value (+ 4) */
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &cfg, (u32)sizeof cfg);
	if (rc != 0)
		goto restore_cfg;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CAP_SET, &cap, (u32)sizeof cap);
	if (rc != 0 && rc != -6006)
		goto restore_cfg;
	gpe.pdu_size_max_eth = max_frame;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_CFG_SET, &gpe, (u32)sizeof gpe);
	if (rc != 0) {
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_CFG_SET, &gpe_old, (u32)sizeof gpe_old);
		(void)omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CAP_SET, &cap_old, (u32)sizeof cap_old);
		goto restore_cfg;
	}
	loop.index = port;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_CFG_SET, &loop, (u32)sizeof loop);
	if (rc != 0)
		goto restore_loop;
	return 0;
restore_cfg:
	(void)omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &cfg_old, (u32)sizeof cfg_old);
restore_loop:
	(void)omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_CFG_SET, &loop_old, (u32)sizeof loop_old);
	return rc;
}

/*@ CONFIRMED (stock2 omci_api_pptp_ethernet_uni_update @0x43f4c8, string 0x48e9f4; = MrLenin l.632-679): the 10-argument
 * 7.5.1 signature (no admin state); map 27 lookup (miss -> its error); _config; a config error is reported through
 * error_notify(11, me_id, UPDATE, rc) @0x4342ec and returned. dte_dce_ind / pause_time / bridged_ip_ind / power_control
 * are only logged (DATA: never passed on). TODO (event subsystem): the error_notify event stock2 posts. */
int omci_api_pptp_ethernet_uni_update(struct omci_ctx *ctx, u16 me_id, u8 expected_type, u8 auto_detect_cfg,
				      u8 ethernet_loopback, u16 max_frame_size, u8 dte_dce_ind, u16 pause_time,
				      u8 bridged_ip_ind, u8 pppoe_filter, u8 power_control)
{
	u32 idx = 0;
	int rc;
	(void)dte_dce_ind; (void)pause_time; (void)bridged_ip_ind; (void)power_control;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	return pptp_config(ctx, (u8)idx, expected_type, auto_detect_cfg, ethernet_loopback, max_frame_size, pppoe_filter);
}

/*@ CORRECTED vs MrLenin (stock2 @0x43f25c, the admin-UNLOCK path of ME 11 @0x421d1a and ME 329 @0x426d06): lan_is_available
 * first (0 -> return 0, nothing done — MrLenin lacked it); map 27 lookup; uni2port; FIO_LAN_PORT_STATUS_GET on the physical
 * port; uni_port_en == 0 -> FIO_LAN_PORT_ENABLE; then the table: valid = 1 (@0x446624) and data word 5 bit 27 = 0
 * (@0x4465d4) — MrLenin's "auth bit in a header" is REFUTED (no such header; see omci_api_lan_port_w5b27_set). */
int omci_api_pptp_ethernet_uni_enabled(struct omci_ctx *ctx, u16 me_id)
{
	struct lan_port_status st;
	u32 idx = 0;
	u8 port;
	int rc;
	if (!omci_api_pptp_ethernet_uni_lan_is_available(ctx, me_id))
		return 0;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_api_lport2port(ctx, (u8)idx, &port);
	if (rc != 0)
		return pon_hal_is_active() ? 0 : rc;
	rc = lan_status_get(ctx, port, &st);
	if (rc != 0)
		return rc;
	if (st.uni_port_en == 0) {
		rc = lan_port_idx_issue(ctx, OMCID_IOC_LAN_PORT_ENABLE, port);
		if (rc != 0)
			return rc;
	}
	rc = omci_api_lan_port_valid_set(ctx, (u16)idx, 1);
	if (rc != 0)
		return rc;
	return omci_api_lan_port_w5b27_set(ctx, (u16)idx, 0);
}

/*@ CORRECTED vs MrLenin (stock2 @0x43f1a8, the admin-LOCK path of ME 11 / 264 / 329): lan_is_available (0 -> 0); the
 * PPTP-LCT map (28) is consulted first — when this UNI is ALSO the LCT port only word-5 bit 27 is set (@0x43f1e8) and the
 * port stays up; otherwise uni2port, STATUS_GET, uni_port_en -> FIO_LAN_PORT_DISABLE, then valid = 0. */
int omci_api_pptp_ethernet_uni_disabled(struct omci_ctx *ctx, u16 me_id)
{
	struct lan_port_status st;
	u32 idx = 0, lct = 0;
	int rc_lct, rc;
	u8 port;
	if (!omci_api_pptp_ethernet_uni_lan_is_available(ctx, me_id))
		return 0;
	rc_lct = omcid_uni_map_index_get(OMCID_UNI_MAP_LCT, me_id, &lct);
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	if (rc_lct == OMCI_API_SUCCESS)
		return omci_api_lan_port_w5b27_set(ctx, (u16)idx, 1);
	rc = omci_api_lport2port(ctx, (u8)idx, &port);
	if (rc != 0)
		return pon_hal_is_active() ? 0 : rc;
	rc = lan_status_get(ctx, port, &st);
	if (rc != 0)
		return rc;
	if (st.uni_port_en != 0) {
		rc = lan_port_idx_issue(ctx, OMCID_IOC_LAN_PORT_DISABLE, port);
		if (rc != 0)
			return rc;
	}
	return omci_api_lan_port_valid_set(ctx, (u16)idx, 0);
}

/*@ CORRECTED vs MrLenin (stock2 omci_api_pptp_ethernet_uni_oper_state_get @0x43f6b4, string 0x48e970; the attr-6 get hook
 * @0x421d94): *oper = 1 first; map 27, uni2port; FIO_LAN_PORT_CFG_GET (NOT the status): -6012 -> 0 with oper 1, other
 * failures -> -1; oper = (mode == OFF) ? 1 (disabled) : 0. MrLenin derived it from the link status. */
int omci_api_pptp_ethernet_uni_oper_state_get(struct omci_ctx *ctx, u16 me_id, u8 *oper)
{
	struct lan_port_cfg_751 c;
	u32 idx = 0;
	u8 port;
	int rc;
	*oper = 1;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_api_lport2port(ctx, (u8)idx, &port);
	if (rc != 0)
		return pon_hal_is_active() ? 0 : rc;
	rc = lan_cfg_get(ctx, port, &c);
	if (rc != 0)
		return rc == -6012 ? 0 : -1;
	*oper = c.mode == 0 ? 1 : 0;
	return 0;
}

/*@ CORRECTED vs MrLenin (stock2 omci_api_pptp_ethernet_uni_sensed_type_get @0x43f7ac, string 0x48e944; the attr-2 get hook
 * @0x421df0 runs it only while Expected type is 0): *sensed = 0; map 27, uni2port; FIO_LAN_PORT_CFG_GET: -6012 -> 0, other
 * failures returned; then by the configured speed_mode (jump table @0x43f888): 1 -> 22 (10BASE-T), 2/3 -> 23 (100BASE-T),
 * 4/5 -> 47 (10/100/1000BASE-T), 0 (auto) -> 24 (10/100BASE-T) for an EPHY / RMII / MII / TMII port (mode 2, 6, 7, 10-13)
 * else 47; speed >= 6 -> -1. MrLenin derived it from the link status. */
int omci_api_pptp_ethernet_uni_sensed_type_get(struct omci_ctx *ctx, u16 me_id, u8 *sensed)
{
	struct lan_port_cfg_751 c;
	u32 idx = 0;
	u8 port;
	int rc;
	*sensed = 0;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_api_lport2port(ctx, (u8)idx, &port);
	if (rc != 0)
		return pon_hal_is_active() ? 0 : rc;
	rc = lan_cfg_get(ctx, port, &c);
	if (rc != 0)
		return rc == -6012 ? 0 : rc;
	switch (c.speed_mode) {
	case 1: *sensed = 22; break;
	case 2: case 3: *sensed = 23; break;
	case 4: case 5: *sensed = 47; break;
	case OMCID_LAN_SPEED_10000: *sensed = 49; break;   /* ours: the PRX300 10GBASE-R port (omcid_uni.h) */
	case 0:
		*sensed = (c.mode == 2 || c.mode - 6u < 2u || c.mode - 10u < 4u) ? 24 : 47;
		break;
	default:
		return -1;
	}
	return 0;
}

/*@ omci_api_dotx_port_ext_pkg_pptp_eth_uni_update (stock2 @0x4434f0) lives in omcid_api_misc.c with its full 7-argument
 * signature (merge 2026-10-13: the UNI and misc groups had each built it, byte-identical in behaviour). ME 11's init calls
 * it with (0, 3) (@0x421f4c); kept faithful: the state sent is always 0 = the port is not blocked. */

/* ================================================================================================= VEIP == */
/*@ CONFIRMED vs MrLenin's 8311 omci_api_veip.c in shape (stock2 omci_api_veip_create @0x43fa50, string 0x48eaa4..): uni2lan;
 * explicit_map(VEIP -> IDX (30), me_id, lan). No ioctl. */
int omci_api_veip_create(struct omci_ctx *ctx, u16 me_id)
{
	u8 lan;
	int rc = omci_api_uni2lan(ctx, me_id, &lan);
	(void)ctx;
	if (rc != 0)
		return rc;
	return omcid_uni_map_explicit(OMCID_UNI_MAP_VEIP, me_id, lan);
}

/*@ stock2 omci_api_veip_destroy @0x43fabc: id_remove(30, me_id) — its result returned. */
int omci_api_veip_destroy(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx;
	return omcid_uni_map_id_remove(OMCID_UNI_MAP_VEIP, me_id);
}

/* almd (stock2 0x435694): the pairs of this group's file-static maps, with stock2's mapper type (omcid_uni.h) */
void omcid_uni_maps_visit(omci_map_visit_fn fn, void *user)
{
	static const u32 stype[OMCID_UNI_MAPS] = { 28, 30, 31, 29 };   /* LCT, VEIP, xDSL, LCT meter */
	if (!fn)
		return;
	for (u32 t = 0; t < OMCID_UNI_MAPS; t++)
		for (u32 i = 0; i < g_map[t].n; i++)
			fn(user, stype[t], g_map[t].id[i], g_map[t].idx[i]);
}
