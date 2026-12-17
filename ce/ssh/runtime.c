#include <windows.h>
#include <winsock.h>
#include <stdio.h>
#include <stdlib.h>

extern int ssh_ce_seeded;
extern void *calloc(size_t count, size_t size);
extern void free(void *pointer);
extern int libssh2_init(int flags);
extern void libssh2_exit(void);
extern int mbedtls_platform_set_calloc_free(void *(*allocate)(size_t, size_t), void (*release)(void *));
static unsigned char seed[64];
static size_t seed_offset, seed_size;
static DWORD clock_start;
static BOOL runtime_ready, seed_exhausted;

void *SecureZeroMemory(void *data, size_t size);
void *ssh_ce_realloc(void *ptr, size_t size);
int ssh_ce_entropy(void *context, unsigned char *output, size_t size);

LPCWSTR ssh_seed_failure(void)
{
	return seed_exhausted ? L"SSH seed exhausted. Restart pWhelk with a fresh seed." : NULL;
}

BOOL ssh_runtime_start(LPCWSTR *status)
{
	static const WCHAR path[] = L"\\pWhelk\\ssh-seed.bin";
	unsigned char input[65];
	HANDLE file;
	DWORD read;
	int index;

	if (seed_exhausted) {
		*status = ssh_seed_failure();
		return FALSE;
	}
	if (runtime_ready)
		return TRUE;
	if (!CreateDirectoryW(L"\\pWhelk", NULL) && GetLastError() != ERROR_ALREADY_EXISTS) {
		*status = L"Could not open the pWhelk data folder";
		return FALSE;
	}
	file = CreateFileW(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
	if (file == INVALID_HANDLE_VALUE) {
		*status = L"Copy a fresh ssh-seed.bin to \\pWhelk";
		return FALSE;
	}
	if (!ReadFile(file, input, sizeof input, &read, NULL) || read != sizeof seed) {
		CloseHandle(file);
		SecureZeroMemory(input, sizeof input);
		*status = L"SSH seed must be 64 random bytes";
		return FALSE;
	}
	CloseHandle(file);
	if (!DeleteFileW(path)) {
		SecureZeroMemory(input, sizeof input);
		*status = L"Could not consume the SSH seed";
		return FALSE;
	}
	for (index = 0; index < sizeof seed; ++index)
		seed[index] = input[index];
	seed_offset = 0;
	seed_size = sizeof seed;
	SecureZeroMemory(input, sizeof input);
	clock_start = GetTickCount();
	if (!mbedtls_platform_set_calloc_free(calloc, free) && !libssh2_init(0)) {
		if (ssh_ce_seeded)
			runtime_ready = TRUE;
		else
			libssh2_exit();
	}
	SecureZeroMemory(seed, sizeof seed);
	seed_size = 0;
	if (!runtime_ready)
		*status = L"Could not initialise SSH randomness";
	return runtime_ready;
}

void ssh_shutdown(void)
{
	if (runtime_ready) {
		libssh2_exit();
		runtime_ready = FALSE;
	}
	seed_exhausted = FALSE;
}

int ssh_ce_seeded;

int ssh_ce_entropy(void *context, unsigned char *output, size_t size)
{
	(void)context;
	if (seed_offset > seed_size || size > seed_size - seed_offset) {
		if (runtime_ready)
			seed_exhausted = TRUE;
		return -1;
	}
	while (size--) {
		*output++ = seed[seed_offset];
		((volatile unsigned char *)seed)[seed_offset++] = 0;
	}
	return 0;
}

long ssh_ce_time(long *now)
{
	long elapsed = (GetTickCount() - clock_start) / 1000;
	if (now)
		*now = elapsed;
	return elapsed;
}

int gettimeofday(struct timeval *time, void *zone)
{
	DWORD elapsed = GetTickCount() - clock_start;
	(void)zone;
	if (time) {
		time->tv_sec = elapsed / 1000;
		time->tv_usec = (elapsed % 1000) * 1000;
	}
	return 0;
}

void *ssh_ce_realloc(void *pointer, size_t size)
{
	unsigned int old_size, index;
	unsigned char *new_pointer, *old_pointer = pointer;

	if (!size) {
		if (pointer)
			SecureZeroMemory(pointer, LocalSize(pointer));
		free(pointer);
		return NULL;
	}
	new_pointer = calloc(1, size);
	if (new_pointer && pointer) {
		old_size = LocalSize(pointer);
		for (index = 0; index < old_size && index < size; ++index)
			new_pointer[index] = old_pointer[index];
		SecureZeroMemory(pointer, old_size);
		free(pointer);
	}
	return new_pointer;
}

void *pm_mbedtls_no_calloc(size_t count, size_t size)
{
	(void)count;
	(void)size;
	return NULL;
}

void pm_mbedtls_no_free(void *pointer)
{
	(void)pointer;
}

void ssh_ce_error_trace(int code, const char *error)
{
	(void)code;
	(void)error;
}
