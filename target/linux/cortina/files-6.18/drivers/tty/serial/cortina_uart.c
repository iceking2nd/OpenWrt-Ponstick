// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Access Saturn (CA8271S) Serial UART driver ("cortina,serial").
 */

#include <linux/clk.h>
#include <linux/console.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/serial_core.h>
#include <linux/slab.h>
#include <linux/tty.h>
#include <linux/tty_flip.h>

#define CORTINA_UART_NR		2
#define CORTINA_UART_DEFAULT_CLK 125000000

/* Register offsets */
#define UCFG			0x00
#define URX_SAMPLE		0x08
#define UTX_DATA		0x10
#define URX_DATA		0x14
#define UINFO			0x18
#define UIE			0x1c
#define UINT_STAT		0x24

/* UCFG bits */
#define UCFG_CHAR_5		0x00
#define UCFG_CHAR_6		0x01
#define UCFG_CHAR_7		0x02
#define UCFG_CHAR_8		0x03
#define UCFG_CHAR_MASK		0x03
#define UCFG_STOP_2BIT		BIT(2)
#define UCFG_PARITY_EN		BIT(3)
#define UCFG_PARITY_EVEN	BIT(4)
#define UCFG_BAUD_SHIFT		8

/* URX_DATA bits */
#define URX_DATA_VALID		BIT(8)

/* UINFO bits */
#define UINFO_RX_EMPTY		BIT(1)
#define UINFO_TX_FULL		BIT(2)
#define UINFO_TX_EMPTY		BIT(3)

/* UIE / UINT bits */
#define UIE_TX_EMPTY		BIT(5)
#define UIE_RX_NONEMPTY		BIT(6)

struct cortina_uart_port {
	struct uart_port port;
	struct clk *clk;
};

static struct cortina_uart_port *cortina_ports[CORTINA_UART_NR];

static inline u32 ca_uart_read(struct uart_port *port, u32 reg)
{
	return readl(port->membase + reg);
}

static inline void ca_uart_write(struct uart_port *port, u32 reg, u32 val)
{
	writel(val, port->membase + reg);
}

static unsigned int cortina_tx_empty(struct uart_port *port)
{
	return (ca_uart_read(port, UINFO) & UINFO_TX_EMPTY) ? TIOCSER_TEMT : 0;
}

static void cortina_set_mctrl(struct uart_port *port, unsigned int mctrl)
{
}

static unsigned int cortina_get_mctrl(struct uart_port *port)
{
	return TIOCM_CTS | TIOCM_DSR | TIOCM_CAR;
}

static void cortina_stop_tx(struct uart_port *port)
{
	u32 uie = ca_uart_read(port, UIE);

	ca_uart_write(port, UIE, uie & ~UIE_TX_EMPTY);
}

static void cortina_tx_chars(struct uart_port *port)
{
	u8 ch;

	uart_port_tx(port, ch,
		!(ca_uart_read(port, UINFO) & UINFO_TX_FULL),
		ca_uart_write(port, UTX_DATA, ch));
}

static void cortina_start_tx(struct uart_port *port)
{
	u32 uie = ca_uart_read(port, UIE);

	ca_uart_write(port, UIE, uie | UIE_TX_EMPTY);
	if (ca_uart_read(port, UINFO) & UINFO_TX_EMPTY)
		cortina_tx_chars(port);
}

static void cortina_stop_rx(struct uart_port *port)
{
	u32 uie = ca_uart_read(port, UIE);

	ca_uart_write(port, UIE, uie & ~UIE_RX_NONEMPTY);
}

static irqreturn_t cortina_uart_irq(int irq, void *dev_id)
{
	struct uart_port *port = dev_id;
	unsigned long flags;
	u32 status;

	uart_port_lock_irqsave(port, &flags);

	status = ca_uart_read(port, UINT_STAT);
	ca_uart_write(port, UINT_STAT, status);

	while (!(ca_uart_read(port, UINFO) & UINFO_RX_EMPTY)) {
		u32 rx = ca_uart_read(port, URX_DATA);

		if (rx & URX_DATA_VALID) {
			port->icount.rx++;
			tty_insert_flip_char(&port->state->port,
					     rx & 0xff, TTY_NORMAL);
		}
	}
	tty_flip_buffer_push(&port->state->port);

	if ((ca_uart_read(port, UIE) & UIE_TX_EMPTY) &&
	    (ca_uart_read(port, UINFO) & UINFO_TX_EMPTY))
		cortina_tx_chars(port);

	uart_port_unlock_irqrestore(port, flags);

	return IRQ_HANDLED;
}

