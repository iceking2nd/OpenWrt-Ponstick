#!/bin/sh
# SPDX-License-Identifier: GPL-2.0+
set -eu
cd "$(dirname "$0")/../../.."
out=${1:?provide an absolute temporary build directory}
case "$out" in /*) ;; *) exit 2 ;; esac
mkdir -p "$out"
cp package/saturn/saturn-offload/src/* "$out/"
export STAGING_DIR=$PWD/staging_dir/target-mipsel_mips1_glibc
set -- "$PWD"/staging_dir/toolchain-mipsel_mips1_*/bin/mipsel-openwrt-linux-gcc
test "$#" = 1
cross=${1%gcc}
make -C build_dir/target-mipsel_mips1_glibc/linux-cortina_saturn/linux-6.18.68 \
	ARCH=mips CROSS_COMPILE="$cross" M="$out" \
	SATURN_DRIVER="$PWD/target/linux/cortina/files-6.18/drivers/net/ethernet/cortina" modules
"${cross}strip" -g "$out/saturn_live.ko"
"${cross}strip" -g "$out/saturn_dq.ko"
# v8 MIPS build: the diagnostic has one consuming TX call. An inline
# net_xmit_eval(dev_queue_xmit(...)) emitted two calls and panicked v8.
calls=$("${cross}objdump" -r "$out/saturn_live.ko" |
	awk '$2 == "R_MIPS_26" && $3 == "__dev_queue_xmit" { n++ } END { print n+0 }')
if [ "$calls" -ne 1 ]; then
	echo "Expected one __dev_queue_xmit call in saturn_live.ko, found $calls" >&2
	exit 1
fi
