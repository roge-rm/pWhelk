#include "terminal.h"

enum { TEXT, ESCAPE, CSI, STRING, STRING_ESC, CHARSET, CHARSET_G1, ESC_INTERMEDIATE };

static int limit(int value, int low, int high)
{
	return value < low ? low : value > high ? high : value;
}

static TermScreen *screen(Terminal *term)
{
	return term->alt ? &term->alternate : &term->normal;
}

static void clear_cells(TermCell *line, int first, int end, unsigned short style)
{
	int col;

	for (col = first; col < end; ++col) {
		line[col].glyph = ' ';
		line[col].style = style;
	}
}

static void copy_cells(TermCell *to, const TermCell *from, int cols)
{
	int col;

	for (col = 0; col < cols; ++col) {
		to[col].glyph = from[col].glyph;
		to[col].style = from[col].style;
	}
}

static void clear_screen(TermScreen *page)
{
	int row;

	for (row = 0; row < TERM_ROWS; ++row)
		clear_cells(page->cell[row], 0, TERM_COLS, TERM_DEFAULT);
	page->row = page->col = page->saved_row = page->saved_col = 0;
	page->saved_style = TERM_DEFAULT;
	page->saved_g0 = page->saved_g1 = page->saved_shift = 0;
}

void term_reconnect(Terminal *term)
{
	term->top = 0;
	term->bottom = term->rows - 1;
	term->state = TEXT;
	term->alt = term->application = term->origin = term->insert = term->bracketed = 0;
	term->g0 = term->g1 = term->shift = 0;
	term->normal.saved_g0 = term->normal.saved_g1 = term->normal.saved_shift = 0;
	term->cursor = term->wrap = 1;
	term->style = TERM_DEFAULT;
	term->utf_left = 0;
	clear_screen(&term->alternate);
}

void term_reset(Terminal *term, int cols, int rows)
{
	term->cols = limit(cols, 1, TERM_COLS);
	term->rows = limit(rows, 1, TERM_ROWS);
	term->history_first = term->history_count = 0;
	clear_screen(&term->normal);
	term_reconnect(term);
}

static void resize_page(TermScreen *page, int old_cols, int old_rows, int cols, int rows)
{
	int row;

	for (row = 0; row < rows; ++row) {
		if (row >= old_rows)
			clear_cells(page->cell[row], 0, cols, TERM_DEFAULT);
		else if (cols > old_cols)
			clear_cells(page->cell[row], old_cols, cols, TERM_DEFAULT);
	}
	page->col = limit(page->col, 0, cols - 1);
	page->row = limit(page->row, 0, rows - 1);
	page->saved_col = limit(page->saved_col, 0, cols - 1);
	page->saved_row = limit(page->saved_row, 0, rows - 1);
}

void term_resize(Terminal *term, int cols, int rows)
{
	int i, slot;

	cols = limit(cols, 1, TERM_COLS);
	rows = limit(rows, 1, TERM_ROWS);
	if (cols == term->cols && rows == term->rows)
		return;
	resize_page(&term->normal, term->cols, term->rows, cols, rows);
	resize_page(&term->alternate, term->cols, term->rows, cols, rows);
	slot = term->history_first;
	for (i = 0; cols > term->cols && i < term->history_count; ++i) {
		clear_cells(term->history[slot], term->cols, cols, TERM_DEFAULT);
		if (++slot == TERM_HISTORY)
			slot = 0;
	}
	term->cols = cols;
	term->rows = rows;
	term->top = 0;
	term->bottom = rows - 1;
}

const TermCell *term_line(const Terminal *term, int row, int scroll)
{
	int slot;

	if (term->alt)
		return term->alternate.cell[row];
	row -= limit(scroll, 0, term->history_count);
	if (row >= 0)
		return term->normal.cell[row];
	slot = term->history_first + term->history_count + row;
	if (slot >= TERM_HISTORY)
		slot -= TERM_HISTORY;
	return term->history[slot];
}

static void add_history(Terminal *term, const TermCell *line)
{
	int slot = term->history_first + term->history_count;

	if (slot >= TERM_HISTORY)
		slot -= TERM_HISTORY;
	copy_cells(term->history[slot], line, term->cols);
	++term->history_added;
	if (term->history_count < TERM_HISTORY)
		++term->history_count;
	else if (++term->history_first == TERM_HISTORY)
		term->history_first = 0;
}