static int cortina_startup(struct uart_port *port)
{
	int ret;

	ca_uart_write(port, UIE, 0);
	ca_uart_write(port, UINT_STAT, ca_uart_read(port, UINT_STAT));

	ret = request_irq(port->irq, cortina_uart_irq, 0,
			  dev_name(port->dev), port);
	if (ret)
		return ret;

	ca_uart_write(port, UIE, UIE_RX_NONEMPTY);
	return 0;
}

static void cortina_shutdown(struct uart_port *port)
{
	ca_uart_write(port, UIE, 0);
	free_irq(port->irq, port);
}

static void cortina_set_termios(struct uart_port *port,
				struct ktermios *termios,
				const struct ktermios *old)
{
	unsigned long flags;
	unsigned int baud, quot;
	u32 ucfg;

	baud = uart_get_baud_rate(port, termios, old, 9600, 115200);
	quot = port->uartclk / baud;

	uart_port_lock_irqsave(port, &flags);

	ucfg = ca_uart_read(port, UCFG) & 0xff;
	ucfg &= ~(UCFG_CHAR_MASK | UCFG_STOP_2BIT | UCFG_PARITY_EN | UCFG_PARITY_EVEN);

	switch (termios->c_cflag & CSIZE) {
	case CS5:
		ucfg |= UCFG_CHAR_5;
		break;
	case CS6:
		ucfg |= UCFG_CHAR_6;
		break;
	case CS7:
		ucfg |= UCFG_CHAR_7;
		break;
	default:
		ucfg |= UCFG_CHAR_8;
		break;
	}

	if (termios->c_cflag & CSTOPB)
		ucfg |= UCFG_STOP_2BIT;
	if (termios->c_cflag & PARENB) {
		ucfg |= UCFG_PARITY_EN;
		if (!(termios->c_cflag & PARODD))
			ucfg |= UCFG_PARITY_EVEN;
	}

	ucfg |= (quot << UCFG_BAUD_SHIFT);

	ca_uart_write(port, UCFG, ucfg);
	ca_uart_write(port, URX_SAMPLE, quot >> 1);

	uart_update_timeout(port, termios->c_cflag, baud);
	uart_port_unlock_irqrestore(port, flags);
}

static const char *cortina_type(struct uart_port *port)
{
	return (port->type == PORT_16550A) ? "Cortina UART" : NULL;
}

static void cortina_config_port(struct uart_port *port, int flags)
{
	if (flags & UART_CONFIG_TYPE)
		port->type = PORT_16550A;
}

static int cortina_verify_port(struct uart_port *port,
			       struct serial_struct *ser)
{
	return 0;
}

static const struct uart_ops cortina_uart_ops = {
	.tx_empty	= cortina_tx_empty,
	.set_mctrl	= cortina_set_mctrl,
	.get_mctrl	= cortina_get_mctrl,
	.stop_tx	= cortina_stop_tx,
	.start_tx	= cortina_start_tx,
	.stop_rx	= cortina_stop_rx,
	.startup	= cortina_startup,
	.shutdown	= cortina_shutdown,
	.set_termios	= cortina_set_termios,
	.type		= cortina_type,
	.config_port	= cortina_config_port,
	.verify_port	= cortina_verify_port,
};

#ifdef CONFIG_SERIAL_CORTINA_CONSOLE
static void cortina_console_putchar(struct uart_port *port, unsigned char ch)
{
	unsigned int timeout = 100000;

	while (!(ca_uart_read(port, UINFO) & UINFO_TX_EMPTY) && --timeout)
		cpu_relax();

	ca_uart_write(port, UTX_DATA, ch);
}

static void cortina_console_write(struct console *co, const char *s,
				  unsigned int count)
{
	struct cortina_uart_port *cp = cortina_ports[co->index];
	struct uart_port *port;
	unsigned long flags;
	int locked = 1;
	u32 old_uie;

	if (!cp)
		return;
	port = &cp->port;

	if (port->sysrq)
		locked = 0;
	else if (oops_in_progress)
		locked = uart_port_trylock_irqsave(port, &flags);
	else
		uart_port_lock_irqsave(port, &flags);

	old_uie = ca_uart_read(port, UIE);
	ca_uart_write(port, UIE, old_uie & ~UIE_TX_EMPTY);

	uart_console_write(port, s, count, cortina_console_putchar);

	ca_uart_write(port, UIE, old_uie);

	if (locked)
		uart_port_unlock_irqrestore(port, flags);
}

