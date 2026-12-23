#include <assert.h>
#include <string.h>
#include "session_tools.h"

static int lookup(void *context, const unsigned short *name, unsigned short *value, int capacity)
{
	int *calls = context;

	assert(name[0] == 'x' && !name[1] && capacity >= 2);
	++*calls;
	value[0] = 'b';
	value[1] = 0;
	return 1;
}

static void test_paste(void)
{
	/* a, tab, ESC[201~ with its ESC, C1, DEL, CRLF, a pair, a lone low, LF, a lone high */
	static const unsigned short text[] = {'a', '\t', 27, '[', '2', '0', '1', '~', 0x9b, 127, '\r', '\n',
		0xd83d, 0xde00, 0xdc00, '\n', 0xd800};
	static const char expected[] = "\033[200~a\t[201~\r\360\237\230\200\357\277\275\r\357\277\275\033[201~";
	static const unsigned char eol[] = "\r";
	static const unsigned short controls[] = {27, 7, 0x80};
	static const unsigned char pieces[] = "abcdefg\303\251hijklm\r\nnopqrs\033[201~";
	unsigned char out[64], bytes[6];
	unsigned short high = 0;
	int length = sizeof text / sizeof *text, size, multiline, at, piece;

	size = paste_encode(text, length, eol, 1, 1, NULL, &multiline);
	assert(size == (int)sizeof expected - 1 && multiline);
	assert(paste_encode(text, length, eol, 1, 1, out, &multiline) == size);
	assert(!memcmp(out, expected, size));
	assert(paste_encode(text, 2, eol, 1, 0, out, &multiline) == 2 && !multiline);
	assert(!paste_encode(controls, 3, eol, 1, 1, out, &multiline));

	assert(!session_utf8(&high, 0xd83d, bytes));
	assert(session_utf8(&high, 0xde00, bytes) == 4 && !memcmp(bytes, "\360\237\230\200", 4));
	assert(!session_utf8(&high, 0xd83d, bytes));
	assert(session_utf8(&high, 'x', bytes) == 4 && !memcmp(bytes, "\357\277\275x", 4) && !high);

	size = sizeof pieces - 1;
	for (at = 0; at < size; at += piece) {
		piece = paste_chunk(pieces + at, size - at, 8);
		assert(piece > 0 && piece <= 8);
		if (at + piece < size) {
			assert((pieces[at + piece] & 0xc0) != 0x80);
			assert(pieces[at + piece - 1] != '\r');
			assert(at + piece <= size - 6);
		}
	}
}

int main(void)
{
	static const unsigned short source[] = {'a','{','{','x','}','}','{','{','x','}','}',0};
	static const unsigned short query[] = {'a','L','p','H','a',0};
	static const unsigned char data[] = "Alpha\r\nBeta\r\nAlpha\r\nLast";
	static Terminal terminal;
	unsigned short output[32];
	int calls = 0, row, col, before;

	test_paste();
	assert(snippet_expand(source, output, 32, lookup, &calls) == 3);
	assert(calls == 1 && output[0] == 'a' && output[1] == 'b' && output[2] == 'b' && !output[3]);
	assert(snippet_expand(source, output, 3, lookup, &calls) < 0);
	term_reset(&terminal, 10, 2);
	term_feed(&terminal, data, sizeof data - 1, 0, 0);
	assert(session_find(&terminal, query, 200, &row, &col) == 5 && row == 0 && col == 0);
	before = (row + terminal.history_count) * terminal.cols + col;
	assert(session_find(&terminal, query, before, &row, &col) == 5 && row == -2 && col == 0);
	return 0;
}
