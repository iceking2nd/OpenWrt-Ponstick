# SPDX-License-Identifier: GPL-2.0-only
# src/boot_readahead/tool.mk — the boot's read-ahead on the second hardware thread (TASKS #876, W1454 part BO). Included by
# ../../Makefile. Why and how: boot_readahead.c's header.
#
#   build/mips/boot_readahead           the program: DYNAMIC musl, libc only (a static one would add its libc to the clusters
#                                       the boot reads first), unstripped
#   build/mips/boot_readahead.stripped  what the package installs at /usr/sbin/boot_readahead (`make release`); the preinit
#                                       hook that starts it is the falcon base-files' lib/preinit/01_boot_readahead
#   build/host/boot_readahead_host      the same source for x86_64 with ASan/UBSan (the test)
#   make test-boot_readahead            the host program on temporary files: no list, a missing path, a list of files of
#                                       several sizes (each read, rc 0), a CPU that does not exist (not fatal), usage errors
#   make test-boot_order                the image's order-list resolver's selftest (target/linux/lantiq/image/
#                                       erofs_order_resolve.py --selftest, in the inner tree: it writes the read-ahead list
#                                       this program reads): a stale path fails, @rest expands, the output is stable.
#                                       ORDER_RESOLVE=FILE runs another copy (a scratch copy of the inner tree)
.DEFAULT_GOAL := all

BRA_DIR       := src/boot_readahead
BRA_SRC       := $(BRA_DIR)/boot_readahead.c lib/crc32/crc32.c
BRA_HDR       := src/common/omng_bootjob.h src/common/omng_envsafe.h lib/crc32/crc32.h
$(BM)/boot_readahead: $(BRA_SRC) $(BRA_HDR)
	$(CC) $(STATICFL) -Isrc/common $(LTO_LD) $(LDDYN) -o $@ $(BRA_SRC)

$(BM)/boot_readahead.stripped: $(BM)/boot_readahead
	$(STRIP) -o $@ $<

$(BH)/boot_readahead_host: $(BRA_DIR)/boot_readahead.c | $(BH)
	$(HOSTCC) -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror \
	    -Wno-unused-parameter -o $@ $(BRA_DIR)/boot_readahead.c

test-boot_readahead: $(BH)/boot_readahead_host
	python3 -I $(BRA_DIR)/test/boot_readahead_test.py --prog $(abspath $(BH)/boot_readahead_host)

test-boot_order:
	python3 -I $(ORDER_RESOLVE) --selftest
