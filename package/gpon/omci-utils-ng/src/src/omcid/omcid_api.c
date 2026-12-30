/* SPDX-License-Identifier: GPL-2.0-only */
/*@ omcid_api.c — the driver-facing transport (SYS tier, MIPS only): the dev_ctl ioctl wrapper, the 4-fd context
 * open/close, and the OMCI RX (event-FIFO pop) / TX (GPE send) paths.
 *
 * (framework, 2026-10-13 — the harness findings (a)-(c), each re-derived from stock2's code):
 *  (a) EVERY ioctl passes the 12-byte Lantiq exchange {s32 error; u32 length; void *p_data} (gpon/gpon.h
 *      struct gpon_exchange), never the payload itself (DATA: stock2 omci_api_dev_ctl 0x432244: x = {0, data_sz,
 *      p_data} on its stack, ioctl(fd, cmd, &x) through IFXOS_DeviceControl 0x447b24; the 7.5.1 driver copies 12 bytes
 *      in and back — harness README, oracle mod_onu ~0x4c268/0x4c6d8). A pure-READ request (_IOC dir == 2, cmd >> 29)
 *      has its payload zeroed first (@0x432244-0x43225c). Result = the smaller of the ioctl's return and x.error
 *      (`slt` @0x432274): a driver error code reaches the caller, an EVENT_FIFO overflow warning (x.error 1) does not.
 *      Ours: ioctl's -errno where stock2 has -1 — every caller tests non-zero only.
 *  (b) an EMPTY event FIFO answers ioctl 0 with x.error -1 and x.length 0 (oracle peek-NULL arm, harness README) ->
 *      dev_ctl's -1, which stock2's event thread treats as "nothing" ("onu fifo event get failed", back to select);
 *      omci_rx_event returns 0 for it. An element is {id, len, len, frame}: stock2 reads the length from element byte 8
 *      (@0x433c30), drops len >= 1981 ("Wrong OMCI message length") and omci_msg_recv drops len >= 1977 (@0x406fa6);
 *      len = 4 + frame bytes, the frame at byte 12.
 *  (c) TX hands the driver the frame WITHOUT the MIC: baseline 44 B (40 + the 00 00 00 28 trailer), extended 10 +
 *      content (omci_tx_wire_len, omcid_omci.c), length word = that count, exchange length = count + 4 (@0x432390).
 * Every ioctl goes through ioctl (and the RX wait through io_poll_one in omcid_main.c) — the harness's phase 2 wraps
 * exactly those two (-Wl,--wrap=ioctl/io_poll_one).
 *  (d) OUR OMCI HOOK, omcid's own code (TASKS #608 brought lib_hook in-process; since #632 step 3 lib_hook.so and
 *      src/omci_io are gone): every ioctl leaves through dev_ioctl() below. The two OMCI ids — the TX send
 *      (omci_tx -> dev_ctl) and the event-FIFO pop (omci_rx_event) — go through omio_hook() (src/omcid/omcid_hook.h,
 *      defined by omcid_hook.c), which sees the SAME 12-byte exchange the vendor omcid hands its ioctl() (x on
 *      this stack: {0, 4+n, ex} / {0, 1992, elem}) and issues the real ioctl through dev_next = ioctl, so the driver
 *      (and the harness's wrap) sees what the hook passed on; every other request goes straight to ioctl (as lib_hook.so
 *      did with libc's ioctl). omio_init() runs first thing in main (omcid_main.c). Test: src/omcid/hooktest/.
 */
#include "omcid.h"
#include "base/base.h"
#include "gpon/gpon.h"
#include "gpon/pon_hal.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/eventfd.h>
#include "omcid_hook.h"
#include "omcid_detect.h"   /*@ TASKS #632 N2.7: every answer sent, to the engine's detectors */

#if defined(__mips__)

static bool g_hal_omci_pkt = false;

#define OMCID_RX_XLEN 1992u          /* DATA: the exchange length stock2 passes for the FIFO read (li v0,1992 @0x433a7a) */
#define OMCID_RX_BUF  2048u          /* the driver copies the whole element regardless of length (gpon/gpon.h) */


_Static_assert(OMCID_IOC_OMCI_SEND == OMIO_HOOK_SEND && OMCID_IOC_EVENT_FIFO == OMIO_HOOK_EVENT,
		 "the hook's two ids are omcid's RX and TX ids");

/*@ the driver behind the hook (its "next"): ioctl, as 0 / -errno — the hook tests the sign only and returns the value, and
 * dev_ctl hands the smaller of it and the driver's error on (kept -errno, W833: dev_ctl's callers saw -errno before) */
static int dev_next(int fd, unsigned long request, void *arg)
{
	int r = ioctl(fd, (int)request, arg);
	return r < 0 ? -errno : r;
}

