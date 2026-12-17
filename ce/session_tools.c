#include "session_tools.h"

typedef struct {
	unsigned short name[SNIPPET_NAME], value[SNIPPET_LIMIT];
} Substitution;

int snippet_expand(const unsigned short *pattern, unsigned short *out, int capacity,
                   SnippetValue lookup, void *context)
{
	Substitution values[4];
	const unsigned short *end, *value;
	int used = 0, size, column, count = 0, index;

	while (*pattern) {
		if (pattern[0] != '{' || pattern[1] != '{') {
			if (used + 1 >= capacity)
				return -1;
			out[used++] = *pattern++;
			continue;
		}
		pattern += 2;
		for (end = pattern; *end && !(end[0] == '}' && end[1] == '}'); ++end)
			;
		size = (int)(end - pattern);
		if (!size || size >= SNIPPET_NAME || !*end)
			return -1;
		for (index = 0; index < count; ++index) {
			for (column = 0; column < size && values[index].name[column] == pattern[column]; ++column)
				;
			if (column == size && !values[index].name[size])
				break;
		}
		if (index == count) {
			if (count == sizeof values / sizeof *values)
				return -1;
			for (column = 0; column < size; ++column) {
				if (pattern[column] < ' ' || pattern[column] == '{' || pattern[column] == '}')
					return -1;
				values[index].name[column] = pattern[column];
			}
			values[index].name[size] = 0;
			values[index].value[0] = 0;
			values[index].value[SNIPPET_LIMIT - 1] = 0;
			if (!lookup(context, values[index].name, values[index].value, SNIPPET_LIMIT))
				return 0;
			++count;
		}
		for (value = values[index].value; *value; ++value) {
			if (used + 1 >= capacity)
				return -1;
			out[used++] = *value;
		}
		pattern = end + 2;
	}
	if (!capacity)
		return -1;
	out[used] = 0;
	return used;
}

static unsigned short folded(unsigned short value)
{
	return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
}

int session_find(const Terminal *terminal, const unsigned short *query, int before,
                 int *row, int *column)
{
	const TermCell *line;
	int length = 0, index, col, scan;
	int history = terminal->alt ? 0 : terminal->history_count;

	while (query[length] && length < terminal->cols)
		++length;
	if (!length || query[length])
		return 0;
	for (index = terminal->rows - 1; index >= -history; --index) {
		line = index < 0 ? term_line(terminal, 0, -index) : term_line(terminal, index, 0);
		for (col = terminal->cols - length; col >= 0; --col) {
			if ((index + history) * terminal->cols + col >= before)
				continue;
			for (scan = 0; scan < length && folded(line[col + scan].glyph) == folded(query[scan]); ++scan)
				;
			if (scan == length) {
				*row = index;
				*column = col;
				return length;
			}
		}
	}
	return 0;
}
