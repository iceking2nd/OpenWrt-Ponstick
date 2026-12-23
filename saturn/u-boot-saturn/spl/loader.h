/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef SATURN_LOADER_H
#define SATURN_LOADER_H
#include <stdint.h>
#define SNAPSHOT ((uint8_t *)0xa1000000u)
#define SNAPSHOT_SIZE (4u << 20)
#define BL33_DST ((uint8_t *)0xa4000000u)
enum load_status {
	QSPI_TIMEOUT = 0x200, NAND_BUSY, NAND_ID, NAND_CONFIG, NAND_ECC, NAND_BAD,
	FIP_COPIES, FIP_SIGNATURE, FIP_BINDING, FIP_DIGEST, FIP_REFERENCE, LOAD_DIGEST,
	BL33_RETURNED, NAND_RESET, NAND_TIMING
};
int nand_snapshot(uint8_t *dst, volatile uint32_t *corrected);
int verify_stock(const uint8_t *snapshot);
int load_verified(const uint8_t *snapshot);
int spl_delay(uint32_t us);
void sync_stock(void);
void enter_stock(void);
#endif
