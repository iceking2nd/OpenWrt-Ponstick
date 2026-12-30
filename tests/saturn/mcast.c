#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#define BIT(n)		(1UL << (n))
#define BIT_ULL(n)	(1ULL << (n))
#define PAGE_SIZE	4096
#define SATURN_EPON_MCAST_MAX	16
#define SATURN_EPON_ARB_MC_MAX	64
#define SATURN_EPON_ARB_MC_FIRST	4
#define SATURN_EPON_MCGID_MAX	256

#define L2FE_ARB_MC_FIB_ACCESS	0x162c
#define L2FE_FDB_CTRL		0x1c2c
#define L2FE_FDB_ACCESS		0x1ca4
#define L2FE_MCGID_ACCESS	0x4ac4

struct saturn_epon_mcast_entry {
	bool valid;
	u8 mac[6];
	u16 vid;
	u64 ports;
	u16 mcgid;
};

struct saturn_epon_arb_mc_entry {
	bool valid;
	u8 dst;
	u8 refs;
};

struct mutex {
	int dummy;
};

struct ca_saturn_priv {
	void *ne;
	bool hw_inited;
	struct saturn_epon_mcast_entry epon_mcast[SATURN_EPON_MCAST_MAX];
	struct saturn_epon_arb_mc_entry epon_arb_mc[SATURN_EPON_ARB_MC_MAX];
	u8 epon_mcgid_used[SATURN_EPON_MCGID_MAX];
	struct mutex epon_l2_lock;
};

struct net_device {
	struct ca_saturn_priv *priv;
};

#define mutex_lock(m)		((void)(m))
#define mutex_unlock(m)		((void)(m))
#define netdev_priv(ndev)	((ndev)->priv)
#define netdev_warn(ndev, fmt, ...)	((void)(ndev))
#define lower_32_bits(x)	((u32)((u64)(x) & 0xffffffffU))
#define upper_32_bits(x)	((u32)(((u64)(x)) >> 32))

static inline void udelay(unsigned long us)
{
	(void)us;
}

static int scnprintf(char *buf, size_t size, const char *fmt, ...)
{
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf, size, fmt, ap);
	va_end(ap);
	return n < 0 ? n : (size_t)n >= size ? (int)size - 1 : n;
}

#define REG_WORDS	(0x5000 / 4)
static u32 regs[REG_WORDS];
static struct {
	u32 off;
	u32 val;
} wlog[4096];
static int wlog_n;

static u32 ne_rd(struct ca_saturn_priv *priv, u32 off)
{
	(void)priv;
	if (off >= 0x5000)
		return 0;
	return regs[off >> 2];
}

static void ne_wr(struct ca_saturn_priv *priv, u32 off, u32 val)
{
	(void)priv;
	if (wlog_n < (int)(sizeof(wlog) / sizeof(wlog[0]))) {
		wlog[wlog_n].off = off;
		wlog[wlog_n].val = val;
		wlog_n++;
	}
	if (off >= 0x5000)
		return;
	if (off == L2FE_MCGID_ACCESS || off == L2FE_ARB_MC_FIB_ACCESS ||
	    off == L2FE_FDB_ACCESS)
		regs[off >> 2] = val & ~BIT(31);
	else
		regs[off >> 2] = val;
}

static void reset_mock(void)
{
	memset(regs, 0, sizeof(regs));
	memset(wlog, 0, sizeof(wlog));
	wlog_n = 0;
}

static bool saw_write(u32 off, u32 val)
{
	int i;

	for (i = 0; i < wlog_n; i++)
		if (wlog[i].off == off && wlog[i].val == val)
			return true;
	return false;
}

#include "mcast.inc"

static void check(bool cond, const char *msg)
{
	if (!cond) {
		fprintf(stderr, "FAIL: %s\n", msg);
		exit(1);
	}
}

static void test_fdb_words(void)
{
	const u8 mac[6] = { 0x01, 0x00, 0x5e, 0x01, 0x02, 0x03 };
	u32 w[4];

	epon_fdb_mcast_words(mac, 0x0f9c, 5, w);
	check(w[0] == 0x00000000U, "fdb word0");
	check(w[1] == 0x0802f008U, "fdb word1");
	check(w[2] == 0x101fce00U, "fdb word2");
	check(w[3] == 0x00180405U, "fdb word3");
}

