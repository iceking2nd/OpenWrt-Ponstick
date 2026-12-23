// SPDX-License-Identifier: GPL-2.0+
#include <stddef.h>
void *memcpy(void *dest, const void *src, size_t n)
{
	unsigned char *out = dest;
	const unsigned char *in = src;
	while (n--)
		*out++ = *in++;
	return dest;
}

void *memset(void *dest, int value, size_t n)
{
	unsigned char *out = dest;
	while (n--)
		*out++ = value;
	return dest;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const unsigned char *p = a, *q = b;
	for (size_t i = 0; i < n; i++)
		if (p[i] != q[i])
			return p[i] - q[i];
	return 0;
}

void explicit_bzero(void *buf, size_t len)
{
	volatile unsigned char *p = buf;
	while (len--)
		*p++ = 0;
}

/* Freestanding MIPS II helpers, without linking the ABI-calls libgcc. */
unsigned __bswapsi2(unsigned x)
{
	return (x >> 24) | ((x >> 8) & 0xff00) | ((x << 8) & 0xff0000) | (x << 24);
}

int __clzsi2(unsigned x)
{
	int n = 0;
	while (n < 32 && !(x & 0x80000000u)) {
		x <<= 1;
		n++;
	}
	return n;
}
