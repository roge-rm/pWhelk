#include <windows.h>
#include "route.h"
#include "ssh/dialog.h"
#include "vault.h"

extern int mbedtls_sha256(const unsigned char *, unsigned int, unsigned char *, int);
extern void *memset(void *, int, unsigned int);

static BOOL make_name(const Profile *profile, WCHAR *name, int slot)
{
	static const WCHAR prefix[] = L"\\pWhelk\\route-";
	static const WCHAR digit[] = L"0123456789abcdef";
	unsigned char key[2 * (PROFILE_NAME + PROFILE_HOST + PROFILE_USER) + 2], hash[32];
	const ProfileChar *texts[3];
	unsigned used = 0, i;
	const ProfileChar *p;

	texts[0] = profile->name;
	texts[1] = profile->host;
	texts[2] = profile->user;
	for (i = 0; i < 3; ++i) {
		for (p = texts[i]; *p; ++p) {
			key[used++] = (unsigned char)*p;
			key[used++] = (unsigned char)(*p >> 8);
		}
		key[used++] = 0;
		key[used++] = 0;
	}
	key[used++] = profile->port >> 8;
	key[used++] = (unsigned char)profile->port;
	if (mbedtls_sha256(key, used, hash, 0))
		return FALSE;
	for (i = 0; prefix[i]; ++i)
		name[i] = prefix[i];
	for (used = 0; used < sizeof hash; ++used) {
		name[i++] = digit[hash[used] >> 4];
		name[i++] = digit[hash[used] & 15];
	}
	name[i++] = '.';
	name[i++] = slot ? 'b' : 'a';
	name[i] = 0;
	return TRUE;
}

typedef struct {
	Route route;
	unsigned short generation;
	unsigned short checksum;
} RouteRecord;

static unsigned short checksum(const RouteRecord *record)
{
	const unsigned char *bytes = (const unsigned char *)record;
	unsigned short value = 0;
	unsigned int i;

	for (i = 0; i < sizeof *record - sizeof record->checksum; ++i)
		value = (unsigned short)((value << 5) | (value >> 11)) ^ bytes[i];
	return value;
}

static BOOL valid(RouteRecord *record)
{
	Route *route = &record->route;

	return route->version == 1 && route->kind <= ROUTE_JUMP && !route->host[PROFILE_HOST - 1] &&
	       !route->user[PROFILE_USER - 1] && (!route->kind || (route->port && route->host[0])) &&
	       record->checksum == checksum(record);
}

/* Marks the slots that exist but can't be used. Returns -2 if that leaves none. */
static int read_slots(const Profile *profile, RouteRecord *record, BOOL bad[2])
{
	RouteRecord data;
	WCHAR path[88];
	DWORD bytes;
	int slot, chosen = -1;
	unsigned short delta;

	bad[0] = bad[1] = FALSE;
	for (slot = 0; slot < 2; ++slot) {
		if (!make_name(profile, path, slot))
			return -2;
		if (!vault_read(path, &data, sizeof data, &bytes)) {
			DWORD error = GetLastError();
			if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
				bad[slot] = TRUE;
			continue;
		}
		bad[slot] = bytes != sizeof data || !valid(&data);
		if (!bad[slot]) {
			delta = (unsigned short)(data.generation - (chosen < 0 ? 0 : record->generation));
			if (chosen < 0 || (delta && delta < 32768)) {
				*record = data;
				chosen = slot;
			}
		}
	}
	return chosen < 0 && (bad[0] || bad[1]) ? -2 : chosen;
}

int route_load(const Profile *profile, Route *route)
{
	RouteRecord record;
	BOOL bad[2];
	int slot;

	memset(route, 0, sizeof *route);
	route->version = 1;
	if (profile->protocol != PROTO_SSH)
		return 0;
	slot = read_slots(profile, &record, bad);
	if (slot < 0)
		return slot == -2 ? -1 : 0;
	*route = record.route;
	return 1;
}

BOOL route_save(const Profile *profile, const Route *route)
{
	RouteRecord record;
	WCHAR path[88], other[88];
	BOOL bad[2];
	int active = read_slots(profile, &record, bad);
	int slot = active == 0;

	record.route = *route;
	record.generation = active < 0 ? 1 : record.generation + 1;
	record.checksum = checksum(&record);
	if (!make_name(profile, path, slot) || !make_name(profile, other, !slot))
		return FALSE;
	/* Keep a copy of anything unreadable, or change nothing. */
	if ((bad[slot] && !vault_set_aside(path)) || (bad[!slot] && !vault_set_aside(other)) ||
	    !vault_write(path, &record, sizeof record, CREATE_ALWAYS))
		return FALSE;
	if (bad[!slot])
		vault_delete(other);
	return TRUE;
}

void route_edit(HWND window, const Profile *profile)
{
	Route route;
	WCHAR mode[2], port[6], *p;
	unsigned long value = 0;

	if (!profile || profile->protocol != PROTO_SSH) {
		MessageBoxW(window, L"Select a saved SSH connection.", L"SSH Route", MB_OK);
		return;
	}
	if (route_load(profile, &route) < 0)
		MessageBoxW(window, L"The saved route could not be read. It is copied aside before a new one is saved.",
			L"SSH Route", MB_OK | MB_ICONEXCLAMATION);
	mode[0] = '0' + route.kind;
	mode[1] = 0;
	if (!ssh_prompt(window, L"SSH Route", L"0 Direct, 1 SOCKS5, 2 HTTP CONNECT, 3 SSH jump",
	    FALSE, mode, 2))
		return;
	if (mode[0] < '0' || mode[0] > '3')
		return;
	if (route.kind != mode[0] - '0') {
		memset(&route, 0, sizeof route);
		route.version = 1;
	}
	route.kind = mode[0] - '0';
	if (route.kind) {
		if (!route.port)
			route.port = route.kind == ROUTE_JUMP ? 22 : route.kind == ROUTE_SOCKS ? 1080 : 8080;
		wsprintfW(port, L"%u", route.port);
		if (!ssh_prompt(window, L"SSH Route", route.kind == ROUTE_JUMP ? L"Jump host" : L"Proxy host",
		    FALSE, route.host, PROFILE_HOST) || !route.host[0] ||
		    !ssh_prompt(window, L"SSH Route", L"Port", FALSE, port, 6))
			return;
		for (p = port; *p >= '0' && *p <= '9'; ++p)
			value = value * 10 + *p - '0';
		if (*p || !value || value > 65535) {
			MessageBoxW(window, L"Use a port from 1 to 65535.", L"SSH Route", MB_OK);
			return;
		}
		route.port = (unsigned short)value;
		if (route.kind == ROUTE_JUMP &&
		    !ssh_prompt(window, L"SSH Route", L"Jump username", FALSE, route.user, PROFILE_USER))
			return;
	}
	if (!route_save(profile, &route))
		MessageBoxW(window, L"Could not save the route.", L"SSH Route", MB_OK);
}