static int __init cortina_console_setup(struct console *co, char *options)
{
	struct cortina_uart_port *cp;
	int baud = 115200, bits = 8, parity = 'n', flow = 'n';

	if (co->index < 0 || co->index >= CORTINA_UART_NR)
		co->index = 0;

	cp = cortina_ports[co->index];
	if (!cp)
		return -ENODEV;

	if (options)
		uart_parse_options(options, &baud, &parity, &bits, &flow);

	return uart_set_options(&cp->port, co, baud, parity, bits, flow);
}

static struct uart_driver cortina_uart_driver;

static struct console cortina_console = {
	.name	= "ttyS",
	.write	= cortina_console_write,
	.device	= uart_console_device,
	.setup	= cortina_console_setup,
	.flags	= CON_PRINTBUFFER,
	.index	= -1,
	.data	= &cortina_uart_driver,
};
#endif

static struct uart_driver cortina_uart_driver = {
	.owner		= THIS_MODULE,
	.driver_name	= "cortina-uart",
	.dev_name	= "ttyS",
	.major		= TTY_MAJOR,
	.minor		= 64,
	.nr		= CORTINA_UART_NR,
#ifdef CONFIG_SERIAL_CORTINA_CONSOLE
	.cons		= &cortina_console,
#endif
};

static int cortina_uart_probe(struct platform_device *pdev)
{
	struct cortina_uart_port *cp;
	struct resource *res;
	int id, irq, ret;

	id = of_alias_get_id(pdev->dev.of_node, "serial");
	if (id < 0)
		id = 0;
	if (id >= CORTINA_UART_NR)
		return -EINVAL;

	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -ENODEV;

	irq = platform_get_irq(pdev, 0);
	if (irq < 0)
		return irq;

	cp = devm_kzalloc(&pdev->dev, sizeof(*cp), GFP_KERNEL);
	if (!cp)
		return -ENOMEM;

	cp->clk = devm_clk_get_optional(&pdev->dev, NULL);
	if (IS_ERR(cp->clk))
		return PTR_ERR(cp->clk);

	cp->port.dev = &pdev->dev;
	cp->port.line = id;
	cp->port.iotype = UPIO_MEM;
	cp->port.mapbase = res->start;
	if ((res->start & 0xe0000000U) == 0xa0000000U)
		cp->port.membase = (void __iomem *)(uintptr_t)res->start;
	else
		cp->port.membase = devm_ioremap_resource(&pdev->dev, res);
	if (IS_ERR(cp->port.membase))
		return PTR_ERR(cp->port.membase);

	cp->port.irq = irq;
	cp->port.ops = &cortina_uart_ops;
	cp->port.flags = UPF_BOOT_AUTOCONF;
	cp->port.fifosize = 16;
	cp->port.uartclk = cp->clk ? clk_get_rate(cp->clk) : CORTINA_UART_DEFAULT_CLK;
	if (!cp->port.uartclk)
		cp->port.uartclk = CORTINA_UART_DEFAULT_CLK;

	cortina_ports[id] = cp;
	platform_set_drvdata(pdev, cp);

	ret = uart_add_one_port(&cortina_uart_driver, &cp->port);
	if (ret)
		cortina_ports[id] = NULL;

	return ret;
}

static void cortina_uart_remove(struct platform_device *pdev)
{
	struct cortina_uart_port *cp = platform_get_drvdata(pdev);

	uart_remove_one_port(&cortina_uart_driver, &cp->port);
	cortina_ports[cp->port.line] = NULL;
}

static const struct of_device_id cortina_uart_of_match[] = {
	{ .compatible = "cortina,serial" },
	{ }
};
MODULE_DEVICE_TABLE(of, cortina_uart_of_match);

static struct platform_driver cortina_uart_platform_driver = {
	.probe	= cortina_uart_probe,
	.remove	= cortina_uart_remove,
	.driver	= {
		.name		= "cortina-uart",
		.of_match_table	= cortina_uart_of_match,
	},
};

static int __init cortina_uart_init(void)
{
	int ret;

	ret = uart_register_driver(&cortina_uart_driver);
	if (ret)
		return ret;

	ret = platform_driver_register(&cortina_uart_platform_driver);
	if (ret)
		uart_unregister_driver(&cortina_uart_driver);

	return ret;
}

static void __exit cortina_uart_exit(void)
{
	platform_driver_unregister(&cortina_uart_platform_driver);
	uart_unregister_driver(&cortina_uart_driver);
}

module_init(cortina_uart_init);
module_exit(cortina_uart_exit);

MODULE_DESCRIPTION("Cortina Access Saturn Serial UART driver");
MODULE_LICENSE("GPL");