static void scroll_up(Terminal *term, int top, int bottom, int lines, int history)
{
	TermScreen *page = screen(term);
	int row;

	lines = limit(lines, 1, bottom - top + 1);
	if (history && !term->alt && top == 0 && bottom == term->rows - 1)
		for (row = top; row < top + lines; ++row)
			add_history(term, page->cell[row]);
	for (row = top; row <= bottom - lines; ++row)
		copy_cells(page->cell[row], page->cell[row + lines], term->cols);
	for (; row <= bottom; ++row)
		clear_cells(page->cell[row], 0, term->cols, term->style);
}

static void scroll_down(Terminal *term, int top, int bottom, int lines)
{
	TermScreen *page = screen(term);
	int row;

	lines = limit(lines, 1, bottom - top + 1);
	for (row = bottom; row >= top + lines; --row)
		copy_cells(page->cell[row], page->cell[row - lines], term->cols);
	for (; row >= top; --row)
		clear_cells(page->cell[row], 0, term->cols, term->style);
}

static void index_line(Terminal *term, TermScreen *page)
{
	if (page->row == term->bottom)
		scroll_up(term, term->top, term->bottom, 1, 1);
	else if (page->row < term->rows - 1)
		++page->row;
}

static void shift_cells(Terminal *term, TermScreen *page, int amount, int insert)
{
	TermCell *line = page->cell[page->row];
	int col;

	amount = limit(amount, 1, term->cols - page->col);
	if (insert) {
		for (col = term->cols - 1; col >= page->col + amount; --col)
			line[col] = line[col - amount];
		clear_cells(line, page->col, page->col + amount, term->style);
	} else {
		for (col = page->col; col < term->cols - amount; ++col)
			line[col] = line[col + amount];
		clear_cells(line, col, term->cols, term->style);
	}
}

static void put(Terminal *term, unsigned short glyph)
{
	static const unsigned short graphics[] = {
		0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0, 0x00b1,
		0x2424, 0x240b, 0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x23ba,
		0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c, 0x2524, 0x2534, 0x252c,
		0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7
	};
	TermScreen *page = screen(term);
	TermCell *cell;

	if (page->col == term->cols) {
		page->col = 0;
		index_line(term, page);
	}
	if (term->insert)
		shift_cells(term, page, 1, 1);
	cell = &page->cell[page->row][page->col];
	cell->glyph = (term->shift ? term->g1 : term->g0) && glyph >= 96 && glyph <= 126 ? graphics[glyph - 96] : glyph;
	cell->style = term->style;
	if (term->wrap || page->col < term->cols - 1)
		++page->col;
}

static void save_cursor(Terminal *term, TermScreen *page)
{
	page->saved_col = limit(page->col, 0, term->cols - 1);
	page->saved_row = page->row;
	page->saved_style = term->style;
	page->saved_g0 = term->g0;
	page->saved_g1 = term->g1;
	page->saved_shift = term->shift;
}

static void restore_cursor(Terminal *term, TermScreen *page)
{
	page->col = page->saved_col;
	page->row = page->saved_row;
	term->style = page->saved_style;
	term->g0 = page->saved_g0;
	term->g1 = page->saved_g1;
	term->shift = page->saved_shift;
}

static void sgr(Terminal *term)
{
	static const unsigned char grey[8] = {0, 1, 2, 3, 1, 2, 2, 3};
	int i, p;

	for (i = 0; i < term->count; ++i) {
		p = term->params[i];
		if (!p)
			term->style = TERM_DEFAULT;
		else if (p == 1)
			term->style |= TERM_BOLD;
		else if (p == 4)
			term->style |= TERM_UNDERLINE;
		else if (p == 7)
			term->style |= TERM_REVERSE;
		else if (p == 22)
			term->style &= ~TERM_BOLD;
		else if (p == 24)
			term->style &= ~TERM_UNDERLINE;
		else if (p == 27)
			term->style &= ~TERM_REVERSE;
		else if (p == 39)
			term->style = (term->style & ~3) | TERM_DEFAULT;
		else if (p == 49)
			term->style &= ~12;
		else if (p >= 30 && p <= 37)
			term->style = (term->style & ~3) | grey[p - 30];
		else if (p >= 40 && p <= 47)
			term->style = (term->style & ~12) | (grey[p - 40] << 2);
		else if (p >= 90 && p <= 97)
			term->style = (term->style & ~3) | limit(grey[p - 90] + 1, 0, 3);
		else if (p >= 100 && p <= 107)
			term->style = (term->style & ~12) | (limit(grey[p - 100] + 1, 0, 3) << 2);
		else if ((p == 38 || p == 48) && i + 1 < term->count) {
			if (term->params[i + 1] == 5)
				i += 2;
			else if (term->params[i + 1] == 2)
				i += 4;
		}
	}
}

