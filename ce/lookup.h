#ifndef PWHELK_LOOKUP_H
#define PWHELK_LOOKUP_H

#include <windows.h>
#include "profiles.h"

#define LOOKUP_ADDRESS_LIMIT 8

typedef struct Lookup Lookup;

Lookup *lookup_start(const ProfileChar *host, int *error);
int lookup_poll(Lookup *lookup, unsigned long *addresses, int *error);
void lookup_cancel(Lookup *lookup);

#endif
