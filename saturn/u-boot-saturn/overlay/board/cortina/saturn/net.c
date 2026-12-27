// SPDX-License-Identifier: GPL-2.0+
/* CA8271S RAM console. Polled Port 6 only, no PON protocol processing. */
#include <config.h>
#include <command.h>
#include <console.h>
#include <dm.h>
#include <env.h>
#include <errno.h>
#include <image.h>
#include <net.h>
#include <stdio.h>
#include <vsprintf.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/ctype.h>
#include <linux/string.h>
#include <u-boot/crc.h>
#include "ca_saturn_xfi_tbl.h"
#include "regs.h"
#include "boot.h"

/* DMA descriptors and buffers must always use KSEG1. */
struct ca_saturn_priv {
	struct ca_tx_desc *tx_ring;
	u32 tx_ring_dma, tx_wptr, epp_fifo_dma, rx_pool_dma;
	u32 rx_rdptr[EPP_VOQ_COUNT];
	enum ca_xfi_mode xfi_mode;
	bool initialized, running, failed;
	u32 rx, tx, drops, next;
};

static struct ca_saturn_priv ni;
#ifdef CONFIG_SATURN_BL33
static int link_timeout_ms = 5000;
void saturn_set_link_timeout(int ms) { link_timeout_ms = ms > 0 ? ms : 5000; }
#endif
#ifdef CONFIG_SATURN_BL33
struct saturn_dma {
	u32 rx_fifo[EPP_VOQ_COUNT][EPP_FIFO_BYTES / 4] __aligned(512);
	u8 rx_pool[RX_BUF_COUNT][RX_BUF_SIZE] __aligned(2048);
	struct ca_tx_desc tx_desc[TX_RING_SIZE] __aligned(512);
	u32 tx_hdr[4] __aligned(128);
	u8 tx_data[TX_BUF_SIZE] __aligned(128);
};
#define SATURN_DMA ((struct saturn_dma *)0xa3000000UL)
#define fifo (SATURN_DMA->rx_fifo)
#define pool (SATURN_DMA->rx_pool)
#define ring (SATURN_DMA->tx_desc)
#define header (SATURN_DMA->tx_hdr)
#define frame (SATURN_DMA->tx_data)
#else
static u32 fifo[EPP_VOQ_COUNT][EPP_FIFO_BYTES / 4] __aligned(512);
static u8 pool[RX_BUF_COUNT][RX_BUF_SIZE] __aligned(2048);
static struct ca_tx_desc ring[TX_RING_SIZE] __aligned(512);
static u32 header[4] __aligned(128);
static u8 frame[TX_BUF_SIZE] __aligned(128);
#endif
static u8 packet[RX_BUF_SIZE] __aligned(128);

static inline u32 physical(const void *ptr)
{
	return (ulong)ptr & 0x1fffffff;
}

static inline u32 ne_rd(struct ca_saturn_priv *p, u32 off)
{
	return *(volatile u32 *)(SATURN_NE_BASE + off);
}

static inline void ne_wr(struct ca_saturn_priv *p, u32 off, u32 v)
{
	/* Stop issuing table writes after a timeout. Still allow shutdown. */
	if (!p->failed || off == XGE1_OFF + XGE_RX_CFG ||
	    off == XGE1_OFF + XGE_TX_CFG || off == QM_CFG0 || off == DMA_LSO_VP0_CTRL)
		*(volatile u32 *)(SATURN_NE_BASE + off) = v;
}

static void fail(struct ca_saturn_priv *p, u32 reg)
{
	if (!p->failed)
		printf("NI fault at +%04x, power cycle required\n", reg);
	p->failed = true;
}

static bool idle(struct ca_saturn_priv *p, u32 reg)
{
	int n;

	for (n = 0; n < 1000 && !p->failed; n++) {
		if (!(ne_rd(p, reg) & BIT(31)))
			return true;
		udelay(1);
	}
	fail(p, reg);
	return false;
}

#include "init.h"

