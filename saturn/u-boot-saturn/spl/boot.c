// SPDX-License-Identifier: GPL-2.0+
/* SRAM bring-up and optional pinned Nokia loader. */
#include "loader.h"
#include "ddr.h"

typedef uint32_t u32;
#define GLB(off) (*(volatile u32 *)(0xbc100000u + (off)))
#define UART(off) (*(volatile u32 *)(0xb2224148u + (off)))
#define BARRIER() __asm__ volatile("sync" ::: "memory")

enum stage { ENTRY = 1, CONSOLE, CLOCK, MEMORY, READY, NAND, VERIFY, LOAD, HANDOFF };
enum error { PROFILE = 0x100, UART_TIMEOUT, SELFTEST, CLOCK_TIMEOUT,
	     STACK_CORRUPT, EXCEPTION };

struct {
	u32 magic, stage, error, uart, arg, strap, order, clock_status;
	struct ddr_report ddr;
} volatile spl_log;

struct fault {
	u32 active, sp, ra, status, cause, epc, badva;
} volatile spl_fault;

_Static_assert(__builtin_offsetof(__typeof__(spl_log), error) == 8 && EXCEPTION == 0x105,
	       "start.S exception status ABI");
_Static_assert(sizeof(struct fault) == 28, "start.S fault frame ABI");

extern volatile u32 __stack_guard, __fault_guard;
extern uint8_t __args_base[], __args_end[];

struct incoming {
	u32 arg[4], sp, gp, ra, status, cause, copied;
	uint8_t block[16];
};
volatile struct incoming spl_incoming;
_Static_assert(__builtin_offsetof(struct incoming, copied) == 36, "entry register ABI");

/* BL2 consumes 16 opaque bytes from a0. Only accept the simulator's
 * dedicated SRAM window. Never follow an arbitrary inherited pointer. */
static void snapshot_args(u32 arg)
{
	u32 addr = arg;
	if ((addr >> 29) == 5)
		addr -= 0x20000000;
	if (addr < (uintptr_t)__args_base ||
	    addr > (uintptr_t)__args_end - sizeof(spl_incoming.block))
		return;
	for (unsigned i = 0; i < sizeof(spl_incoming.block); i++)
		spl_incoming.block[i] = ((volatile const uint8_t *)(uintptr_t)arg)[i];
	spl_incoming.copied = sizeof(spl_incoming.block);
}

static int stacks_ok(void)
{
	return __stack_guard == 0x5354414b && __fault_guard == 0x4641554c;
}

extern void spl_halt(void) __attribute__((noreturn));

static void emit(char c)
{
	if (!spl_log.uart)
		return;
	for (unsigned i = 0; i < 10000; i++) {
		if (!(UART(0x18) & 4)) {
			UART(0x10) = (unsigned char)c;
			BARRIER();
			return;
		}
	}
	spl_log.uart = 0;
}

static void text(const char *s)
{
	while (*s)
		emit(*s++);
}

static void field(const char *name, u32 v)
{
	text(name);
	for (int shift = 28; shift >= 0; shift -= 4)
		emit("0123456789abcdef"[(v >> shift) & 15]);
}

static __attribute__((noreturn)) void fail(u32 rc)
{
	spl_log.error = rc;
	BARRIER();
	field("FAIL stage=", spl_log.stage);
	field(" rc=", rc);
	if (rc == DDR_MEMORY) {
		field(" addr=", spl_log.ddr.bad_address);
		field(" want=", spl_log.ddr.expected);
		field(" got=", spl_log.ddr.observed);
	}
	if (rc == CLOCK_TIMEOUT)
		field(" clock=", spl_log.clock_status);
	text("\r\n");
	spl_halt();
}

void spl_dump(void)
{
	BARRIER();
	field("EXC code=", (spl_fault.cause >> 2) & 31);
	field(" stage=", spl_log.stage);
	field(" cause=", spl_fault.cause);
	field(" status=", spl_fault.status);
	field(" epc=", spl_fault.epc);
	field(" badva=", spl_fault.badva);
	field(" sp=", spl_fault.sp);
	field(" ra=", spl_fault.ra);
	text("\r\n");
	spl_halt();
}