static void test_mcgid_and_arb_hw(void)
{
	struct ca_saturn_priv priv;
	u64 map = 0;
	u32 fib[4];

	memset(&priv, 0, sizeof(priv));
	reset_mock();

	check(epon_mcgid_hw_set(&priv, 7, 0x123456789abcdef0ULL) == 0,
	      "mcgid set return");
	check(ne_rd(&priv, 0x4acc) == 0x9abcdef0U, "mcgid low word");
	check(ne_rd(&priv, 0x4ac8) == 0x12345678U, "mcgid high word");
	check(saw_write(0x4ac4, 0xc0000007U), "mcgid set command");
	check(epon_mcgid_hw_get(&priv, 7, &map) == 0, "mcgid get return");
	check(map == 0x123456789abcdef0ULL, "mcgid get value");
	check(saw_write(0x4ac4, 0x80000007U), "mcgid get command");
	check(epon_mcgid_hw_set(&priv, 256, 0) == -EINVAL,
	      "mcgid index limit");
	check(epon_mcgid_hw_get(&priv, 256, &map) == -EINVAL,
	      "mcgid get index limit");

	reset_mock();
	fib[0] = 0xc002U | (16U << 4);
	fib[1] = 0;
	fib[2] = 0;
	fib[3] = 0;
	check(epon_arb_mc_fib_hw_set(&priv, 5, fib) == 0,
	      "arb fib set return");
	check(ne_rd(&priv, 0x1630) == fib[0], "arb fib data0");
	check(saw_write(0x162c, 0xc0000005U), "arb fib set command");
	memset(fib, 0, sizeof(fib));
	check(epon_arb_mc_fib_hw_get(&priv, 5, fib) == 0,
	      "arb fib get return");
	check(fib[0] == (0xc002U | (16U << 4)), "arb fib get value");
	check(saw_write(0x162c, 0x80000005U), "arb fib get command");
	check(epon_arb_mc_fib_hw_set(&priv, 64, fib) == -EINVAL,
	      "arb fib index limit");
}

static void test_fdb_hw(void)
{
	const u8 mac[6] = { 0x01, 0x00, 0x5e, 0x01, 0x02, 0x03 };
	struct ca_saturn_priv priv;

	memset(&priv, 0, sizeof(priv));
	reset_mock();
	check(epon_fdb_mcast_hw_set(&priv, mac, 0x0f9c, 5, true) == 0,
	      "fdb add return");
	check(saw_write(L2FE_FDB_CTRL, 0), "fdb ctrl write");
	check(ne_rd(&priv, 0x1ca8) == 0x00000000U, "fdb data0");
	check(ne_rd(&priv, 0x1cac) == 0x0802f008U, "fdb data1");
	check(ne_rd(&priv, 0x1cb0) == 0x101fce00U, "fdb data2");
	check(ne_rd(&priv, 0x1cb4) == 0x00180405U, "fdb data3");
	check(saw_write(L2FE_FDB_ACCESS, 0x80000045U), "fdb add command");

	reset_mock();
	check(epon_fdb_mcast_hw_set(&priv, mac, 0x0f9c, 5, false) == 0,
	      "fdb del return");
	check(saw_write(L2FE_FDB_ACCESS, 0x80000085U), "fdb del command");
	check(ne_rd(&priv, 0x1cb4) == 0x00180405U, "fdb del data3");
}

