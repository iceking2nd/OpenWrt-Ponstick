/* SPDX-License-Identifier: GPL-2.0+ */
#define ERASE_SIZE 0x20000U
#define NAND_PAGE 2048U

int flash_open(void);
int flash_read(u32 offset, void *dest, u32 size);
int flash_close(void);
int saturn_fetch(int argc, char *const argv[]);
void saturn_quiesce(void);

/* Taroko CCTL, rising edge: 0x200 D writeback/invalidate, 2 I invalidate. */
#ifdef CONFIG_SATURN_BL33
static inline
#else
static __maybe_unused
#endif
void saturn_cctl(u32 bits)
{
	asm volatile(".set push\n.set noreorder\n"
		     "mtc0 $0,$20\n nop\n mtc0 %0,$20\n nop\n nop\n.set pop"
		     : : "r"(bits) : "memory");
}
