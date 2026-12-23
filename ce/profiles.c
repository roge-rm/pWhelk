#include "profiles.h"

#define PROFILE_VERSION 1

static unsigned short checksum(const Profiles *data)
{
	const unsigned char *bytes = (const unsigned char *)data;
	unsigned long hash = 2166136261UL;
	unsigned i;

	for (i = 0; i < (unsigned)((const unsigned char *)&data->checksum - bytes); ++i)
		hash = (hash ^ bytes[i]) * 16777619UL & 0xffffffffUL;
	return (unsigned short)((hash >> 16) ^ hash);
}

unsigned long profile_baud(unsigned short port)
{
	return port == PORT_115200 ? 115200UL : port;
}

unsigned short profile_baud_port(unsigned long baud)
{
	if (baud == 115200UL)
		return PORT_115200;
	return baud == PORT_115200 || baud > 65535UL ? 0 : (unsigned short)baud;
}

void profiles_defaults(Profiles *data)
{
	unsigned char *bytes = (unsigned char *)data;
	unsigned i;

	for (i = 0; i < sizeof *data; ++i)
		bytes[i] = 0;
	data->version = PROFILE_VERSION;
	profiles_seal(data);
}

void profiles_seal(Profiles *data)
{
	data->checksum = checksum(data);
}

int profiles_valid(const Profiles *data)
{
	unsigned i, recent;
	unsigned long seen = 0;
	const Profile *item;

	if (data->version != PROFILE_VERSION || data->count > PROFILE_LIMIT ||
	    data->view > VIEW_RECENT || data->checksum != checksum(data))
		return 0;
	for (i = 0; i < data->count; ++i) {
		item = &data->items[i];
		if (!item->name[0] || !item->host[0] || item->name[PROFILE_NAME - 1] ||
		    item->host[PROFILE_HOST - 1] || item->group[PROFILE_GROUP - 1] ||
		    item->user[PROFILE_USER - 1] || item->dial[PROFILE_DIAL - 1] ||
		    item->protocol > PROTO_SERIAL || !item->port || item->line_ending > LINE_LF)
			return 0;
	}
	for (i = 0; i < PROFILE_LIMIT; ++i) {
		recent = data->recent[i];
		if (!recent) {
			for (; i < PROFILE_LIMIT; ++i)
				if (data->recent[i])
					return 0;
			break;
		}
		if (recent > data->count || (seen & 1UL << (recent - 1)))
			return 0;
		seen |= 1UL << (recent - 1);
	}
	return 1;
}

int profiles_choose(const Profiles *first, const Profiles *second)
{
	unsigned short delta;

	if (!profiles_valid(first))
		return profiles_valid(second) ? 1 : -1;
	if (!profiles_valid(second))
		return 0;
	delta = (unsigned short)(second->generation - first->generation);
	return delta && delta < 32768;
}

int profiles_slots(const Profiles slots[2], const int found[2], int bad[2])
{
	int i, good[2];

	for (i = 0; i < 2; ++i) {
		good[i] = found[i] > 0 && profiles_valid(&slots[i]);
		bad[i] = found[i] && !good[i];
	}
	if (good[0] && good[1])
		return profiles_choose(&slots[0], &slots[1]);
	return good[0] ? 0 : good[1] ? 1 : -1;
}

void profiles_recent(Profiles *data, unsigned index)
{
	unsigned i = 0;
	unsigned entry = index + 1;

	while (i + 1 < PROFILE_LIMIT && data->recent[i] && data->recent[i] != entry)
		++i;
	for (; i; --i)
		data->recent[i] = data->recent[i - 1];
	data->recent[0] = (unsigned short)entry;
}

void profiles_delete(Profiles *data, unsigned index)
{
	unsigned i, used = 0, entry;

	for (i = index; i + 1 < data->count; ++i)
		data->items[i] = data->items[i + 1];
	--data->count;
	for (i = 0; i < PROFILE_LIMIT && data->recent[i]; ++i) {
		entry = data->recent[i];
		if (entry != index + 1)
			data->recent[used++] = (unsigned short)(entry - (entry > index + 1));
	}
	while (used < PROFILE_LIMIT)
		data->recent[used++] = 0;
}


void profiles_move(Profiles *data, unsigned index, unsigned other)
{
	Profile item = data->items[index];
	unsigned i;

	data->items[index] = data->items[other];
	data->items[other] = item;
	for (i = 0; i < PROFILE_LIMIT && data->recent[i]; ++i) {
		if (data->recent[i] == index + 1)
			data->recent[i] = (unsigned short)(other + 1);
		else if (data->recent[i] == other + 1)
			data->recent[i] = (unsigned short)(index + 1);
	}
}