static void test_group_add_update_delete(void)
{
	const u8 mac[6] = { 0x01, 0x00, 0x5e, 0x01, 0x02, 0x03 };
	struct ca_saturn_priv priv = { 0 };
	struct net_device ndev = { .priv = &priv };
	u64 ports = BIT_ULL(6) | BIT_ULL(16) | BIT_ULL(32 + 2);
	char buf[256];
	ssize_t n;

	priv.hw_inited = true;
	priv.epon_mcgid_used[0] = 1;
	reset_mock();

	check(ca_saturn_eth_epon_mcast_add(&ndev, mac, 0x0f9c, ports) == 0,
	      "group add");
	check(priv.epon_mcast[0].valid, "group valid");
	check(priv.epon_mcast[0].mcgid == 1, "group mcgid 1");
	check(priv.epon_mcast[0].ports == ports, "group ports");
	check(priv.epon_arb_mc[4].valid && priv.epon_arb_mc[4].dst == 6,
	      "arb entry 4 dst 6");
	check(priv.epon_arb_mc[5].valid && priv.epon_arb_mc[5].dst == 16,
	      "arb entry 5 dst 16");
	check(priv.epon_arb_mc[6].valid && priv.epon_arb_mc[6].dst == 34,
	      "arb entry 6 dst 34");
	check(ne_rd(&priv, 0x1630) == (0xc002U | (34U << 4)),
	      "arb fib word0 for last target");
	check(ne_rd(&priv, 0x4acc) == 0x70U && ne_rd(&priv, 0x4ac8) == 0,
	      "mcgid bitmap bits 4..6");
	check(saw_write(0x4ac4, 0xc0000001U), "mcgid 1 write");
	check(saw_write(L2FE_FDB_ACCESS, 0x80000045U), "fdb mc add");
	check(priv.epon_mcgid_used[1] == 1, "mcgid 1 marked used");

	n = ca_saturn_eth_epon_mcast_status(&ndev, buf, sizeof(buf));
	check(n > 0 && strstr(buf, "mcgid 1") && strstr(buf, "hw 0x70"),
	      "status shows group and hw bitmap");

	/* Update to only LAN: old targets are released and bitmap shrinks. */
	reset_mock();
	check(ca_saturn_eth_epon_mcast_add(&ndev, mac, 0x0f9c, BIT_ULL(6)) == 0,
	      "group update");
	check(!priv.epon_arb_mc[5].valid && !priv.epon_arb_mc[6].valid,
	      "old arb targets released");
	check(priv.epon_arb_mc[4].valid && priv.epon_arb_mc[4].refs == 1,
	      "lan arb target kept once");
	check(ne_rd(&priv, 0x4acc) == BIT(4), "mcgid bitmap only LAN");
	check(saw_write(L2FE_FDB_ACCESS, 0x80000085U), "fdb delete on update");
	check(saw_write(L2FE_FDB_ACCESS, 0x80000045U), "fdb add on update");

	/* Delete removes FDB, clears MCGID and releases ARB entry. */
	reset_mock();
	check(ca_saturn_eth_epon_mcast_del(&ndev, mac, 0x0f9c) == 0,
	      "group delete");
	check(!priv.epon_mcast[0].valid, "group cleared");
	check(!priv.epon_arb_mc[4].valid, "arb target cleared");
	check(priv.epon_mcgid_used[1] == 0, "mcgid 1 freed");
	check(saw_write(0x4ac4, 0xc0000001U) && ne_rd(&priv, 0x4acc) == 0,
	      "mcgid cleared");
	check(saw_write(L2FE_FDB_ACCESS, 0x80000085U), "fdb mc delete");
	check(ca_saturn_eth_epon_mcast_del(&ndev, mac, 0x0f9c) == -ENOENT,
	      "second delete returns ENOENT");
}

static void test_group_validation_and_shared_target(void)
{
	const u8 mac1[6] = { 0x01, 0x00, 0x5e, 0x01, 0x02, 0x03 };
	const u8 mac2[6] = { 0x01, 0x00, 0x5e, 0x01, 0x02, 0x04 };
	const u8 ucast[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
	struct ca_saturn_priv priv = { 0 };
	struct net_device ndev = { .priv = &priv };

	priv.hw_inited = true;
	priv.epon_mcgid_used[0] = 1;
	reset_mock();

	check(ca_saturn_eth_epon_mcast_add(&ndev, ucast, 1, BIT_ULL(6)) ==
	      -EINVAL, "reject unicast mac");
	check(ca_saturn_eth_epon_mcast_add(&ndev, mac1, 0x1000, BIT_ULL(6)) ==
	      -EINVAL, "reject vid > 4095");
	check(ca_saturn_eth_epon_mcast_add(&ndev, mac1, 1, 0) == -EINVAL,
	      "reject empty port mask");

	check(ca_saturn_eth_epon_mcast_add(&ndev, mac1, 1, BIT_ULL(6)) == 0,
	      "group 1 add");
	check(ca_saturn_eth_epon_mcast_add(&ndev, mac2, 1, BIT_ULL(6)) == 0,
	      "group 2 add shares LAN arb");
	check(priv.epon_arb_mc[4].valid && priv.epon_arb_mc[4].refs == 2,
	      "shared arb refcount 2");
	check(priv.epon_mcast[0].mcgid == 1 &&
	      priv.epon_mcast[1].mcgid == 2, "distinct mcgids");
	check(ne_rd(&priv, 0x4acc) == BIT(4), "same bitmap bit 4");

	check(ca_saturn_eth_epon_mcast_del(&ndev, mac1, 1) == 0,
	      "group 1 delete");
	check(priv.epon_arb_mc[4].valid && priv.epon_arb_mc[4].refs == 1,
	      "shared arb still referenced");
	check(ca_saturn_eth_epon_mcast_del(&ndev, mac2, 1) == 0,
	      "group 2 delete");
	check(!priv.epon_arb_mc[4].valid, "shared arb freed at zero refs");
}

int main(void)
{
	test_fdb_words();
	test_mcgid_and_arb_hw();
	test_fdb_hw();
	test_group_add_update_delete();
	test_group_validation_and_shared_target();
	printf("Saturn L2 multicast hardware tests passed\n");
	return 0;
}
