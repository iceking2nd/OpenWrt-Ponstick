#!/bin/sh
# Exercise the actual early boot command-line fixup and OMCI timer on the host.
set -eu
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
svc=package/gpon/omci-utils-ng/src/src/omcid/omcid_svc.c
{
cat <<'C'
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define __init
#define __initdata
#define panic(...) abort()
#define fdt_path_offset(fdt,path) 0
#define fdt_getprop_w(fdt,c,key,len) (*(len)=strlen(fdt)+1,(void)(c),(char *)(fdt))
typedef uint32_t u32;
static u32 g_dirty, g_saturn_starting, g_quiet_since, g_write_since;
C
sed -n '/^static volatile char saturn_root/,/^}/p' target/linux/cortina/files-6.18/arch/mips/cortina/setup.c
sed -n '/^#define SVC_QUIET_MS/p; /^#define SVC_READS_MS/p; /^u32 omcid_svc_wait_ms(/,/^}/p' "$svc"
cat <<'C'
int main(void) {
	char args[] = "console=ttyS0 root=/dev/mtdblock4 rootfstype=squashfs,jffs2 mtdparts=flash";
	saturn_fix_root(args);
	assert(strstr(args, "mtdblock4 rootfstype=squashfs,jffs2"));
	saturn_root[sizeof saturn_root-2]='7';
	saturn_fs[sizeof saturn_fs-2]='E';
	saturn_fix_root(args);
	assert(strstr(args,"mtdblock7 rootfstype=erofs "));
	assert(strstr(args," mtdparts=flash"));
	char direct[] = "root=/dev/mtdblock7 rootfstype=erofs mtdparts=flash";
	saturn_root[sizeof saturn_root-2]='4';
	saturn_fs[sizeof saturn_fs-2]='S';
	saturn_fix_root(direct);
	assert(strstr(direct,"mtdblock4 ") && !strstr(direct,"rootfstype="));
	assert(strstr(direct," mtdparts=flash"));
	assert(omcid_svc_wait_ms(0)==UINT32_MAX);
	g_dirty=g_saturn_starting=1;
	assert(omcid_svc_wait_ms(299)==1);
	assert(omcid_svc_wait_ms(300)==0);
	g_quiet_since=742;
	assert(omcid_svc_wait_ms(749)==1 && !omcid_svc_wait_ms(750));
	g_quiet_since=g_write_since=UINT32_MAX-99;
	assert(omcid_svc_wait_ms(100)==100);
	g_saturn_starting=0;
	assert(omcid_svc_wait_ms(100)==800);
	return 0;
}
C
} >"$tmp/boot.c"
cc -O2 -Wall -Werror "$tmp/boot.c" -o "$tmp/boot"
"$tmp/boot"
echo 'Saturn bootargs and initial OMCI placement timer passed'
