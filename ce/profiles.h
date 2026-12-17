#ifndef PWHELK_PROFILES_H
#define PWHELK_PROFILES_H

#define PROFILE_LIMIT 32
#define PROFILE_NAME 40
#define PROFILE_HOST 128
#define PROFILE_GROUP 32
#define PROFILE_USER 64
#define PROFILE_DIAL 64

enum { PROTO_TELNET, PROTO_RAW, PROTO_SSH, PROTO_SERIAL };
enum { LINE_CRLF, LINE_CR, LINE_LF };
enum { VIEW_ALL, VIEW_RECENT };

typedef unsigned short ProfileChar;

typedef struct Profile {
	ProfileChar name[PROFILE_NAME], host[PROFILE_HOST], group[PROFILE_GROUP];
	ProfileChar user[PROFILE_USER], dial[PROFILE_DIAL];
	unsigned short protocol, port, line_ending;
} Profile;

typedef struct Profiles {
	unsigned short version, generation, count, view;
	/* Recent indices are one-based, in most recent order. */
	unsigned short recent[PROFILE_LIMIT];
	Profile items[PROFILE_LIMIT];
	unsigned short checksum;
} Profiles;

void profiles_defaults(Profiles *data);
void profiles_seal(Profiles *data);
int profiles_valid(const Profiles *data);
int profiles_choose(const Profiles *first, const Profiles *second);
void profiles_recent(Profiles *data, unsigned index);
void profiles_move(Profiles *data, unsigned index, unsigned other);
void profiles_delete(Profiles *data, unsigned index);

#endif
