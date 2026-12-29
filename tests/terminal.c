#include <assert.h>
#include <string.h>
#include "terminal.h"

static Terminal first, second;
static unsigned char replies[16];
static int reply_length;

static void reply(void *context, const unsigned char *bytes, int length)
{
	(void)context;
	assert(length <= (int)sizeof replies);
	memcpy(replies, bytes, length);
	reply_length = length;
}

static void feed(Terminal *term, const char *text)
{
	term_feed(term, (const unsigned char *)text, (int)strlen(text), reply, NULL);
}

static unsigned short glyph(Terminal *term, int row, int col)
{
	return term_line(term, row, 0)[col].glyph;
}

int main(void)
{
	unsigned char keys[8];
	int index;
	unsigned long added;

	term_reset(&first, 8, 3);
	term_reset(&second, 5, 2);
	feed(&first, "one\r\ntwo\r\nthree\r\nfour");
	assert(glyph(&first, 0, 0) == 't' && glyph(&first, 2, 0) == 'f');
	assert(first.history_count == 1 && term_line(&first, 0, 1)[0].glyph == 'o');
	assert(glyph(&second, 0, 0) == ' ');
	feed(&first, "\033[2;");
	feed(&first, "3H\033[1;4;31mX");
	assert(glyph(&first, 1, 2) == 'X');
	assert(term_line(&first, 1, 0)[2].style == (TERM_BOLD | TERM_UNDERLINE | 1));
	feed(&first, "\033[6n");
	assert(reply_length == 6 && !memcmp(replies, "\033[2;4R", 6));
	feed(&first, "\033[?1049hALT");
	assert(first.alt && glyph(&first, 0, 0) == 'A');
	feed(&first, "\033[?1049l");
	assert(!first.alt && glyph(&first, 1, 2) == 'X');
	assert(first.normal.col == 3 && first.normal.row == 1);
	feed(&first, "\033[2;3H\033[2P");
	assert(glyph(&first, 1, 2) == 'e');
	feed(&first, "\033[2;3H\033[K");
	assert(glyph(&first, 1, 2) == ' ');
	feed(&first, "\033[2J\033[H\303");
	feed(&first, "\251\360\237\230\200\033]0;ignored\033\\Z");
	assert(glyph(&first, 0, 0) == 0xe9 && glyph(&first, 0, 1) == 0xfffd);
	assert(glyph(&first, 0, 2) == 'Z');
	term_resize(&first, 2, 1);
	assert(first.cols == 2 && first.rows == 1);
	assert(first.normal.col == 1 && first.normal.row == 0);
	term_resize(&first, 10, 4);
	assert(glyph(&first, 0, 2) == ' ' && glyph(&first, 3, 0) == ' ');
	assert(term_key(&first, 0x26, keys) == 3 && !memcmp(keys, "\033[A", 3));
	feed(&first, "\033[?1h");
	assert(term_key(&first, 0x26, keys) == 3 && !memcmp(keys, "\033OA", 3));
	assert(term_key(&first, 0x70, keys) == 3 && !memcmp(keys, "\033OP", 3));
	assert(term_key(&first, 0x7b, keys) == 5 && !memcmp(keys, "\033[24~", 5));
	assert(term_utf8(0x2500, keys) == 3 && !memcmp(keys, "\342\224\200", 3));

	term_reset(&first, 4, 2);
	feed(&first, "abcde");
	assert(glyph(&first, 1, 0) == 'e');
	for (index = 0; index < TERM_HISTORY + 5; ++index)
		feed(&first, "\r\nx");
	assert(first.history_count == TERM_HISTORY);
	assert(term_line(&first, 0, TERM_HISTORY)[0].glyph == 'x');
	feed(&first, "\033[?1049h\033[?1h\303");
	term_reconnect(&first);
	assert(!first.alt && !first.application && !first.utf_left);
	assert(glyph(&first, 1, 0) == 'x' && first.history_count == TERM_HISTORY);
	feed(&first, "\033[3J");
	assert(!first.history_count);
	term_reset(&second, 4, 4);
	feed(&second, "1111\r\n2222\r\n3333\r\n4444");
	feed(&second, "\033[2;3r\033[3;1H\n");
	assert(glyph(&second, 0, 0) == '1' && glyph(&second, 1, 0) == '3');
	assert(glyph(&second, 2, 0) == ' ' && glyph(&second, 3, 0) == '4');
	assert(!second.history_count);

	/* ncurses vt100: G1 is line drawing, used only between SO and SI. */
	term_reset(&first, 8, 2);
	feed(&first, "\033(B\033)0q\016q\017q");
	assert(glyph(&first, 0, 0) == 'q' && glyph(&first, 0, 1) == 0x2500 && glyph(&first, 0, 2) == 'q');
	feed(&first, "\016\0337\017\033)B\0338q");
	assert(first.shift == 1 && first.g1 && glyph(&first, 0, 3) == 0x2500);
	feed(&first, "\033[H\033(0\017q");
	assert(glyph(&first, 0, 0) == 0x2500);
	feed(&first, "\016\0337");
	term_reconnect(&first);
	assert(!first.g0 && !first.g1 && !first.shift);
	feed(&first, "\0338");
	assert(!first.g0 && !first.g1 && !first.shift);

	/* Mode changes keep a pending wrap. */
	term_reset(&first, 4, 2);
	feed(&first, "abcd\033[?25l\033[?25h\033[4le");
	assert(glyph(&first, 0, 3) == 'd' && glyph(&first, 1, 0) == 'e');

	feed(&first, "\033[?2004h");
	assert(first.bracketed);
	feed(&first, "\033[?2004l");
	assert(!first.bracketed);
	feed(&first, "\033[?2004h");
	term_reconnect(&first);
	assert(!first.bracketed);
	feed(&first, "\033[?2004h\033c");
	assert(!first.bracketed);

	/* The count of added lines keeps going once history is full. */
	term_reset(&first, 4, 1);
	for (index = 0; index < TERM_HISTORY + 5; ++index)
		feed(&first, "\r\n");
	added = first.history_added;
	feed(&first, "\r\n\r\n");
	assert(first.history_count == TERM_HISTORY && first.history_added - added == 2);
	term_reset(&first, 5, 1);
	feed(&first, "\033[34;43mA\033[96;105mB\033[39;49mC");
	assert(term_line(&first, 0, 0)[0].style == (4 | (3 << 4)));
	assert(term_line(&first, 0, 0)[1].style == (14 | (13 << 4)));
	assert(term_line(&first, 0, 0)[2].style == TERM_DEFAULT);
	return 0;
}