static void stop(struct udevice *dev)
{
	if (!ni.running)
		return;
	ne_wr(&ni, XGE1_OFF + XGE_RX_CFG, 0);
	ne_wr(&ni, XGE1_OFF + XGE_TX_CFG, 0);
	ne_wr(&ni, QM_CFG0, 0);
	ne_wr(&ni, DMA_LSO_VP0_CTRL, 0);
	(void)ne_rd(&ni, DMA_LSO_VP0_CTRL);
	ni.running = false;
}

static int start(struct udevice *dev)
{
	struct eth_pdata *plat = dev_get_plat(dev);
	const char *speed = env_get("xfi_speed");
	enum ca_xfi_mode mode = XFI_MODE_10G;
	int i;

	if (ni.failed)
		return -EIO;
	if (speed && !strcmp(speed, "2500"))
		mode = XFI_MODE_2G5;
	else if (speed && !strcmp(speed, "1000"))
		mode = XFI_MODE_1G;
	else if (speed && strcmp(speed, "10000"))
		return -EINVAL;
	if (!ni.initialized) {
#ifdef CONFIG_SATURN_BL33
		BUILD_BUG_ON(sizeof(*SATURN_DMA) > 0x80000);
		memset(SATURN_DMA, 0, sizeof(*SATURN_DMA));
#endif
		ni.tx_ring = ring;
		ni.tx_ring_dma = physical(ring);
		ni.rx_pool_dma = physical(pool);
		ni.epp_fifo_dma = physical(fifo);
		ca_saturn_init_ni_l2fe(&ni);
		if (ni.failed)
			return -EIO;
		ni.running = true;
		ca_saturn_init_l3qm_rx(&ni);
		if (!ni.failed)
			ca_saturn_init_dma_lso_tx(&ni);
		if (ni.failed) {
			stop(dev);
			return -EIO;
		}
	} else {
		/* Never reload EQ0 or return its buffers twice on a retry. */
		ni.running = true;
		ne_wr(&ni, DMA_LSO_VP0_CTRL, 0xff);
		ne_wr(&ni, QM_CFG0, BIT(31));
		ne_wr(&ni, XGE1_OFF + XGE_RX_CFG, 0x1aa3);
		ne_wr(&ni, XGE1_OFF + XGE_TX_CFG, 1);
	}
	if (!ni.initialized || ni.xfi_mode != mode)
		ca_saturn_xfi_init(&ni, mode);
	ni.initialized = true;
	ca_saturn_set_mac_addr(&ni, plat->enetaddr);
#ifdef CONFIG_SATURN_BL33
	for (i = 0; i < link_timeout_ms / 10; i++) {
#else
	for (i = 0; i < 500; i++) {
#endif
		if (ca_saturn_xfi_link_up(&ni))
			return 0;
		if (ctrlc())
			break;
		mdelay(10);
	}
	stop(dev);
	puts("XFI1 link down\n");
	return -ENETDOWN;
}

/* Synchronous DMA completion keeps both buffers owned until consumed. */
static int send_packet(struct udevice *dev, void *data, int len)
{
	u32 w = ni.tx_wptr;
	int i;

	if (!ni.running || ni.failed)
		return -EIO;
	if (len < 14 || len > 1514)
		return -EMSGSIZE;
	if (w >= TX_RING_SIZE || (ne_rd(&ni, DMA_LSO_VP0_TXQ0_RPTR) & 0x1fff) != w)
		return -EBUSY;
	memcpy(frame, data, len);
	if (len < 60) {
		memset(frame + len, 0, 60 - len);
		len = 60;
	}
	header[0] = 0x002505ea;
	header[1] = BIT(16) | len;
	header[2] = 0;
	header[3] = BIT(29) | (len << 15) | (SATURN_LDPID_CPU0 << 9) |
		    (SATURN_PORT_XFI1 << 3);
	ring[w].buf_addr = physical(header);
	ring[w].ctrl = 0x41000000 | (TX_HDR_SIZE << 8);
	w = (w + 1) & TX_RING_MASK;
	ring[w].buf_addr = physical(frame);
	ring[w].ctrl = 0x20000000 | (len << 8);
	ni.tx_wptr = (w + 1) & TX_RING_MASK;
	barrier();
	ne_wr(&ni, DMA_LSO_VP0_TXQ0_WPTR, ni.tx_wptr);
	for (i = 0; i < 10000; i++) {
		if ((ne_rd(&ni, DMA_LSO_VP0_TXQ0_RPTR) & 0x1fff) == ni.tx_wptr) {
			ni.tx++;
			return 0;
		}
		udelay(1);
	}
	fail(&ni, DMA_LSO_VP0_TXQ0_RPTR);
	stop(dev);
	return -ETIMEDOUT;
}

static int receive(struct udevice *dev, int flags, uchar **out)
{
	int i;

	if (!ni.running || ni.failed)
		return -EIO;
	for (i = 0; i < EPP_VOQ_COUNT; i++) {
		u32 q = (ni.next + i) % EPP_VOQ_COUNT;
		u32 r = ni.rx_rdptr[q];
		u32 w = ne_rd(&ni, QM_CPUEPP64_WRPTR0 + 4*q) & 0xffffff;
		u32 desc, addr, delta, a, b, skip, len;
		u8 *buf;

		if ((r | w) & 3 || r >= EPP_FIFO_BYTES || w >= EPP_FIFO_BYTES)
			goto fault;
		if (r == w)
			continue;
		barrier();
		desc = *(volatile u32 *)&fifo[q][r / 4];
		addr = desc & ~127U;
		delta = addr - ni.rx_pool_dma;
		if ((desc & 15) || delta >= sizeof(pool) || delta % RX_BUF_SIZE)
			goto fault;
		buf = pool[delta / RX_BUF_SIZE];
		a = be32_to_cpu(*(u32 *)buf);
		b = be32_to_cpu(*(u32 *)(buf + 4));
		len = (b >> 15) & 0x3fff;
		skip = (a & BIT(31)) || (b >> 30) == 2 ? 16 : 8;
		if (skip == 16)
			len = len >= 8 ? len - 8 : 0;
		if (((b >> 9) & 63) != SATURN_PORT_XFI1 || len < 14 || len > 1514) {
			ni.drops++;
			len = 0;
		} else {
			memcpy(packet, buf + skip, len);
		}
		barrier();
		if (!ca_saturn_l3qm_push_buf(&ni, addr, 0))
			goto fault;
		ni.rx_rdptr[q] = (r + 4) % EPP_FIFO_BYTES;
		ne_wr(&ni, QM_CPUEPP64_RDPTR0 + 4*q, ni.rx_rdptr[q]);
		ni.next = (q + 1) % EPP_VOQ_COUNT;
		if (!len)
			return -EAGAIN;
		*out = packet;
		ni.rx++;
		return len;
	}
	return -EAGAIN;
fault:
	fail(&ni, QM_CPUEPP64_WRPTR0);
	stop(dev);
	return -EIO;
}

static int read_rom_hwaddr(struct udevice *dev)
{
	static const u8 fallback[6] = { 0x02, 0x53, 0x41, 0x54, 0x06, 0x01 };
	struct eth_pdata *plat = dev_get_plat(dev);

	memcpy(plat->enetaddr, fallback, sizeof(fallback));
	return 0;
}

static const struct eth_ops ops = {
	.start = start, .stop = stop, .send = send_packet, .recv = receive,
	.read_rom_hwaddr = read_rom_hwaddr,
};

U_BOOT_DRIVER(saturn_ni) = {
	.name = "saturn_ni", .id = UCLASS_ETH, .ops = &ops,
	.plat_auto = sizeof(struct eth_pdata),
};
U_BOOT_DRVINFO(saturn_ni) = { .name = "saturn_ni" };

static int stats(struct cmd_tbl *cmd, int flag, int argc, char *const argv[])
{
	printf("NI tx=%u rx=%u dropped=%u failed=%u\n", ni.tx, ni.rx, ni.drops, ni.failed);
	return 0;
}
U_BOOT_CMD(nistat, 1, 0, stats, "print NI counters", "");

int saturn_fetch(int argc, char *const argv[])
{
	uchar *dst = (uchar *)CONFIG_SYS_LOAD_ADDR;
	int ret, i;
	u32 len, expected, actual;

	if (argc != 3 || !*argv[1] || strlen(argv[1]) > 127 || strlen(argv[2]) != 8)
		return CMD_RET_USAGE;
	for (i = 0; i < 8; i++)
		if (!isxdigit(argv[2][i]))
			return CMD_RET_USAGE;
	expected = hextoul(argv[2], NULL);
	env_set("filesize", NULL);
	env_set("fileaddr", NULL);
	memset(dst, 0, 64);
	image_load_addr = (ulong)dst;
	copy_filename(net_boot_file_name, argv[1], sizeof(net_boot_file_name));
	net_boot_file_name_explicit = true;
	ret = net_loop(TFTPGET);
	net_boot_file_name_explicit = false;
	*net_boot_file_name = 0;
	len = ret > 0 ? net_boot_file_size : 0;
	if (len > 0 && len <= SATURN_RESCUE_SIZE) {
		actual = crc32(0, dst, len);
		if (expected == actual) {
			printf("RAM verified %08lx bytes=%u crc32=%08x\n",
			       (ulong)dst, len, actual);
			return 0;
		}
		printf("CRC mismatch: got %08x calculated on RAM\n", actual);
	}
	memset(dst, 0, 64);
	env_set("filesize", NULL);
	env_set("fileaddr", NULL);
	return CMD_RET_FAILURE;
}
static int rescue(struct cmd_tbl *cmd, int flag, int argc, char *const argv[])
{
	return saturn_fetch(argc, argv);
}
U_BOOT_CMD(rescue, 3, 0, rescue, "fetch and check a file in RAM only",
	   "filename crc32");

void saturn_quiesce(void)
{
	stop(NULL);
	if (ni.initialized) {
		volatile u32 *reset = (volatile u32 *)SATURN_GLB_BLK_RST;
		u32 saved;

		ne_wr(&ni, QM_CFG1, ne_rd(&ni, QM_CFG1) & ~0xffU);
		ne_wr(&ni, DMA_LSO_GLB_TXDMA_EN,
		      ne_rd(&ni, DMA_LSO_GLB_TXDMA_EN) & ~BIT(31));
		(void)ne_rd(&ni, DMA_LSO_GLB_TXDMA_EN);
		udelay(1000);

		/* Stopping the MAC leaves EQ0 buffers owned by the old image.
		 * Flush the same NE blocks that init_ni_l2fe released before
		 * another loader or Linux can install a different RX pool.
		 * Do not touch DDR, NAND, UART or the system reset register.
		 */
		saved = *reset;
		*reset = saved | GLB_RST_NE_MASK;
		(void)*reset;
		udelay(1000);
		*reset = saved;
		(void)*reset;
		udelay(1000);
	}
}

#ifndef CONFIG_SATURN_BL33
extern void saturn_return(void) __attribute__((noreturn));

static int back(struct cmd_tbl *cmd, int flag, int argc, char *const argv[])
{
	const volatile u32 *ctx = (const volatile u32 *)(CONFIG_TEXT_BASE - 64);
	u32 sp = ctx[11], ra = ctx[13];

	/* Only a relocated parent in the upper part of the 128 MiB RAM. */
	if (ra < 0x86000000 || ra >= 0x88000000 || (ra & 3) ||
	    sp < 0x86000000 || sp >= 0x88000000 || (sp & 7) || ni.failed) {
		puts("No safe parent context or NI fault\n");
		return CMD_RET_FAILURE;
	}
	saturn_quiesce();
	saturn_return();
}

U_BOOT_CMD(back, 1, 0, back, "return to the parent U-Boot go caller", "");
#endif
