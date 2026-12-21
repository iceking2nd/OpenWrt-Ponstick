// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access Saturn (CA8271S) QSPI / SPI-NAND Controller driver ("cortina,ca-qspi").
 */

#include <linux/delay.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/spi/spi.h>
#include <linux/spi/spi-mem.h>

/* Cortina QSPI register offsets (0xb2223000..0xb222304f) */
#define FLASH_TYPE		0x0c
#define FLASH_ACCESS_START	0x10
#define FLASH_SF_ACCESS		0x30
#define FLASH_SF_EXT_ACCESS	0x34
#define FLASH_SF_ADDRESS	0x38
#define FLASH_SF_DATA		0x3c

#define FLASH_TYPE_ADDR4	BIT(10)
#define FLASH_TYPE_ADDR_MASK	(BIT(9) | BIT(10))

#define FLASH_START_REQ		BIT(1)
#define FLASH_START_WRITE	BIT(9)

#define SF_AC_CMD_ONLY		0x0000
#define SF_AC_CMD_ADDR		0x0500
#define SF_AC_EXT_DATA		0x0f00
#define SF_AC_FORCE_BURST	BIT(13)

#define SF_EXT_EN		BIT(31)
#define SF_EXT_DUMMY_SHIFT	24
#define SF_EXT_DUMMY_MASK	0x3f000000U
#define SF_EXT_ADDR_SHIFT	21
#define SF_EXT_ADDR_MASK	0x00e00000U
#define SF_EXT_DATA_SHIFT	8
#define SF_EXT_DATA_MASK	0x001fff00U

#define CA_QSPI_MAX_CHUNK	2048
#define CA_QSPI_TIMEOUT_US	30000

struct ca_qspi {
	struct device *dev;
	void __iomem *base;
};

static int ca_qspi_start_and_wait(struct ca_qspi *qspi)
{
	u32 val;
	int i;

	val = readl(qspi->base + FLASH_ACCESS_START);
	writel(val | FLASH_START_REQ, qspi->base + FLASH_ACCESS_START);

	for (i = 0; i < CA_QSPI_TIMEOUT_US; i++) {
		if (!(readl(qspi->base + FLASH_ACCESS_START) & FLASH_START_REQ))
			return 0;
		udelay(1);
	}

	dev_err(qspi->dev, "QSPI transfer timeout (start=0x%08x)\n",
		readl(qspi->base + FLASH_ACCESS_START));
	return -ETIMEDOUT;
}

static bool ca_qspi_supports_op(struct spi_mem *mem,
				const struct spi_mem_op *op)
{
	/* Use 1-bit bus width for Milestone 1 bring-up; Quad can be enabled after verify */
	if (op->cmd.buswidth > 1 || op->addr.buswidth > 1 ||
	    op->dummy.buswidth > 1 || op->data.buswidth > 1)
		return false;

	return spi_mem_default_supports_op(mem, op);
}

