/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef SATURN_SPL_DDR_H
#define SATURN_SPL_DDR_H
#include <stdint.h>

enum ddr_status {
	DDR_OK, DDR_PROFILE, DDR_TIMER, DDR_PLL, DDR_RZQ, DDR_ZQ,
	DDR_CONTROLLER, DDR_LEVEL, DDR_DIAG, DDR_WRITE, DDR_GATE,
	DDR_READ, DDR_VERIFY, DDR_MEMORY
};

struct ddr_report {
	uint32_t rzq, zq[2], strobe[2], write_pi, gate[2], min_eye;
	uint32_t bad_address, expected, observed;
};

/* Cold start only. Caller, stack and report must reside outside DRAM. */
enum ddr_status saturn_ddr_init(struct ddr_report *report);
#endif
