// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the actual PON RX function with a byte FIFO in place of kfifo. */
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
#define ETH_ALEN 6
#define SATURN_PKT_MAX_LEN 2048
#define SATURN_PON_MODE_GPON 3
#define READ_ONCE(v) (v)
#define spin_lock_irqsave(lock, flags) ((flags) = 0)
#define spin_unlock_irqrestore(lock, flags) ((void)(flags))
#define wake_up_interruptible(wait) ((void)0)
#define kfifo_avail(fifo) (sizeof(data_out) - used)
#define kfifo_in(fifo, bytes, len) do { memcpy(data_out + used, bytes, len); used += len; } while (0)
static u8 data_out[2048];
static size_t used;
static struct saturn_pon {
	unsigned long oam_epoch, omci_rx_pkts;
	int mode;
	u8 mac_addr[6];
} pon, *g_saturn_pon = &pon;
#include "oam-rx.inc"

int main(void)
{
	u8 f[64] = { 1, 0x80, 0xc2, 0, 0, 2, 2, 0, 0, 0, 0, 1, 0x88, 9, 3 };
	u16 len;

	pon.oam_epoch = 1;
	for (int i = 0; i < 64; i++) {
		bool match = i == 7 || i == 24 || i == 25;

		used = 0;
		assert(ca_saturn_pon_rx_pkt(f, 60, i, 7) == match);
		assert(used == (match ? 62 : 0));
		if (match)
			assert(!memcmp(data_out + 2, f, 60));
	}
	assert(!ca_saturn_pon_rx_pkt(f, 17, 7, 0));
	f[14] = 1;
	assert(!ca_saturn_pon_rx_pkt(f, 60, 7, 0));
	f[14] = 3;
	f[12] = 0x81;
	assert(!ca_saturn_pon_rx_pkt(f, 60, 24, 0));
	assert(pon.omci_rx_pkts == 3);
	used = 0;
	pon.oam_epoch = 2;
	pon.mode = 4;
	assert(!ca_saturn_pon_rx_pkt(f, 60, 24, 0));
	f[12] = 0xff;
	f[13] = 0xf1;
	f[19] = 0x0a;
	assert(ca_saturn_pon_rx_pkt(f, 64, 7, 0));
	memcpy(&len, data_out, sizeof(len));
	assert(len == 48 && used == 50 && !memcmp(data_out+2, f+16, 48));
	puts("EPON OAM ingress, WAN isolation and GPON OMCI decapsulation passed");
}
