#include <windows.h>
#include <winsock.h>
#include "lookup.h"

#define LOOKUP_LIMIT 4

struct Lookup {
	HANDLE thread;
	BOOL cancelled;
	char name[PROFILE_HOST];
	unsigned long addresses[LOOKUP_ADDRESS_LIMIT];
	int count, error;
};

static Lookup requests[LOOKUP_LIMIT];
static CRITICAL_SECTION resolver_lock;
static BOOL initialized;

static DWORD WINAPI lookup_thread(void *parameter)
{
	Lookup *request = parameter;
	struct hostent *answer;
	char **address;
	unsigned char *dest;
	int index;

	/* Winsock owns the hostent. Copy addresses before another lookup. */
	EnterCriticalSection(&resolver_lock);
	answer = gethostbyname(request->name);
	if (!answer || answer->h_addrtype != AF_INET || answer->h_length != 4) {
		request->error = answer ? WSAHOST_NOT_FOUND : WSAGetLastError();
	} else {
		for (address = answer->h_addr_list; *address && request->count < LOOKUP_ADDRESS_LIMIT; ++address) {
			dest = (unsigned char *)&request->addresses[request->count++];
			for (index = 0; index < 4; ++index)
				dest[index] = (unsigned char)(*address)[index];
		}
	}
	LeaveCriticalSection(&resolver_lock);
	return 0;
}

static void release_lookup(Lookup *lookup)
{
	CloseHandle(lookup->thread);
	lookup->thread = NULL;
}

Lookup *lookup_start(const ProfileChar *host, int *error)
{
	int slot, index;
	Lookup *lookup;

	if (!initialized) {
		InitializeCriticalSection(&resolver_lock);
		initialized = TRUE;
	}
	for (slot = 0; slot < LOOKUP_LIMIT; ++slot) {
		lookup = &requests[slot];
		if (lookup->thread && lookup->cancelled &&
		    WaitForSingleObject(lookup->thread, 0) == WAIT_OBJECT_0)
			release_lookup(lookup);
		if (!lookup->thread)
			break;
	}
	if (slot == LOOKUP_LIMIT) {
		*error = WSAENOBUFS;
		return NULL;
	}
	for (index = 0; index < PROFILE_HOST && host[index]; ++index) {
		if (host[index] <= ' ' || host[index] >= 127) {
			*error = WSAEINVAL;
			return NULL;
		}
		lookup->name[index] = (char)host[index];
	}
	if (!index || index == PROFILE_HOST) {
		*error = WSAEINVAL;
		return NULL;
	}
	lookup->name[index] = 0;
	lookup->count = lookup->error = 0;
	lookup->cancelled = FALSE;
	lookup->thread = CreateThread(NULL, 0, lookup_thread, lookup, 0, NULL);
	if (!lookup->thread)
		*error = GetLastError();
	return lookup->thread ? lookup : NULL;
}

int lookup_poll(Lookup *lookup, unsigned long *addresses, int *error)
{
	int index;

	if (WaitForSingleObject(lookup->thread, 0) != WAIT_OBJECT_0)
		return -1;
	for (index = 0; index < lookup->count; ++index)
		addresses[index] = lookup->addresses[index];
	*error = lookup->error;
	release_lookup(lookup);
	return lookup->count;
}

void lookup_cancel(Lookup *lookup)
{
	if (WaitForSingleObject(lookup->thread, 0) == WAIT_OBJECT_0)
		release_lookup(lookup);
	else
		lookup->cancelled = TRUE;
}