static void mode(Terminal *term, int set)
{
	int i;

	for (i = 0; i < term->count; ++i) {
		if (!term->private_mode) {
			if (term->params[i] == 4)
				term->insert = set;
			continue;
		}
		switch (term->params[i]) {
		case 1: term->application = set; break;
		case 6:
			term->origin = set;
			screen(term)->row = set ? term->top : 0;
			screen(term)->col = 0;
			break;
		case 7:
			term->wrap = set;
			if (!set && screen(term)->col == term->cols)
				--screen(term)->col;
			break;
		case 25: term->cursor = set; break;
		case 2004: term->bracketed = set; break;
		case 47: case 1047: case 1049:
			if (set != term->alt) {
				if (set) {
					save_cursor(term, &term->normal);
					clear_screen(&term->alternate);
				} else {
					restore_cursor(term, &term->normal);
				}
				term->alt = set;
				term->top = 0;
				term->bottom = term->rows - 1;
			}
			break;
		case 1048:
			if (set)
				save_cursor(term, screen(term));
			else
				restore_cursor(term, screen(term));
			break;
		}
	}
}

static int decimal(unsigned char *bytes, int value)
{
	int length = 0, tens = 0;

	if (value >= 100) {
		bytes[length++] = '1';
		value -= 100;
	}
	while (value >= 10) {
		value -= 10;
		++tens;
	}
	if (length || tens)
		bytes[length++] = (unsigned char)('0' + tens);
	bytes[length++] = (unsigned char)('0' + value);
	return length;
}

static void status_reply(Terminal *term, TermScreen *page, int request, TermReply reply, void *context)
{
	unsigned char bytes[10];
	int length;

	if (!reply)
		return;
	if (request == 5) {
		reply(context, (const unsigned char *)"\033[0n", 4);
	} else if (request == 6) {
		bytes[0] = 27;
		bytes[1] = '[';
		length = 2 + decimal(bytes + 2, page->row + 1);
		bytes[length++] = ';';
		length += decimal(bytes + length, limit(page->col + 1, 1, term->cols));
		bytes[length++] = 'R';
		reply(context, bytes, length);
	}
}

static void csi(Terminal *term, unsigned char final, TermReply reply, void *context)
{
	TermScreen *page = screen(term);
	int p = term->params[0];
	int n = p ? p : 1;
	int second = term->count > 1 ? term->params[1] : 0;
	int row, col;
	int top = term->origin ? term->top : 0;
	int bottom = term->origin ? term->bottom : term->rows - 1;

	if (term->intermediate || (term->private_mode && final != 'h' && final != 'l'))
		return;
	if (final != 'm' && final != 'n' && final != 'c' &&
	    final != 'h' && final != 'l' && page->col == term->cols)
		--page->col;
	switch (final) {
	case 'A': page->row = limit(page->row - n, top, bottom); break;
	case 'B': case 'e': page->row = limit(page->row + n, top, bottom); break;
	case 'C': case 'a': page->col = limit(page->col + n, 0, term->cols - 1); break;
	case 'D': page->col = limit(page->col - n, 0, term->cols - 1); break;
	case 'E': page->row = limit(page->row + n, top, bottom); page->col = 0; break;
	case 'F': page->row = limit(page->row - n, top, bottom); page->col = 0; break;
	case 'G': case '`': page->col = limit(n - 1, 0, term->cols - 1); break;
	case 'd': page->row = limit(top + n - 1, top, bottom); break;
	case 'H': case 'f':
		page->row = limit(top + n - 1, top, bottom);
		page->col = limit(second - 1, 0, term->cols - 1);
		break;
	case 'J':
		if (p == 3 && !term->alt) {
			term->history_count = term->history_first = 0;
		} else if (p <= 2) {
			for (row = 0; row < term->rows; ++row) {
				if (p == 2 || (!p && row > page->row) || (p == 1 && row < page->row))
					clear_cells(page->cell[row], 0, term->cols, term->style);
				else if (row == page->row)
					clear_cells(page->cell[row], p ? 0 : page->col,
						p ? page->col + 1 : term->cols, term->style);
			}
		}
		break;
	case 'K':
		if (p <= 2)
			clear_cells(page->cell[page->row], p ? 0 : page->col,
				p == 1 ? page->col + 1 : term->cols, term->style);
		break;
	case 'X':
		col = limit(page->col + n, 0, term->cols);
		clear_cells(page->cell[page->row], page->col, col, term->style);
		break;
	case '@': shift_cells(term, page, n, 1); break;
	case 'P': shift_cells(term, page, n, 0); break;
	case 'L':
		if (page->row >= term->top && page->row <= term->bottom)
			scroll_down(term, page->row, term->bottom, n);
		break;
	case 'M':
		if (page->row >= term->top && page->row <= term->bottom)
			scroll_up(term, page->row, term->bottom, n, 0);
		break;
	case 'S': scroll_up(term, term->top, term->bottom, n, 1); break;
	case 'T': scroll_down(term, term->top, term->bottom, n); break;
	case 'r':
		row = limit(n - 1, 0, term->rows - 1);
		col = limit(second ? second - 1 : term->rows - 1, 0, term->rows - 1);
		if (row < col) {
			term->top = row;
			term->bottom = col;
			page->row = term->origin ? row : 0;
			page->col = 0;
		}
		break;
	case 'm': sgr(term); break;
	case 'h': case 'l': mode(term, final == 'h'); break;
	case 's': save_cursor(term, page); break;
	case 'u': restore_cursor(term, page); break;
	case 'n': status_reply(term, page, p, reply, context); break;
	case 'c':
		if (!p && reply)
			reply(context, (const unsigned char *)"\033[?1c", 5);
		break;
	}
}