static int ca_qspi_exec_op(struct spi_mem *mem, const struct spi_mem_op *op)
{
	struct ca_qspi *qspi = spi_controller_get_devdata(mem->spi->controller);
	u32 dummy_cycles = 0;
	u32 access, ext, start_reg, ft;
	int ret;

	if (op->dummy.nbytes && op->dummy.buswidth)
		dummy_cycles = (op->dummy.nbytes * 8U) / op->dummy.buswidth;

	/* Command-only or command+address (no data phase) */
	if (!op->data.nbytes) {
		access = (op->addr.nbytes ? SF_AC_CMD_ADDR : SF_AC_CMD_ONLY) |
			 (op->cmd.opcode & 0xff);
		writel(access, qspi->base + FLASH_SF_ACCESS);

		if (op->addr.nbytes) {
			ft = readl(qspi->base + FLASH_TYPE) & ~FLASH_TYPE_ADDR_MASK;
			if (op->addr.nbytes >= 4)
				ft |= FLASH_TYPE_ADDR4;
			writel(ft, qspi->base + FLASH_TYPE);
			writel((u32)op->addr.val, qspi->base + FLASH_SF_ADDRESS);
		}

		ret = ca_qspi_start_and_wait(qspi);
		if (!ret)
			udelay(10);
		return ret;
	}

	/* Extended data transfer (read or write) in chunks up to 2048 bytes */
	{
		unsigned int remain = op->data.nbytes;
		u32 addr = (u32)op->addr.val;
		u8 *rx_buf = op->data.dir == SPI_MEM_DATA_IN ? op->data.buf.in : NULL;
		const u8 *tx_buf = op->data.dir == SPI_MEM_DATA_OUT ? op->data.buf.out : NULL;

		while (remain > 0) {
			unsigned int chunk = min_t(unsigned int, remain, CA_QSPI_MAX_CHUNK);
			unsigned int pos = 0;
			bool burst = (chunk > 4);
			u32 data_cnt = burst ? 3U : (chunk - 1U);

			access = SF_AC_EXT_DATA | (burst ? SF_AC_FORCE_BURST : 0) |
				 (op->cmd.opcode & 0xff);
			writel(access, qspi->base + FLASH_SF_ACCESS);

			ext = SF_EXT_EN | (op->cmd.opcode & 0xff);
			ext |= ((data_cnt << SF_EXT_DATA_SHIFT) & SF_EXT_DATA_MASK);
			if (op->addr.nbytes)
				ext |= (((op->addr.nbytes - 1) << SF_EXT_ADDR_SHIFT) & SF_EXT_ADDR_MASK);
			else
				ext |= (0x7U << SF_EXT_ADDR_SHIFT);

			if (dummy_cycles)
				ext |= (((dummy_cycles - 1) << SF_EXT_DUMMY_SHIFT) & SF_EXT_DUMMY_MASK);
			else
				ext |= (0x3fU << SF_EXT_DUMMY_SHIFT);

			writel(ext, qspi->base + FLASH_SF_EXT_ACCESS);

			start_reg = readl(qspi->base + FLASH_ACCESS_START);
			if (op->data.dir == SPI_MEM_DATA_OUT)
				start_reg |= FLASH_START_WRITE;
			else
				start_reg &= ~FLASH_START_WRITE;
			writel(start_reg, qspi->base + FLASH_ACCESS_START);

			if (op->addr.nbytes)
				writel(addr, qspi->base + FLASH_SF_ADDRESS);

			if (op->data.dir == SPI_MEM_DATA_IN) {
				while (pos < chunk) {
					unsigned int n = min_t(unsigned int, 4, chunk - pos);
					u32 word;

					ret = ca_qspi_start_and_wait(qspi);
					if (ret) {
						writel(0, qspi->base + FLASH_SF_ACCESS);
						return ret;
					}

					word = readl(qspi->base + FLASH_SF_DATA);
					rx_buf[pos] = word & 0xff;
					if (n > 1)
						rx_buf[pos + 1] = (word >> 8) & 0xff;
					if (n > 2)
						rx_buf[pos + 2] = (word >> 16) & 0xff;
					if (n > 3)
						rx_buf[pos + 3] = (word >> 24) & 0xff;
					pos += n;
				}
				rx_buf += chunk;
			} else {
				while (pos < chunk) {
					unsigned int n = min_t(unsigned int, 4, chunk - pos);
					u32 word = 0;

					word |= tx_buf[pos];
					if (n > 1)
						word |= ((u32)tx_buf[pos + 1]) << 8;
					if (n > 2)
						word |= ((u32)tx_buf[pos + 2]) << 16;
					if (n > 3)
						word |= ((u32)tx_buf[pos + 3]) << 24;

					writel(word, qspi->base + FLASH_SF_DATA);
					ret = ca_qspi_start_and_wait(qspi);
					if (ret) {
						writel(0, qspi->base + FLASH_SF_ACCESS);
						return ret;
					}
					pos += n;
				}
				tx_buf += chunk;
			}

			if (burst)
				writel(0, qspi->base + FLASH_SF_ACCESS);

			remain -= chunk;
			addr += chunk;
		}
	}

	return 0;
}

static int ca_qspi_adjust_op_size(struct spi_mem *mem, struct spi_mem_op *op)
{
	if (op->data.nbytes > CA_QSPI_MAX_CHUNK)
		op->data.nbytes = CA_QSPI_MAX_CHUNK;
	return 0;
}

static const struct spi_controller_mem_ops ca_qspi_mem_ops = {
	.supports_op	= ca_qspi_supports_op,
	.exec_op	= ca_qspi_exec_op,
	.adjust_op_size	= ca_qspi_adjust_op_size,
};

static int ca_qspi_probe(struct platform_device *pdev)
{
	struct spi_controller *host;
	struct ca_qspi *qspi;
	struct resource *res;

	host = devm_spi_alloc_host(&pdev->dev, sizeof(*qspi));
	if (!host)
		return -ENOMEM;

	qspi = spi_controller_get_devdata(host);
	qspi->dev = &pdev->dev;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -ENODEV;

	if ((res->start & 0xe0000000U) == 0xa0000000U)
		qspi->base = (void __iomem *)(uintptr_t)res->start;
	else
		qspi->base = devm_ioremap_resource(&pdev->dev, res);
	if (IS_ERR(qspi->base))
		return PTR_ERR(qspi->base);

	host->bus_num = -1;
	host->num_chipselect = 1;
	host->mem_ops = &ca_qspi_mem_ops;
	host->dev.of_node = pdev->dev.of_node;

	dev_info(&pdev->dev, "Cortina QSPI controller ready at %pR\n", res);
	return devm_spi_register_controller(&pdev->dev, host);
}

static const struct of_device_id ca_qspi_of_match[] = {
	{ .compatible = "cortina,ca-qspi" },
	{ }
};
MODULE_DEVICE_TABLE(of, ca_qspi_of_match);

static struct platform_driver ca_qspi_driver = {
	.probe	= ca_qspi_probe,
	.driver	= {
		.name		= "ca-qspi",
		.of_match_table	= ca_qspi_of_match,
	},
};
module_platform_driver(ca_qspi_driver);

MODULE_DESCRIPTION("Cortina Access Saturn QSPI Controller driver");
MODULE_LICENSE("GPL");
