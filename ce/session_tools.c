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

int session_utf8(unsigned short *high, unsigned short unit, unsigned char *bytes)
{
	unsigned long value;
	int count = 0;

	if (*high && unit >= 0xdc00 && unit <= 0xdfff) {
		value = 0x10000UL + ((unsigned long)(*high - 0xd800) << 10) + (unit - 0xdc00);
		*high = 0;
		bytes[0] = (unsigned char)(0xf0 | (value >> 18));
		bytes[1] = (unsigned char)(0x80 | ((value >> 12) & 0x3f));
		bytes[2] = (unsigned char)(0x80 | ((value >> 6) & 0x3f));
		bytes[3] = (unsigned char)(0x80 | (value & 0x3f));
		return 4;
	}
	if (*high) {
		*high = 0;
		count = term_utf8(0xfffd, bytes);
	}
	if (unit >= 0xd800 && unit <= 0xdbff)
		*high = unit;
	else if (unit)
		count += term_utf8(unit, bytes + count);
	return count;
}

static int paste_add(unsigned char *out, int used, const unsigned char *bytes, int count)
{
	int index;

	for (index = 0; out && index < count; ++index)
		out[used + index] = bytes[index];
	return used + count;
}

int paste_encode(const unsigned short *text, int length, const unsigned char *eol,
                 int eol_length, int bracketed, unsigned char *out, int *multiline)
{
	static const unsigned char start[] = "\033[200~", end[] = "\033[201~";
	unsigned char bytes[6];
	unsigned short unit, high = 0;
	int index, used = 0, empty;

	*multiline = 0;
	if (bracketed)
		used = paste_add(out, used, start, 6);
	empty = used;
	for (index = 0; index < length; ++index) {
		unit = text[index];
		if (unit == '\r' || unit == '\n') {
			used = paste_add(out, used, bytes, session_utf8(&high, 0, bytes));
			used = paste_add(out, used, eol, eol_length);
			*multiline = 1;
			if (unit == '\r' && index + 1 < length && text[index + 1] == '\n')
				++index;
		} else if ((unit >= 32 || unit == '\t') && (unit < 127 || unit > 159)) {
			/* Dropping ESC and C1 controls also removes an embedded end marker. */
			used = paste_add(out, used, bytes, session_utf8(&high, unit, bytes));
		}
	}
	used = paste_add(out, used, bytes, session_utf8(&high, 0, bytes));
	if (used == empty)
		return 0;
	if (bracketed)
		used = paste_add(out, used, end, 6);
	return used;
}

int paste_chunk(const unsigned char *bytes, int length, int limit)
{
	int size = limit, index;

	if (length <= limit)
		return length;
	/* Keep UTF-8 sequences, CR LF and the paste markers whole. */
	while (size > 1 && (bytes[size] & 0xc0) == 0x80)
		--size;
	if (size > 1 && bytes[size - 1] == '\r' && bytes[size] == '\n')
		--size;
	for (index = size - 1; index > 0 && index > size - 6; --index)
		if (bytes[index] == 27) {
			size = index;
			break;
		}
	return size;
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
