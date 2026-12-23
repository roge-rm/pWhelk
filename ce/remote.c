#include <windows.h>
#include <ras.h>
#include <raserror.h>
#include "remote.h"

#define RAS_LIST_LIMIT 8
#define RAS_HANGUP_WAIT 2000UL

static HRASCONN connection, closing;
static DWORD closing_started;
static WCHAR entry_name[RAS_MaxEntryName + 1];
static unsigned clients;
static BOOL owned;

static void zero_bytes(void *buffer, unsigned size)
{
	volatile unsigned char *bytes = buffer;

	while (size--)
		*bytes++ = 0;
}

static void stop_owned(void)
{
	DWORD error = RasHangUp(connection);

	if (error != ERROR_INVALID_HANDLE) {
		closing = connection;
		closing_started = GetTickCount();
	}
}

static DWORD borrow_entry(LPCWSTR entry)
{
	RASCONN active[RAS_LIST_LIMIT];
	RASCONNSTATUS status;
	DWORD bytes = sizeof active, count, error, index;
	BOOL other = FALSE;

	zero_bytes(active, sizeof active);
	active[0].dwSize = sizeof active[0];
	error = RasEnumConnections(active, &bytes, &count);
	if (error)
		return error;
	for (index = 0; index < count; ++index) {
		zero_bytes(&status, sizeof status);
		status.dwSize = sizeof status;
		if (RasGetConnectStatus(active[index].hrasconn, &status) ||
		    status.rasconnstate == RASCS_Disconnected)
			continue;
		if (!lstrcmpiW(entry, active[index].szEntryName)) {
			connection = active[index].hrasconn;
			return 0;
		}
		other = TRUE;
	}
	return other ? ERROR_PORT_ALREADY_OPEN : 0;
}

int remote_acquire(HWND window, LPCWSTR entry, DWORD *error)
{
	RASDIALPARAMS parameters;
	RASCONNSTATUS status;
	BOOL saved = FALSE;
	unsigned index;

	*error = 0;
	/* Sessions still holding a dropped link keep their counts on the next one. */
	if (clients && connection && remote_check(error) == REMOTE_DOWN) {
		if (owned)
			stop_owned();
		connection = NULL;
		owned = FALSE;
	}
	*error = 0;
	if (connection) {
		if (*entry && lstrcmpiW(entry_name, entry)) {
			*error = ERROR_PORT_ALREADY_OPEN;
			return REMOTE_DOWN;
		}
		++clients;
		return REMOTE_DIALLING;
	}
	if (!*entry)
		return REMOTE_IDLE;
	if (closing) {
		zero_bytes(&status, sizeof status);
		status.dwSize = sizeof status;
		/* CE can reuse a handle after hang-up. Only wait briefly on the old one. */
		if (GetTickCount() - closing_started < RAS_HANGUP_WAIT &&
		    !RasGetConnectStatus(closing, &status) && status.rasconnstate != RASCS_Disconnected)
			return REMOTE_IDLE;
		closing = NULL;
	}
	*error = borrow_entry(entry);
	if (*error)
		return REMOTE_DOWN;
	for (index = 0; index < RAS_MaxEntryName && entry[index]; ++index)
		entry_name[index] = entry[index];
	entry_name[index] = 0;
	if (!connection) {
		zero_bytes(&parameters, sizeof parameters);
		parameters.dwSize = sizeof parameters;
		for (index = 0; entry_name[index]; ++index)
			parameters.szEntryName[index] = entry_name[index];
		RasGetEntryDialParams(NULL, &parameters, &saved);
		*error = RasDial(NULL, NULL, &parameters, (DWORD)-1, window, &connection);
		zero_bytes(&parameters, sizeof parameters);
		owned = connection != NULL;
		if (*error || !connection) {
			if (owned)
				stop_owned();
			connection = NULL;
			owned = FALSE;
			return REMOTE_DOWN;
		}
	}
	++clients;
	return REMOTE_DIALLING;
}

int remote_check(DWORD *error)
{
	RASCONNSTATUS status;

	zero_bytes(&status, sizeof status);
	status.dwSize = sizeof status;
	*error = RasGetConnectStatus(connection, &status);
	if (!*error)
		*error = status.dwError;
	if (*error || status.rasconnstate == RASCS_Disconnected)
		return REMOTE_DOWN;
	return status.rasconnstate == RASCS_Connected ? REMOTE_UP : REMOTE_DIALLING;
}

void remote_release(void)
{
	if (!clients || --clients)
		return;
	if (owned)
		stop_owned();
	connection = NULL;
	owned = FALSE;
}