/* (d): THE routing — the two OMCI ids through the hook, everything else straight to the driver */
static int dev_ioctl(int fd, u32 cmd, struct gpon_exchange *x)
{
	if (omio_hook_id(cmd))
		return omio_hook(fd, cmd, x, dev_next);
	return dev_next(fd, cmd, x);
}

int dev_ctl(u8 remote, int fd, u32 cmd, void *p_data, u32 data_sz)
{
	struct gpon_exchange x;
	int rc;
	(void)remote;   /* the 4.5.0 remote-proxy path: not used */
	if (fd < 0)
		return -EBADF;
	if ((cmd >> 29) == 2u && p_data && data_sz)
		memset(p_data, 0, data_sz);
	x.error = 0;
	x.length = data_sz;
	x.p_data = p_data;
	rc = dev_ioctl(fd, cmd, &x);
	return x.error < rc ? x.error : rc;
}

/* the seams the PURE omci_api_* layer routes through */
static int dev_issue_onu(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (pon_hal_is_active())
		return pon_hal_omcid_ioctl(false, cmd, data, size);
	return dev_ctl(0, ctx->onu_fd, cmd, data, size);
}

static int dev_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (pon_hal_is_active())
		return pon_hal_omcid_ioctl(true, cmd, data, size);
	return dev_ctl(0, ctx->optic_fd, cmd, data, size);
}

static int dev_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	if (pon_hal_is_active())
		return pon_hal_omcid_ioctl(fd == OMCID_FD_OPTIC || fd == OMCID_FD_OPTIC_EV, cmd, data, size);
	int f = fd == OMCID_FD_ONU ? ctx->onu_fd : fd == OMCID_FD_OPTIC ? ctx->optic_fd :
		fd == OMCID_FD_ONU_EV ? ctx->onu_fd_nfc : ctx->optic_fd_nfc;
	return dev_ctl(0, f, cmd, data, size);
}

/*@ omci_api_init 0x432538 opens /dev/onu0, /dev/optic0, /dev/onu0, /dev/optic0 in that order (api+8, +12, +16, +20 —
 * DATA: the four IFXOS_DeviceOpen calls @0x4325cc-0x4325e6; objdump 2.46 mis-resolves two of their PC-relative pool
 * loads, recomputed from the encoding) and fails if either onu or either optic open failed. The event fds are opened
 * O_NONBLOCK here (ours: the RX loop polls them; stock2 select()s and reads blocking — the FIFO read itself never
 * blocks: an empty FIFO answers at once, (b)). */
int omci_ctx_open(struct omci_ctx *ctx, struct mib *mib)
{
	int fd;
	memset(ctx, 0, sizeof *ctx);
	ctx->onu_fd = ctx->onu_fd_nfc = ctx->optic_fd = ctx->optic_fd_nfc = -1;
	ctx->mib = mib;
	ctx->dev_issue = dev_issue_onu;
	ctx->dev_issue_optic = dev_issue_optic;
	ctx->dev_issue_fd = dev_issue_fd;
	omcid_run_defaults(ctx);

	if (pon_hal_is_active()) {
		ctx->onu_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
		ctx->optic_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
		ctx->onu_fd_nfc = pon_hal_omci_sock_open(&g_hal_omci_pkt);
		ctx->optic_fd_nfc = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
		if (ctx->onu_fd < 0 || ctx->onu_fd_nfc < 0 ||
		    ctx->optic_fd < 0 || ctx->optic_fd_nfc < 0) {
			omci_ctx_close(ctx);
			return -ENODEV;
		}
		return 0;
	}

	fd = open(OMCID_DEV_ONU, O_RDWR | O_CLOEXEC);
	if (fd < 0) fd = -errno;
	if (fd >= 0) ctx->onu_fd = fd;
	fd = open(OMCID_DEV_OPTIC, O_RDWR | O_CLOEXEC);
	if (fd < 0) fd = -errno;
	if (fd >= 0) ctx->optic_fd = fd;
	fd = open(OMCID_DEV_ONU, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) fd = -errno;
	if (fd >= 0) ctx->onu_fd_nfc = fd;
	fd = open(OMCID_DEV_OPTIC, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) fd = -errno;
	if (fd >= 0) ctx->optic_fd_nfc = fd;
	if (ctx->onu_fd < 0 || ctx->onu_fd_nfc < 0 || ctx->optic_fd < 0 || ctx->optic_fd_nfc < 0) {
		omci_ctx_close(ctx);
		return -ENODEV;   /* "Can't open %s %d %d" */
	}
	return 0;
}

/* stock2 omci_api_shutdown 0x432164 closes the four device fds with IFXOS_DeviceClose 0x447b00 (`jalx close`) */
void omci_ctx_close(struct omci_ctx *ctx)
{
	if (ctx->onu_fd >= 0)       close(ctx->onu_fd);
	if (ctx->onu_fd_nfc >= 0)   close(ctx->onu_fd_nfc);
	if (ctx->optic_fd >= 0)     close(ctx->optic_fd);
	if (ctx->optic_fd_nfc >= 0) close(ctx->optic_fd_nfc);
	ctx->onu_fd = ctx->onu_fd_nfc = ctx->optic_fd = ctx->optic_fd_nfc = -1;
}

