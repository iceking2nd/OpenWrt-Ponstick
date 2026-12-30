// SPDX-License-Identifier: GPL-2.0-only
/* Host-side tests. Redirect sysfs writes to a recorder, never to a device. */
#include "gpon/backend_saturn.c"
#include <assert.h>

static char path[64], writes[4096];
int __wrap_open(const char *file, int flags, ...)
{
	assert((flags & O_ACCMODE) == O_WRONLY);
	snprintf(path, sizeof path, "%s", strrchr(file, '/') + 1);
	return 200;
}
ssize_t __wrap_write(int fd, const void *buf, size_t len)
{
	assert(fd == 200);
	size_t pos = strlen(writes);
	int rc = snprintf(writes + pos, sizeof writes - pos, "%s %.*s\n", path,
			  (int)len, (const char *)buf);
	assert(rc > 0 && (size_t)rc < sizeof writes - pos);
	return len;
}
int __wrap_close(int fd)
{
	assert(fd == 200);
	return 0;
}

int main(void)
{
	g_sat_checked = g_sat_native = 1;
	struct pon_hal_svc_rule r[] = {
		{ .gem_id = 1024, .alloc_id = 1024, .router_vid = 45, .olt_vid = 45 },
		{ .gem_id = 1536, .alloc_id = 1024, .router_vid = 43, .olt_vid = 43 },
		{ .gem_id = 1792, .alloc_id = 1024, .router_vid = 4, .olt_vid = 111 },
	};
	assert(!saturn_find_active_tcont(1024, false));
	g_sat_tconts[0] = (struct sat_tcont_ent){ .used=true, .hw_set=true, .alloc_id=1024 };
	assert(saturn_find_active_tcont(0, false) == 1);
	g_sat_gems[1] = (struct sat_gem_ent){ .used=true, .gem_id=65534 };
	pon_hal_svc_sync(r, 3);
	assert(strstr(writes, "svc_rule add 2 1 45 45 0\n"));
	assert(strstr(writes, "svc_rule add 3 1 43 43 0\n"));
	assert(strstr(writes, "svc_rule add 4 1 4 111 0\nsvc_rule commit\n"));
	g_sat_tconts[1] = (struct sat_tcont_ent){ .used=true, .hw_set=true, .alloc_id=1025 };
	assert(!saturn_find_active_tcont(0, false));
	assert(!saturn_find_active_tcont(1026, false));
	r[2].alloc_id = 1025;
	writes[0] = 0;
	pon_hal_svc_sync(r, 3);
	assert(strstr(writes, "gem add 4 1792 2 0 0\n"));
	assert(strstr(writes, "svc_rule add 4 2 4 111 0\n"));
	/* Untagged router-side VLAN (uvlan / PVID) maps to rvid=0 */
	struct pon_hal_svc_rule u = {
		.gem_id = 1024, .alloc_id = 1024,
		.router_vid = PON_HAL_SVC_VID_UNTAGGED, .olt_vid = 41,
	};
	writes[0] = 0;
	pon_hal_svc_sync(&u, 1);
	assert(strstr(writes, "svc_rule add 2 1 0 41 0\nsvc_rule commit\n"));
	g_sat_tconts[1].hw_set = false;
	assert(!saturn_find_active_tcont(1025, false));
	for (int i = 1; i < 128; i++)
		g_sat_gems[i].used = true;
	assert(saturn_gem_alloc_slot(1800) < 0);
	assert(saturn_gem_alloc_slot(1792) == 4);
	puts("Saturn OMCI service mapping passed");
}