static void control(Terminal *term, unsigned char byte)
{
	TermScreen *page = screen(term);

	switch (byte) {
	case '\b':
		if (page->col > 0)
			--page->col;
		break;
	case '\t':
		page->col = limit((page->col + 8) & ~7, 0, term->cols - 1);
		break;
	case '\n': case '\v': case '\f':
		if (page->col == term->cols)
			--page->col;
		index_line(term, page);
		break;
	case '\r': page->col = 0; break;
	case 14: term->shift = 1; break;
	case 15: term->shift = 0; break;
	}
}

static void text_byte(Terminal *term, unsigned char byte)
{
	unsigned long value;

	if (term->utf_left) {
		if ((byte & 0xc0) == 0x80) {
			term->codepoint = (term->codepoint << 6) | (byte & 0x3f);
			if (--term->utf_left)
				return;
			value = term->codepoint;
			if (value < term->minimum || value > 0xffff || (value >= 0xd800 && value <= 0xdfff))
				value = 0xfffd;
			put(term, (unsigned short)value);
			return;
		}
		term->utf_left = 0;
		put(term, 0xfffd);
	}
	if (byte < 32)
		control(term, byte);
	else if (byte < 127)
		put(term, byte);
	else if (byte >= 0xc2 && byte <= 0xdf) {
		term->codepoint = byte & 0x1f;
		term->utf_left = 1;
		term->minimum = 0x80;
	} else if (byte >= 0xe0 && byte <= 0xef) {
		term->codepoint = byte & 0x0f;
		term->utf_left = 2;
		term->minimum = 0x800;
	} else if (byte >= 0xf0 && byte <= 0xf4) {
		term->codepoint = byte & 7;
		term->utf_left = 3;
		term->minimum = 0x10000;
	} else if (byte != 127)
		put(term, 0xfffd);
}

static void escape(Terminal *term, unsigned char byte)
{
	TermScreen *page = screen(term);

	term->state = TEXT;
	switch (byte) {
	case '[':
		term->state = CSI;
		term->private_mode = term->intermediate = 0;
		term->params[0] = 0;
		term->count = 1;
		break;
	case ']': case 'P': case '^': case '_': term->state = STRING; break;
	case '(': term->state = CHARSET; break;
	case ')': term->state = CHARSET_G1; break;
	case '#': case '%': term->state = ESC_INTERMEDIATE; break;
	case '7': save_cursor(term, page); break;
	case '8': restore_cursor(term, page); break;
	case 'E': page->col = 0; index_line(term, page); break;
	case 'D':
		page->col = limit(page->col, 0, term->cols - 1);
		index_line(term, page);
		break;
	case 'M':
		page->col = limit(page->col, 0, term->cols - 1);
		if (page->row == term->top)
			scroll_down(term, term->top, term->bottom, 1);
		else if (page->row > 0)
			--page->row;
		break;
	case 'c': term_reset(term, term->cols, term->rows); break;
	}
}

