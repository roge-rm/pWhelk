#ifndef PWHELK_TERMINAL_H
#define PWHELK_TERMINAL_H

#define TERM_COLS 106
#define TERM_ROWS 36
#define TERM_HISTORY 80
#define TERM_PARAMS 16
#define TERM_DEFAULT 7
#define TERM_BOLD 256
#define TERM_UNDERLINE 512
#define TERM_REVERSE 1024

typedef struct TermCell {
	unsigned short glyph;
	unsigned short style;
} TermCell;

typedef struct TermScreen {
	TermCell cell[TERM_ROWS][TERM_COLS];
	int row, col, saved_row, saved_col;
	unsigned short saved_style;
	int saved_g0, saved_g1, saved_shift;
} TermScreen;

typedef struct Terminal {
	TermScreen normal, alternate;
	TermCell history[TERM_HISTORY][TERM_COLS];
	int cols, rows, history_first, history_count;
	/* Lines ever added to history, so a scrolled view can stay put. */
	unsigned long history_added;
	int top, bottom, state, count, private_mode, intermediate;
	int alt, cursor, application, wrap, origin, insert, bracketed;
	/* Line drawing flags for G0 and G1; shift is 1 while G1 is in use. */
	int g0, g1, shift;
	int params[TERM_PARAMS];
	unsigned short style;
	unsigned long codepoint, minimum;
	int utf_left;
} Terminal;

typedef void (*TermReply)(void *context, const unsigned char *bytes, int length);

void term_reset(Terminal *term, int cols, int rows);
void term_reconnect(Terminal *term);
void term_resize(Terminal *term, int cols, int rows);
void term_feed(Terminal *term, const unsigned char *bytes, int length,
	TermReply reply, void *context);
const TermCell *term_line(const Terminal *term, int row, int scroll);

/* Windows virtual key values are used by the CE view and the host test. */
int term_key(const Terminal *term, unsigned key, unsigned char *bytes);
int term_utf8(unsigned short glyph, unsigned char *bytes);

#endif