static void cpu_clock(void)
{
	spl_log.stage = CLOCK;
	text("CPU target 500 MHz\r\n");
	/* Only clock registers from 0x980550a0 for D8F3, strap index 1.
	 * Leave unrelated network, GPIO and board reset writes out. */
	GLB(0x9010) = 0x07870000;
	GLB(0x9014) = 0xa87e0800;
	GLB(0x9028) = 0x41ff0404;
	BARRIER();
	GLB(0x902c) = 1;
	BARRIER();
	for (unsigned i = 0; i < 10000; i++) {
		u32 v = GLB(0x9030);

		spl_log.clock_status = v;
		if (!(v & 0x700))
			return;
	}
	fail(CLOCK_TIMEOUT);
}

static void memory(void)
{
	spl_log.stage = MEMORY;
	text("DDR3 800 MHz\r\n");
	struct ddr_report r;
	enum ddr_status rc = saturn_ddr_init(&r);

	if (rc != DDR_PROFILE)
		for (unsigned i = 0; i < sizeof(r); i++)
			((volatile unsigned char *)&spl_log.ddr)[i] = ((unsigned char *)&r)[i];
	if (rc)
		fail(rc);
	field("DDR OK min_eye=", r.min_eye);
	text("\r\n");
}

#ifdef STOCK_LOADER
volatile u32 corrected_pages;

static void stock_boot(void)
{
	spl_log.stage = NAND;
	text("NAND read\r\n");
	int rc = nand_snapshot(SNAPSHOT, &corrected_pages);
	if (rc)
		fail(rc);
	spl_log.stage = VERIFY;
	text("FIP verify\r\n");
	rc = verify_stock(SNAPSHOT);
	if (rc)
		fail(rc);
	spl_log.stage = LOAD;
	text("BL33 load\r\n");
	rc = load_verified(SNAPSHOT);
	if (rc)
		fail(rc);
	spl_log.stage = HANDOFF;
	text("BL33 enter\r\n");
	if (!spl_log.uart)
		fail(UART_TIMEOUT);
	if (!stacks_ok())
		fail(STACK_CORRUPT);
	enter_stock();
	fail(BL33_RETURNED);
}
#endif

__attribute__((noinline, noreturn)) void spl_ready(void)
{
	spl_log.stage = READY;
	text("SPL READY\r\n");
	if (!spl_log.uart)
		fail(UART_TIMEOUT);
#ifdef STOCK_LOADER
	stock_boot();
#endif
	spl_halt();
}

void spl_main(u32 arg)
{
	spl_log.magic = 0x53504c31;
	spl_log.arg = arg;
	snapshot_args(arg);
	spl_log.stage = ENTRY;
	spl_log.strap = (GLB(0x34) >> 1) & 3;
	if (GLB(0) != 0x1a17d8f3 || spl_log.strap != 1 ||
	    *(volatile uint8_t *)0xbfc1fffc != 12)
		fail(PROFILE);

	spl_log.stage = CONSOLE;
	const u32 divisor = 125000000 / 115200;
	UART(0) = (divisor << 8) | 0xe3;
	UART(8) = divisor / 2;
	BARRIER();
	spl_log.uart = 1;
	text("Saturn SPL\r\n");
	if (!spl_log.uart)
		fail(UART_TIMEOUT);
	if ((GLB(0x40) & 0x1ff) != 0x1ff)
		fail(SELFTEST);
	spl_log.order = GLB(0x158);
	if (spl_log.order == 0x00f80000) {
		cpu_clock();
		memory();
	} else {
		memory();
		cpu_clock();
	}
	if (!stacks_ok())
		fail(STACK_CORRUPT);
	if (!spl_log.uart)
		fail(UART_TIMEOUT);
	spl_ready();
}

#ifdef STOCK_LOADER
/* Mbed TLS buffer allocator invariant violation. */
__attribute__((noreturn)) void exit(int status)
{
	(void)status;
	fail(FIP_SIGNATURE);
}
#endif
