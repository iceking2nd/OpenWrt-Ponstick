/* SPDX-License-Identifier: GPL-2.0-only */
/*@ sv.h — `omng slot_verify`: a READ-ONLY verification of either flash slot, the running one included (W840, TASKS #638 step 6;
 * design port_scoping/omci_utils/DESIGN_FACTORY_RESET_FLASH_TOOLS.md §1.7 + §3.3, W834; document STATUS_SCHEMA.md §32).
 *
 * WHAT IT CHECKS (each one is in the document's `proves` list only when it ran and passed):
 *   kernel_crc            the legacy uImage header CRC and the CRC-32 of the whole kernel (slot_inspect's decoder)
 *   rootfs_superblock     EROFS: the superblock's own CRC32C (feature SB_CHKSUM; DATA: our images set it — r653/r658
 *                         feature_compat 0x3); squashfs has none (then not listed)
 *   rootfs_readable       EVERY file of the root file system read to its end through slot_inspect's decoders (every
 *                         compressed cluster decompressed, every directory parsed, every symlink read)
 *   ecc_clean             the part's own ECC status of every 16-byte unit of the slot (S25FL128S, the read-only door): no
 *                         corrected bit (EECCD) and no ECC-code error (EECC) in the kernel or the root file system
 *   identical_to_file     with --compare FILE: the slot's kernel + root file system byte for byte equal to that image
 * WHAT IT CANNOT PROVE (the `cannot_prove` list; plain facts, not guesses):
 *   rootfs_content        without --compare. EROFS keeps no checksum of file data, and the LZMA streams it stores carry none
 *                         (MicroLZMA): a flipped bit inside compressed data can decode to wrong bytes without an error; an
 *                         uncompressed block has no check at all. Only the kernel has a CRC of its content.
 *   overlay_content       the settings partition after the root file system changes with every save: nothing to compare with
 *   weak_cells            on a part without internal ECC (the W25Q128): a cell that reads right today is not found, and a
 *                         bit that flipped is visible only in the kernel (CRC) or with --compare
 *   multi_bit_errors      the S25FL128S's ECC corrects ONE bit per 16-byte unit and flags it; a unit with more flipped bits
 *                         is not reported as such by the part
 *   units_programmed_twice  a unit programmed more than once since its erase has its ECC off (ECCDI): counted, not checked
 *
 * PURE tier: the tree walk over slot_inspect's VFS, the superblock CRC, the image-file comparison plan, the ECC accounting per
 * region, the verdict, the document. The program is slot_verify.c (opens everything O_RDONLY).
 */
#ifndef SV_H
#define SV_H

#include "base/base.h"
#include "str/str.h"
#include "si.h"

#define SV_VERSION        "1"
#define SV_MAX_DIRS       8192u
#define SV_MAX_ENTRIES    4096u                   /* entries of ONE directory */
#define SV_DIRPATH_POOL   (256u << 10)
#define SV_NAME_POOL      (256u << 10)
#define SV_FAIL_LIST      8u
#define SV_CACHE_CAP      (4u << 20)              /* one LZMA extent decoded whole (si.h si_mem.cache) */

/* ---- the walk ---- */
struct sv_walk {
	u32 dirs, files, links, others;
	u64 bytes;                         /* file bytes produced by the decoders */
	u32 failed;                        /* files / directories / links that could not be read whole */
	char fail_path[SV_FAIL_LIST][96];
	u32 nfail;
	bool truncated;                    /* a directory had more than SV_MAX_ENTRIES entries or the tree more than SV_MAX_DIRS
					      directories: not every file was read */
	bool done;                         /* the whole tree was walked (no timeout, nothing truncated) */
};
/* read every file of the root file system; never fails (errors are counted, codes recorded in s) */
void sv_walk_tree(struct si *s, const struct si_fsops *ops, void *fs, struct sv_walk *w);

/* ---- the EROFS superblock checksum ---- */
u32 sv_crc32c(u32 crc, const u8 *p, u32 n);   /* the raw CRC32C (no final xor), as the kernel's crc32c(~0, …) */
/* blk: the rootfs' first block (>= 1024 + 128 bytes; blksz bytes); -1 no checksum feature, 0 bad, 1 good */
int sv_erofs_sb_crc(const u8 *blk, u32 blksz);

/* ---- the ECC status of the slot, by region ---- */
enum { SV_R_KERNEL = 0, SV_R_ROOTFS, SV_R_REST, SV_R_N };
struct sv_ecc {
	bool supported, scanned, done;
	bool requested;                    /* the run asked for the scan (no --no-ecc) and the part has ECC: only then can the
	                                    * verdict wait for it */
	u64 slot_off, slot_size;
	u64 r_end[SV_R_N];                 /* absolute end of each region (kernel, rootfs, the rest of the slot) */
	u32 units[SV_R_N], eccdi[SV_R_N], eeccd[SV_R_N], eecc[SV_R_N], unreadable[SV_R_N];
	u32 first_event;                   /* the first EECCD/EECC unit's address, 0 none */
};
const char *sv_region_name(u32 r);
/* n status bytes (ECCSR[2:0], 0xFF = unreadable) of the units starting at absolute address abs */
void sv_ecc_feed(struct sv_ecc *e, u64 abs, const u8 *st, u32 n);

/* ---- the run, the verdict, the document ---- */
struct sv_run {
	s32 slot;                          /* 0 / 1, -1 unknown */
	s32 mtd;
	char dev[32];
	bool booted, committed_known, committed, valid_known, valid, retired;
	u64 slot_off, slot_size;
	struct si *s;                      /* slot_inspect's result (uImage, rootfs) */
	int sb_crc;                        /* -1 n/a, 0 bad, 1 good */
	struct sv_walk w;
	bool walked;
	struct sv_ecc ecc;
	char part[32];
	bool part_ecc;
	/* --compare */
	const char *cmp_file;
	bool cmp_done, cmp_equal, cmp_file_bad;
	u64 cmp_bytes, cmp_first_diff;     /* the first differing offset (cmp_equal false) */
	u64 overlay_off;                   /* the first byte after the root file system, 64 KiB aligned (0 unknown) */
	const char *overlay_kind;          /* "jffs2" "erased" "other" NULL */
	u32 cost_ms;
};
const char *sv_verdict(const struct sv_run *r);   /* intact | intact_corrected | damaged | empty | unknown | incomplete */
int sv_exit_code(const struct sv_run *r);         /* 0 intact (or corrected) · 1 damaged / empty / unknown · 2 incomplete */
void sv_render(strbuf *sb, const struct sv_run *r);
void sv_render_text(strbuf *sb, const struct sv_run *r);

#endif
