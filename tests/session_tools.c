#include <assert.h>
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

int main(void)
{
	static const unsigned short source[] = {'a','{','{','x','}','}','{','{','x','}','}',0};
	static const unsigned short query[] = {'a','L','p','H','a',0};
	static const unsigned char data[] = "Alpha\r\nBeta\r\nAlpha\r\nLast";
	static Terminal terminal;
	unsigned short output[32];
	int calls = 0, row, col, before;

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
