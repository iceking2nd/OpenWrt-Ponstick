// SPDX-License-Identifier: GPL-2.0-only
/* Host-side tests for Cortina PER_MDIO C45 + Marvell 88X3310 helpers. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "ca_saturn_mvl88x3310.h"

int main(void)
{
	/* PER_MDIO Clause 45 address word encoding (verified against ca-plat-kernel.ko) */
	assert(ca_saturn_mdio_c45_addr_word(16, 1, PER_MDIO_OP_ADDR, false) ==
	       0x00010110U);
	assert(ca_saturn_mdio_c45_addr_word(16, 1, PER_MDIO_OP_READ, true) ==
	       0x000d8110U);
	assert(ca_saturn_mdio_c45_addr_word(16, 3, PER_MDIO_OP_WRITE, false) ==
	       0x00050310U);
	assert(ca_saturn_mdio_c45_addr_word(16, 31, PER_MDIO_OP_WRITE, false) ==
	       0x00051f10U);

	/* PER_MDIO prescaler (125 MHz / (2 * khz)) */
	assert(ca_saturn_mdio_prescale(4000U) == (15U << 16));
	assert(ca_saturn_mdio_prescale(2500U) == (24U << 16));
	assert(ca_saturn_mdio_prescale(0U) == 0U);
	assert(ca_saturn_mdio_prescale(25000U) == 0U);

	/* Marvell 88X3310 PHY ID matching */
	assert(ca_saturn_mvl_id_match(0x002bU, 0x09abU));
	assert(ca_saturn_mvl_id_match(0x002bU, 0x09a0U));
	assert(!ca_saturn_mvl_id_match(0xffffU, 0xffffU));
	assert(!ca_saturn_mvl_id_match(0x001cU, 0xc900U));

	/* .hdr validation and 16-bit byte-sum RAM checksum */
	{
		u8 hdr[40];

		memset(hdr, 0, sizeof(hdr));
		hdr[0] = 8; /* payload length = 8 bytes */
		hdr[32] = 0x12; hdr[33] = 0x34;
		hdr[34] = 0xab; hdr[35] = 0xcd;
		hdr[36] = 0x01; hdr[37] = 0x02;
		hdr[38] = 0xff; hdr[39] = 0x01;

		assert(ca_saturn_mvl_hdr_valid(hdr, sizeof(hdr)));
		assert(!ca_saturn_mvl_hdr_valid(hdr, 32));
		assert(!ca_saturn_mvl_hdr_valid(hdr, 39));
		hdr[0] = 10; /* mismatching header length */
		assert(!ca_saturn_mvl_hdr_valid(hdr, sizeof(hdr)));

		assert(ca_saturn_mvl_ram_checksum(hdr + 32, 8) ==
		       ((0x12 + 0x34 + 0xab + 0xcd + 0x01 + 0x02 + 0xff + 0x01) & 0xffffU));
	}

	/* 88X3310 PCS CSSR1 (3.8008) copper link / speed / duplex decoding */
	{
		struct ca_mvl_status st;

		/* Link down */
		ca_saturn_mvl_decode_cssr1(0x8000U, &st);
		assert(!st.link_up && st.speed_mbps == -1);

		/* 1G Full: hi=2 (0x8000), duplex=1 (0x2000), resolved (0x0800), up (0x0400) */
		ca_saturn_mvl_decode_cssr1(0xac00U, &st);
		assert(st.link_up && st.full_duplex && st.speed_mbps == 1000 &&
		       st.usxgmii_code == USXGMII_SPEED_1G);

		/* 2.5G Full: hi=3 (0xc000), lo=1 (0x0004) */
		ca_saturn_mvl_decode_cssr1(0xec04U, &st);
		assert(st.link_up && st.full_duplex && st.speed_mbps == 2500 &&
		       st.usxgmii_code == USXGMII_SPEED_2G5);

		/* 5G Full: hi=3 (0xc000), lo=2 (0x0008) */
		ca_saturn_mvl_decode_cssr1(0xec08U, &st);
		assert(st.link_up && st.full_duplex && st.speed_mbps == 5000 &&
		       st.usxgmii_code == USXGMII_SPEED_5G);

		/* 10G Full: hi=3 (0xc000), lo=0 (0x0000) */
		ca_saturn_mvl_decode_cssr1(0xec00U, &st);
		assert(st.link_up && st.full_duplex && st.speed_mbps == 10000 &&
		       st.usxgmii_code == USXGMII_SPEED_10G);

		/* 100M Full: hi=1 (0x4000) */
		ca_saturn_mvl_decode_cssr1(0x6c00U, &st);
		assert(st.link_up && st.full_duplex && st.speed_mbps == 100 &&
		       st.usxgmii_code == USXGMII_SPEED_100M);
	}

	assert(ca_saturn_usxgmii_code_to_mbps(USXGMII_SPEED_10G) == 10000);
	assert(ca_saturn_usxgmii_code_to_mbps(USXGMII_SPEED_5G) == 5000);
	assert(ca_saturn_usxgmii_code_to_mbps(USXGMII_SPEED_2G5) == 2500);
	assert(ca_saturn_usxgmii_code_to_mbps(USXGMII_SPEED_1G) == 1000);
	assert(ca_saturn_usxgmii_code_to_mbps(USXGMII_SPEED_100M) == 100);
	assert(ca_saturn_usxgmii_code_to_mbps(USXGMII_SPEED_10M) == 10);
	assert(ca_saturn_usxgmii_code_to_mbps(7) == -1);

	puts("Saturn Marvell 88X3310 / PER_MDIO helper checks passed");
	return 0;
}
