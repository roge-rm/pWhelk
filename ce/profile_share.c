#include "profile_share.h"

static const unsigned short signature[] = {'P', 'W', 'H', 'K'};

static int copy_field(ProfileChar *dest, const ProfileChar *source, unsigned size)
{
	unsigned index = 0;

	while (index < size && source[index]) {
		if (source[index] < 32 || source[index] == 127)
			return 0;
		dest[index] = source[index];
		++index;
	}
	if (index == size)
		return 0;
	for (; index < size; ++index)
		dest[index] = 0;
	return 1;
}

void profile_export(ProfileShare *share, const Profile *profile)
{
	unsigned char *bytes = (unsigned char *)share;
	unsigned index;

	for (index = 0; index < sizeof *share; ++index)
		bytes[index] = 0;
	for (index = 0; index < sizeof signature / sizeof *signature; ++index)
		share->magic[index] = signature[index];
	share->version = 1;
	copy_field(share->profile.name, profile->name, PROFILE_NAME);
	copy_field(share->profile.host, profile->host, PROFILE_HOST);
	copy_field(share->profile.group, profile->group, PROFILE_GROUP);
	share->profile.protocol = profile->protocol;
	share->profile.port = profile->port;
	share->profile.line_ending = profile->line_ending;
}

int profile_import(Profile *profile, const ProfileShare *share)
{
	const Profile *source = &share->profile;
	Profile item;
	unsigned index;

	for (index = 0; index < sizeof signature / sizeof *signature; ++index)
		if (share->magic[index] != signature[index])
			return 0;
	if (share->version != 1 || source->protocol > PROTO_SERIAL || !source->port ||
	    source->line_ending > LINE_LF || !source->name[0] || !source->host[0])
		return 0;
	if (!copy_field(item.name, source->name, PROFILE_NAME) ||
	    !copy_field(item.host, source->host, PROFILE_HOST) ||
	    !copy_field(item.group, source->group, PROFILE_GROUP) ||
	    !copy_field(item.user, source->user, PROFILE_USER))
		return 0;
	for (index = 0; index < PROFILE_DIAL; ++index)
		item.dial[index] = 0;
	item.protocol = source->protocol;
	item.port = source->port;
	item.line_ending = source->line_ending;
	*profile = item;
	return 1;
}
