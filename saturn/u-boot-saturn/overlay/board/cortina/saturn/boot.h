/* SPDX-License-Identifier: GPL-2.0+ */
#include <linux/types.h>

#define ERASE_SIZE 0x20000U
#define NAND_PAGE 2048U

int flash_open(void);
int flash_open_quiet(void);
int flash_read(u32 offset, void *dest, u32 size);
int flash_close(void);
int flash_close_quiet(void);
#ifdef CONFIG_SATURN_BL33
int flash_write_region(u32 offset, u32 part_limit, const void *src, u32 len,
		       void *verify_buf);
int flash_write_env_block(u32 offset, const void *src, void *verify_buf);
int saturn_selected_slot(void);
const char *saturn_root_type(int slot);
int saturn_commit_slot(int slot, const char *fs, bool upgrade_flag);
int saturn_httpd(int probe_ms);
void saturn_set_link_timeout(int ms);
#endif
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
