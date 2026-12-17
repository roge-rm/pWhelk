#ifndef PWHELK_PROFILE_SHARE_H
#define PWHELK_PROFILE_SHARE_H
#include "profiles.h"

typedef struct {
	unsigned short magic[4], version;
	Profile profile;
} ProfileShare;

void profile_export(ProfileShare *share, const Profile *profile);
int profile_import(Profile *profile, const ProfileShare *share);
#endif
