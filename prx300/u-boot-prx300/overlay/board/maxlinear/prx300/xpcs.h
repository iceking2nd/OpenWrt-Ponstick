/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef PRX300_XPCS_H
#define PRX300_XPCS_H

#include <linux/types.h>

enum prx_xpcs_mode {
	PRX_XPCS_10G_KR = 0,
	PRX_XPCS_10G_XAUI = 1,
	PRX_XPCS_1G_XAUI = 2,
	PRX_XPCS_2P5G_SGMII = 3,
};

enum prx_xpcs_mode prx300_xpcs_parse_mode(const char *s);
const char *prx300_xpcs_mode_name(enum prx_xpcs_mode mode);
int prx300_xpcs_init_all(enum prx_xpcs_mode lan0_mode, enum prx_xpcs_mode lan1_mode);
bool prx300_xpcs_lan1_link_up(void);

#endif /* PRX300_XPCS_H */
