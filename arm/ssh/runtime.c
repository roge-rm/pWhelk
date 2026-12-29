#include "api.h"
#include <stdlib.h>
#include <string.h>
#include <winsock2.h>


/* ce/runtime/libc.c calls these for malloc, calloc and free. Keep the
 * allocation size for realloc and leave the payload aligned to 8 bytes. */
void *LocalAlloc(unsigned flags, unsigned bytes)
{
	unsigned *p;
	if (bytes > 0xffffffffU - 8) return NULL;
	p = pw_alloc(bytes + 8);
	if (!p) return NULL;
	*p = bytes;
	if (flags & 0x40) memset(p + 2, 0, bytes);
	return p + 2;
}

void *LocalFree(void *ptr)
{
	if (ptr) {
		unsigned *p = (unsigned *)ptr - 2;
		SecureZeroMemory(ptr, *p);
		pw_free(p);
	}
	return NULL;
}

void *ssh_ce_realloc(void *ptr, size_t size)
{
	void *next = size ? malloc(size) : NULL;
	if (size && !next) return NULL;
	if (ptr && next) {
		unsigned old = ((unsigned *)ptr)[-2];
		memcpy(next, ptr, old < size ? old : size);
	}
	free(ptr);
	return next;
}

void *pm_mbedtls_no_calloc(size_t n, size_t size) { return NULL; }
void pm_mbedtls_no_free(void *p) {}
void ssh_ce_error_trace(int code, const char *message) {}

long ssh_ce_time(long *out)
{
	long now = pw_time();
	if (out) *out = now;
	return now;
}

int gettimeofday(struct timeval *tv, void *zone)
{
	tv->tv_sec = pw_time();
	tv->tv_usec = 0;
	return 0;
}

/* The socket belongs to the Palm event loop. All calls are nonblocking. */
int pw_closing;
static unsigned long last_error;

static int io_result(int n)
{
	if (n > 0) return n;
	last_error = n ? WSAENOTSOCK : WSAEWOULDBLOCK;
	return -1;
}

int recv(SOCKET sock, void *buf, int len, int flags)
{
	return io_result(pw_closing ? -1 : pw_recv(buf, len));
}

int send(SOCKET sock, const void *buf, int len, int flags)
{
	return io_result(pw_closing ? -1 : pw_send(buf, len));
}

unsigned long GetLastError(void) { return last_error; }

int getsockopt(SOCKET sock, int level, int option, char *value, int *size)
{
	if (option != SO_ERROR || *size != sizeof(int)) return -1;
	memset(value, 0, *size);
	return 0;
}

int ioctlsocket(SOCKET sock, long cmd, unsigned long *value)
{
	return cmd == FIONBIO && *value ? 0 : -1;
}

int select(int n, fd_set *r, fd_set *w, fd_set *e, const struct timeval *timeout)
{
	return -1;
}
