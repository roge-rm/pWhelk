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
	return 0;
}
