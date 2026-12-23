#ifndef PWHELK_SESSION_TOOLS_H
#define PWHELK_SESSION_TOOLS_H
#include "terminal.h"

#define SNIPPET_LIMIT 320
#define SNIPPET_NAME 32
/* Clipboard characters accepted in one paste (32 KB of text). */
#define PASTE_LIMIT 16384
typedef int (*SnippetValue)(void *, const unsigned short *, unsigned short *, int);
int snippet_expand(const unsigned short *pattern, unsigned short *out, int capacity,
                   SnippetValue lookup, void *context);
/* Encodes one UTF-16 unit, holding a high surrogate in *high until its pair
 * arrives. A unit of 0 only flushes. Writes up to 6 bytes. */
int session_utf8(unsigned short *high, unsigned short unit, unsigned char *bytes);
/* Filters and encodes pasted text. Returns the size, or 0 if nothing is left
 * to send; out may be NULL to measure. eol is what each line end sends. */
int paste_encode(const unsigned short *text, int length, const unsigned char *eol,
                 int eol_length, int bracketed, unsigned char *out, int *multiline);
/* Size of the next piece to send, at most limit (8 or more). */
int paste_chunk(const unsigned char *bytes, int length, int limit);
int session_find(const Terminal *terminal, const unsigned short *query, int before,
                 int *row, int *column);
#endif
