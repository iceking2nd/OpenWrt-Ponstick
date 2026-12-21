/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * Cortina Access Saturn (CA8271S) Multi-Mode PON Driver Interface
 * Supports XG-PON1, XGS-PON, GPON, 10G/10G-EPON, 10G/1G-EPON, and 1G-EPON.
 */

#ifndef _CA_SATURN_PON_H_
#define _CA_SATURN_PON_H_

#include <linux/types.h>

struct platform_device;

/* Matches scfg.txt CFG_ID_PON_MAC_MODE numbering */
enum saturn_pon_mode {
	SATURN_PON_MODE_OFF		= -1,
	SATURN_PON_MODE_EPON_1G		= 0,
	SATURN_PON_MODE_EPON_D10G	= 1,	/* 10G DS / 1G US */
	SATURN_PON_MODE_EPON_BI10G	= 2,	/* 10G DS / 10G US */
	SATURN_PON_MODE_GPON		= 3,	/* 2.5G DS / 1.25G US */
	SATURN_PON_MODE_XGPON1		= 4,	/* 10G DS / 2.5G US */
	SATURN_PON_MODE_XGSPON		= 5,	/* 10G DS / 10G US */
	SATURN_PON_MODE_MAX		= 6,
};

#if IS_ENABLED(CONFIG_CA_SATURN_PON)
int ca_saturn_pon_probe(struct platform_device *pdev);
void ca_saturn_pon_remove(struct platform_device *pdev);
#else
static inline int ca_saturn_pon_probe(struct platform_device *pdev)
{
	return 0;
}
static inline void ca_saturn_pon_remove(struct platform_device *pdev)
{
}
#endif

#endif /* _CA_SATURN_PON_H_ */
