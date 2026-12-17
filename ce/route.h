#ifndef PWHELK_ROUTE_H
#define PWHELK_ROUTE_H

#include "profiles.h"

#include "route_kinds.h"

typedef struct Route {
	unsigned short version, kind, port;
	ProfileChar host[PROFILE_HOST], user[PROFILE_USER];
} Route;

int route_load(const Profile *profile, Route *route);
BOOL route_save(const Profile *profile, const Route *route);
void route_edit(HWND window, const Profile *profile);

#endif
