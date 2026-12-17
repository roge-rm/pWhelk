#ifndef PWHELK_SESSION_TOOLS_H
#define PWHELK_SESSION_TOOLS_H
#include "terminal.h"

#define SNIPPET_LIMIT 320
#define SNIPPET_NAME 32
typedef int (*SnippetValue)(void *, const unsigned short *, unsigned short *, int);
int snippet_expand(const unsigned short *pattern, unsigned short *out, int capacity,
                   SnippetValue lookup, void *context);
int session_find(const Terminal *terminal, const unsigned short *query, int before,
                 int *row, int *column);
#endif