/*@ one ONU event-FIFO pop, ANY id (stock2 event thread 0x433a76; its per-id arms hand each element to its subsystem):
 * 1 = an element: *id, and in out (*out_len bytes) for id 4 the OMCI frame (element +12, the repeated length @+8 minus 4 —
 * stock2 @0x433c30), for any other id the payload after the {id, len} header (element +8, len @+4); 0 = the FIFO is empty
 * or an OMCI element was dropped for its length; -errno = the ioctl failed. */
int omci_rx_event(struct omci_ctx *ctx, u32 *id, u8 *out, u32 cap, u32 *out_len)
{
	static u8 elem[OMCID_RX_BUF];
	struct gpon_exchange x;
	u32 len;
	int rc;

	if (pon_hal_is_active()) {
		int got = pon_hal_omci_recv(ctx->onu_fd_nfc, g_hal_omci_pkt, out, cap, out_len);
		if (got > 0) {
			*id = OMCID_EV_OMCI;
			omio_hal_recv(out, *out_len);
		}
		return got;
	}

	memset(elem, 0, OMCID_RX_XLEN);          /* a pure-READ request: dev_ctl's memset */
	x.error = 0;
	x.length = OMCID_RX_XLEN;
	x.p_data = elem;
	rc = dev_ioctl(ctx->onu_fd_nfc, OMCID_IOC_EVENT_FIFO, &x);
	if (rc < 0)
		return rc;
	if (x.error < 0 || x.length == 0)
		return 0;                           /* (b): the empty FIFO */
	*id = get_be32(elem);
	if (*id != OMCID_EV_OMCI) {
		len = get_be32(elem + 4);
		if (len > cap || 8u + len > OMCID_RX_BUF)
			return -ENOBUFS;
		memcpy(out, elem + 8, len);
		*out_len = len;
		return 1;
	}
	len = get_be32(elem + 8);                       /*@ the repeated length (stock2 @0x433c30) */
	if (len >= 1977u || len < 4u)
		return 0;   /* >= 1981 "Wrong OMCI message length"; 1977..1980 omci_msg_recv's bounds error — both dropped */
	if (len - 4u > cap || 12u + len - 4u > OMCID_RX_BUF)
		return -ENOBUFS;
	memcpy(out, elem + 12, len - 4u);
	*out_len = len - 4u;
	return 1;
}

/*@ one optic event-FIFO pop (stock2 event thread @0x434152-0x4341a6: dev_ctl(api+20, FIO_OPTIC_EVENT_FIFO 0x4010dc00, 16 B)
 * when select says the optic fd is readable; < 0 -> "optic fifo event get failed"). The element is {id, len, data[8]}:
 * stock2 tests word 0 == 4 (an alarm) and reads its code at +8. 1 = an element (*id, the 8 payload bytes in out[8]),
 * 0 = nothing, -errno = the ioctl failed. */
int omci_rx_optic_event(struct omci_ctx *ctx, u32 *id, u8 out[8], u32 *out_len)
{
	u8 el[16];
	int rc;
	if (pon_hal_is_active()) {
		*id = 0u;
		*out_len = 0u;
		return 0;
	}
	memset(el, 0, sizeof el);
	rc = dev_ctl(0, ctx->optic_fd_nfc, OMCID_IOC_OPTIC_EVENT_FIFO, el, sizeof el);
	if (rc < 0)
		return rc;
	*id = get_be32(el);
	*out_len = get_be32(el + 4) < 8u ? get_be32(el + 4) : 8u;
	memcpy(out, el + 8, 8);
	return *id ? 1 : 0;
}

int omci_tx(struct omci_ctx *ctx, const u8 *msg, u32 len)
{
	static u8 ex[4 + OMCI_FRAME_MAX];
	u32 n = omci_tx_wire_len(msg, len);
	if (!n)
		return -EINVAL;
	int rc;
	if (pon_hal_is_active()) {
		rc = pon_hal_omci_send(ctx->onu_fd_nfc, g_hal_omci_pkt, msg, n);
		omio_hal_send(rc, msg, n);
		if (rc >= 0)
			omcid_det_tx(msg, n);
		return rc;
	}
	set_be32(ex, n);
	memcpy(ex + 4, msg, n);
	rc = dev_ctl(0, ctx->onu_fd, OMCID_IOC_OMCI_SEND, ex, 4 + n);
	/*@ TASKS #632 N2.7: the engine's detectors see the message AS SENT — the in-process hook's policy stage rewrites ex in place,
	 * and the stats page counts what the driver accepted (omcid_detect.h) */
	if (rc >= 0)
		omcid_det_tx(ex + 4, n);
	return rc;
}

#endif /* __mips__ */
