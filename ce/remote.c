#ifdef PW_MOBILE
#include <windows.h>
#include <string.h>
#include "remote.h"

/* Connection Manager declarations from pMail. eVC 3 lacks cellcore.h. */
typedef struct {
	DWORD cbSize;
	DWORD dwParams;
	DWORD dwFlags;
	DWORD dwPriority;
	BOOL bExclusive;
	BOOL bDisabled;
	GUID guidDestNet;
	HWND hWnd;
	UINT uMsg;
	LPARAM lParam;
	ULONG ulMaxCost;
	ULONG ulMinRcvBw;
	ULONG ulMaxConnLatency;
} CM_INFO;

#define CM_PARAM_GUIDDESTNET    0x1
#define CM_PRIORITY_USER        0x08000
#define CM_STATUS_CONNECTED     0x10

/* IID_DestNetInternet */
static const GUID cm_internet = { 0x436ef144, 0xb4fb, 0x4863,
	{ 0xa0, 0x41, 0x8f, 0x90, 0x5a, 0x62, 0xc5, 0x72 } };

static HRESULT (*cm_establish)(CM_INFO *info, HANDLE *conn);
static HRESULT (*cm_status_fn)(HANDLE conn, DWORD *status);
static HRESULT (*cm_release)(HANDLE conn, LONG cache);
static HANDLE cm_conn;
static int cm_tried;

static int
cm_load(void)
{
	HMODULE m;

	if (!cm_tried) {
		cm_tried = 1;
		m = LoadLibraryW(L"cellcore.dll");
		if (m != NULL) {
			cm_establish = (HRESULT (*)(CM_INFO *, HANDLE *))
				GetProcAddressW(m, L"ConnMgrEstablishConnection");
			cm_status_fn = (HRESULT (*)(HANDLE, DWORD *))GetProcAddressW(m, L"ConnMgrConnectionStatus");
			cm_release = (HRESULT (*)(HANDLE, LONG))GetProcAddressW(m, L"ConnMgrReleaseConnection");
			if (cm_establish == NULL || cm_status_fn == NULL || cm_release == NULL) {
				cm_establish = NULL;
			}
		}
	}
	return cm_establish != NULL;
}

static DWORD
cm_status(void)
{
	DWORD st;

	st = 0;
	if (cm_conn == NULL || cm_status_fn(cm_conn, &st) != S_OK) {
		return 0;
	}
	return st;
}

/* Waiting states are 0x40-0x42 and 0x80 up; 0x20-0x3f and 0x43-0x7f are failures. */
static int
cm_failed(DWORD st)
{
	return (st >= 0x20 && st < 0x40) || (st >= 0x43 && st < 0x80);
}

static void
cm_close(void)
{
	if (cm_conn != NULL) {
		cm_release(cm_conn, 0);
		cm_conn = NULL;
	}
}


static unsigned clients;

int remote_acquire(HWND window, LPCWSTR entry, DWORD *error)
{
	CM_INFO ci;
	*error = 0;
	if (!clients && cm_load()) {
		memset(&ci, 0, sizeof ci);
		ci.cbSize = sizeof ci;
		ci.dwParams = CM_PARAM_GUIDDESTNET;
		ci.dwPriority = CM_PRIORITY_USER;
		ci.guidDestNet = cm_internet;
		if (cm_establish(&ci, &cm_conn) != S_OK)
			cm_conn = NULL;
	}
	++clients;
	return REMOTE_DIALLING;
}

int remote_check(DWORD *error)
{
	DWORD state = cm_status();
	*error = 0;
	/* A LAN may work even if the Internet destination is unavailable. */
	if (!state || cm_failed(state))
		cm_close();
	return !cm_conn || state == CM_STATUS_CONNECTED ? REMOTE_UP : REMOTE_DIALLING;
}

void remote_release(void)
{
	if (clients && !--clients)
		cm_close();
}
#else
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
	if (owned) {
#ifdef _ARM_
		/* The Jornada can hang in RasHangUp while TCP finishes closing the last sockets. */
		Sleep(500);
#endif
		stop_owned();
	}
	connection = NULL;
	owned = FALSE;
}
#endif
