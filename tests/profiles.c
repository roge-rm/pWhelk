#include <assert.h>
#include <stdio.h>
#include "profiles.h"

static Profiles original, current, loaded;

static void test_round_trip(void)
{
	FILE *file = tmpfile();

	assert(file);
	assert(fwrite(&current, sizeof current, 1, file) == 1);
	rewind(file);
	assert(fread(&loaded, sizeof loaded, 1, file) == 1);
	fclose(file);
	assert(profiles_valid(&loaded));
	assert(loaded.count == 2 && loaded.items[1].name[0] == 'B');
	assert(loaded.items[1].host[0] == 'h' && loaded.items[1].port == 22);
	assert(loaded.items[1].user[0] == 'u' && loaded.items[1].dial[0] == 'd');
	assert(loaded.items[1].group[0] == 'g' && loaded.recent[0] == 2);
	assert(loaded.view == VIEW_RECENT);
}

static void test_baud(void)
{
	assert(profile_baud_port(115200UL) == PORT_115200 && profile_baud(PORT_115200) == 115200UL);
	assert(profile_baud_port(9600) == 9600 && profile_baud(9600) == 9600);
	assert(profile_baud_port(57600UL) == 57600U && profile_baud(57600U) == 57600UL);
	assert(profile_baud(11520) == 11520);
	assert(!profile_baud_port(0) && !profile_baud_port(PORT_115200));
	assert(!profile_baud_port(65536UL) && !profile_baud_port(230400UL));
}

static Profiles slots[2];

static void test_slots(const Profiles *good)
{
	int found[2], bad[2];

	found[0] = found[1] = 0;
	assert(profiles_slots(slots, found, bad) == -1 && !bad[0] && !bad[1]);
	found[0] = found[1] = -1;
	assert(profiles_slots(slots, found, bad) == -1 && bad[0] && bad[1]);
	slots[0] = *good;
	found[0] = 1;
	found[1] = 0;
	assert(profiles_slots(slots, found, bad) == 0 && !bad[0] && !bad[1]);
	found[1] = -1;
	assert(profiles_slots(slots, found, bad) == 0 && !bad[0] && bad[1]);
	slots[1] = *good;
	++slots[1].generation;
	profiles_seal(&slots[1]);
	found[1] = 1;
	assert(profiles_slots(slots, found, bad) == 1 && !bad[0] && !bad[1]);
	/* A record that fails its check is bad even beside an empty slot. */
	++slots[1].checksum;
	found[0] = 0;
	assert(profiles_slots(slots, found, bad) == -1 && !bad[0] && bad[1]);
}

int main(void)
{
	profiles_defaults(&original);
	assert(profiles_valid(&original));
	current = original;
	current.generation = 1;
	current.count = 2;
	current.view = VIEW_RECENT;
	current.items[0].name[0] = 'A';
	current.items[0].host[0] = '1';
	current.items[0].port = 23;
	current.items[1].name[0] = 'B';
	current.items[1].host[0] = 'h';
	current.items[1].user[0] = 'u';
	current.items[1].group[0] = 'g';
	current.items[1].dial[0] = 'd';
	current.items[1].port = 22;
	current.items[1].protocol = PROTO_SSH;
	current.items[1].line_ending = LINE_LF;
	profiles_recent(&current, 0);
	profiles_recent(&current, 1);
	profiles_recent(&current, 1);
	profiles_seal(&current);
	assert(profiles_choose(&original, &current) == 1);
	assert(current.recent[0] == 2 && current.recent[1] == 1 && !current.recent[2]);
	test_round_trip();

	loaded.items[1].port = 21;
	assert(profiles_choose(&original, &loaded) == 0);
	loaded = current;
	loaded.recent[1] = loaded.recent[0];
	profiles_seal(&loaded);
	assert(!profiles_valid(&loaded));

	profiles_move(&current, 1, 0);
	assert(current.items[0].name[0] == 'B' && current.recent[0] == 1 && current.recent[1] == 2);
	profiles_delete(&current, 0);
	profiles_seal(&current);
	assert(current.count == 1 && current.items[0].name[0] == 'A');
	assert(current.recent[0] == 1 && !current.recent[1] && profiles_valid(&current));
	current.generation = 65535;
	profiles_seal(&current);
	assert(profiles_choose(&current, &original) == 1);
	test_slots(&original);
	test_baud();
	return 0;
}