void term_feed(Terminal *term, const unsigned char *bytes, int length, TermReply reply, void *context)
{
	int index;
	unsigned char byte;
	int *p;

	for (index = 0; index < length; ++index) {
		byte = bytes[index];
		if (term->state == STRING || term->state == STRING_ESC) {
			if (byte == 7 || byte == 24 || byte == 26 ||
			    (term->state == STRING_ESC && byte == '\\'))
				term->state = TEXT;
			else
				term->state = byte == 27 ? STRING_ESC : STRING;
		} else if (byte == 27) {
			if (term->utf_left) {
				term->utf_left = 0;
				put(term, 0xfffd);
			}
			term->state = ESCAPE;
		} else if (byte == 24 || byte == 26) {
			term->state = TEXT;
			term->utf_left = 0;
		} else if (term->state == TEXT) {
			text_byte(term, byte);
		} else if (byte < 32) {
			control(term, byte);
		} else if (term->state == ESCAPE) {
			escape(term, byte);
		} else if (term->state == CHARSET || term->state == CHARSET_G1) {
			if (term->state == CHARSET)
				term->g0 = byte == '0';
			else
				term->g1 = byte == '0';
			term->state = TEXT;
		} else if (term->state == ESC_INTERMEDIATE) {
			term->state = TEXT;
		} else if (byte >= 0x40 && byte <= 0x7e) {
			csi(term, byte, reply, context);
			term->state = TEXT;
		} else if (byte >= '0' && byte <= '9') {
			p = &term->params[term->count - 1];
			*p = limit(*p * 10 + byte - '0', 0, 9999);
		} else if (byte == ';') {
			if (term->count < TERM_PARAMS)
				term->params[term->count++] = 0;
			else
				term->intermediate = 1;
		} else if (byte == '?' && term->count == 1 && !term->params[0]) {
			term->private_mode = 1;
		} else {
			term->intermediate = 1;
		}
	}
}

int term_key(const Terminal *term, unsigned key, unsigned char *bytes)
{
	static const unsigned char arrows[] = {'D', 'A', 'C', 'B'};
	static const unsigned char function[] = {15, 17, 18, 19, 20, 21, 23, 24};
	int value;

	bytes[0] = 27;
	bytes[1] = '[';
	if (key >= 0x25 && key <= 0x28) {
		bytes[1] = term->application ? 'O' : '[';
		bytes[2] = arrows[key - 0x25];
		return 3;
	}
	if (key == 0x23 || key == 0x24) {
		bytes[2] = key == 0x23 ? 'F' : 'H';
		return 3;
	}
	if (key >= 0x70 && key <= 0x73) {
		bytes[1] = 'O';
		bytes[2] = (unsigned char)('P' + key - 0x70);
		return 3;
	}
	if (key >= 0x74 && key <= 0x7b) {
		value = decimal(bytes + 2, function[key - 0x74]);
		bytes[2 + value] = '~';
		return 3 + value;
	}
	switch (key) {
	case 0x21: value = '5'; break;
	case 0x22: value = '6'; break;
	case 0x2d: value = '2'; break;
	case 0x2e: value = '3'; break;
	default: return 0;
	}
	bytes[2] = (unsigned char)value;
	bytes[3] = '~';
	return 4;
}

int term_utf8(unsigned short glyph, unsigned char *bytes)
{
	if (glyph < 0x80) {
		bytes[0] = (unsigned char)glyph;
		return 1;
	}
	if (glyph < 0x800) {
		bytes[0] = (unsigned char)(0xc0 | (glyph >> 6));
		bytes[1] = (unsigned char)(0x80 | (glyph & 0x3f));
		return 2;
	}
	if (glyph >= 0xd800 && glyph <= 0xdfff)
		glyph = 0xfffd;
	bytes[0] = (unsigned char)(0xe0 | (glyph >> 12));
	bytes[1] = (unsigned char)(0x80 | ((glyph >> 6) & 0x3f));
	bytes[2] = (unsigned char)(0x80 | (glyph & 0x3f));
	return 3;
}
