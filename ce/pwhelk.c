#ifdef PW_MOBILE
#include "mobile.h"
#endif
#include <windows.h>
#include <commctrl.h>
#include "terminal.h"
#include "transport.h"
#include "workspace.h"
#include "session_tools.h"
#include "vault.h"
#include "vault-ui.h"
#include "ssh/dialog.h"
#include "ssh/files.h"

#define SESSION_LIMIT 4
#define POLL_TIMER 1
#define IDI_APP 100
#define ID_CONNECTIONS 410
#define ID_DISCONNECT 411
#define ID_CLOSE_SESSION 412
#define ID_COPY 413
#define ID_PASTE 414
#define ID_SCROLL_BACK 415
#define ID_SCROLL_FORWARD 416
#define ID_RECONNECT 417
#define ID_SESSION_FIRST 420
#define ID_FIND 430
#define ID_FIND_PREVIOUS 431
#define ID_LOG 432
#define ID_STOP_LOG 433
#define ID_SNIPPET_SAVE 434
#define ID_SNIPPET_SEND 435
#define ID_LOCAL_FORWARD 436
#define ID_REMOTE_FORWARD 437
#define ID_SOCKS_FORWARD 438
#define ID_STOP_FORWARD 439
#define ID_FORWARD_STATUS 440
#define ID_SSH_FILES 441
#define ID_SNIPPET_DELETE 442
/* Bytes of a paste handed to the transport in one poll. */
#define PASTE_CHUNK 512

void *SecureZeroMemory(void *data, unsigned int size);

typedef struct Session {
	Terminal terminal;
	Transport transport;
	Profile profile;
	BOOL used;
	int scroll, anchor, selection, find_before;
	WCHAR query[64];
	HANDLE log;
	/* Paste still to be sent, allocated only while there is one. */
	unsigned char *paste;
	int paste_length, paste_sent;
	/* Changes on every connect, to spot one replaced under a message box. */
	unsigned opened;
	unsigned short high;
} Session;

static Session sessions[SESSION_LIMIT];
static Session *active;
#ifdef PW_MOBILE
#define TOUCH_BASE 800
static HWND touch[7];
static BOOL ctrl_next;
#endif
static HWND main_window, terminal_window, command_bar, status_bar;
static HMENU session_menu;
static HINSTANCE app_instance;
static HGDIOBJ terminal_font;
static int cell_width = 8, cell_height = 12, columns = 80, rows = 16;
static BOOL selecting, polling_sessions, close_pending;

static int bound(int value, int low, int high)
{
	return value < low ? low : value > high ? high : value;
}

static int cells_fit(int pixels, int size)
{
	int count;

	for (count = 0; pixels >= size; ++count)
		pixels -= size;
	return count;
}

static void refresh(void)
{
	WCHAR status[190];

	if (!active)
		return;
	wsprintfW(status, L"%.48s  |  %s  |  %d x %d%s%s",
		active->profile.name[0] ? active->profile.name : active->profile.host,
		active->transport.status, columns, rows, active->log ? L"  |  Logging" : active->scroll ? L"  |  Scrollback" : L"",
		active->paste ? L"  |  Pasting" : L"");
	SetWindowTextW(status_bar, status);
	InvalidateRect(terminal_window, NULL, FALSE);
}

static void session_menu_update(void)
{
	int index, count = 0;
	WCHAR label[PROFILE_NAME + 9];
	HMENU workspace_sessions = workspace_session_menu();

	DeleteMenu(workspace_sessions, ID_SESSION_FIRST - 1, MF_BYCOMMAND);
	for (index = 0; index < SESSION_LIMIT; ++index) {
		DeleteMenu(session_menu, ID_SESSION_FIRST + index, MF_BYCOMMAND);
		DeleteMenu(workspace_sessions, ID_SESSION_FIRST + index, MF_BYCOMMAND);
		if (sessions[index].used) {
			wsprintfW(label, L"&%d %.38s", index + 1, sessions[index].profile.name[0] ?
				sessions[index].profile.name : sessions[index].profile.host);
			AppendMenuW(session_menu, MF_STRING | (active == &sessions[index] ? MF_CHECKED : 0),
				ID_SESSION_FIRST + index, label);
			AppendMenuW(workspace_sessions, MF_STRING, ID_SESSION_FIRST + index, label);
			++count;
		}
	}
	if (!count)
		AppendMenuW(workspace_sessions, MF_STRING | MF_GRAYED, ID_SESSION_FIRST - 1, L"No open sessions");
}

static void show_session(Session *session)
{
	BOOL visible = session != NULL;
	int command = visible ? SW_SHOW : SW_HIDE;

	if (selecting) {
		selecting = FALSE;
		ReleaseCapture();
	}
	active = session;
	workspace_show(!visible);
#ifdef PW_MOBILE
	{
		int i;
		ctrl_next = FALSE;
		SendMessageW(touch[0], BM_SETCHECK, 0, 0);
		for (i = 0; i < 7; ++i)
			ShowWindow(touch[i], command);
		ShowWindow(command_bar, command);
		if (visible)
			wm_fit(main_window, command_bar);
	}
#else
	CommandBar_Show(command_bar, visible);
#endif
	ShowWindow(terminal_window, command);
	ShowWindow(status_bar, command);
	session_menu_update();
	if (visible) {
		SetFocus(terminal_window);
		refresh();
	}
}

static BOOL open_profile(const Profile *profile)
{
	int index;
	const unsigned char *source = (const unsigned char *)profile;
	unsigned char *dest;
	Session *session = NULL;

	for (index = 0; index < SESSION_LIMIT; ++index)
		if (!sessions[index].used) {
			session = &sessions[index];
			break;
		}
	if (!session) {
		MessageBoxW(main_window, L"Close a session before opening another.", L"pWhelk", MB_OK);
		return FALSE;
	}
	if (!transport_open(&session->transport, main_window, profile, columns, rows)) {
		MessageBoxW(main_window, session->transport.status, L"pWhelk", MB_OK);
		return FALSE;
	}
	dest = (unsigned char *)&session->profile;
	for (index = 0; index < sizeof *profile; ++index)
		dest[index] = source[index];
	term_reset(&session->terminal, columns, rows);
	session->scroll = 0;
	session->query[0] = 0;
	session->log = NULL;
	session->high = 0;
	++session->opened;
	session->anchor = session->selection = -1;
	session->used = TRUE;
	show_session(session);
	return TRUE;
}

static void stop_log(Session *session)
{
	if (session->log) {
		CloseHandle(session->log);
		session->log = NULL;
	}
}

static void drop_paste(Session *session)
{
	if (session->paste) {
		SecureZeroMemory(session->paste, session->paste_length);
		LocalFree(session->paste);
		session->paste = NULL;
	}
}

/* Sends the next piece once the transport has drained. */
static void pump_paste(Session *session)
{
	int count;

	if (!session->paste)
		return;
	if (session->transport.state != TRANSPORT_CONNECTED) {
		drop_paste(session);
		return;
	}
	if (session->transport.pending != session->transport.sent)
		return;
	count = paste_chunk(session->paste + session->paste_sent,
		session->paste_length - session->paste_sent, PASTE_CHUNK);
	if (!transport_send(&session->transport, session->paste + session->paste_sent, count))
		return;
	session->paste_sent += count;
	if (session->paste_sent == session->paste_length)
		drop_paste(session);
}

static void close_session(void)
{
	int index;

	if (!active)
		return;
	transport_close(&active->transport, L"Disconnected");
	drop_paste(active);
	stop_log(active);
	active->used = FALSE;
	for (index = 0; index < SESSION_LIMIT; ++index) {
		if (sessions[index].used) {
			show_session(&sessions[index]);
			return;
		}
	}
	show_session(NULL);
}

static void session_reply(void *data, const unsigned char *bytes, int length)
{
	Session *session = (Session *)data;

	transport_send(&session->transport, bytes, length);
}

static void poll_sessions(void)
{
	unsigned char bytes[512];
	Session *session;
	int index, count;
	unsigned long added;
	BOOL pasting;
	int state;
	DWORD written;
	BOOL changed = FALSE;

	if (polling_sessions)
		return;
	polling_sessions = TRUE;

	for (index = 0; index < SESSION_LIMIT && !close_pending; ++index) {
		session = &sessions[index];
		if (!session->used)
			continue;
		state = session->transport.state;
		if (ssh_prompt_active() && (state == TRANSPORT_SECURING || state == TRANSPORT_JUMP_LOGIN))
			continue;
		count = transport_poll(&session->transport, bytes, sizeof bytes);
		if (count) {
			if (session->log && (!WriteFile(session->log, bytes, count, &written, NULL) ||
			    written != (DWORD)count)) {
				stop_log(session);
				MessageBeep(0);
			}
			session->find_before = (TERM_HISTORY + TERM_ROWS) * TERM_COLS;
			added = session->terminal.history_added;
			term_feed(&session->terminal, bytes, count, session_reply, session);
			if (session->terminal.alt)
				session->scroll = 0;
			else if (session->scroll)
				session->scroll = bound(session->scroll + (int)(session->terminal.history_added - added),
					0, session->terminal.history_count);
			session->anchor = session->selection = -1;
			if (session == active && selecting) {
				selecting = FALSE;
				ReleaseCapture();
			}
		}
		pasting = session->paste != NULL;
		pump_paste(session);
		if (session == active && (count || state != session->transport.state ||
		    pasting != (session->paste != NULL)))
			changed = TRUE;
	}
	polling_sessions = FALSE;
	if (close_pending && !vault_options_active()) {
		close_pending = FALSE;
		if (!PostMessageW(main_window, WM_CLOSE, 0, 0))
			SendMessageW(main_window, WM_CLOSE, 0, 0);
		return;
	}
	if (changed)
		refresh();
}

static void scroll_by(int delta)
{
	if (active && !active->terminal.alt) {
		active->scroll = bound(active->scroll + delta, 0, active->terminal.history_count);
		active->anchor = active->selection = -1;
		refresh();
	}
}

static int selected(int position)
{
	int first, last;

	if (active->anchor < 0 || active->selection < 0)
		return 0;
	first = active->anchor < active->selection ? active->anchor : active->selection;
	last = active->anchor > active->selection ? active->anchor : active->selection;
	return position >= first && position <= last;
}


static unsigned render_style(const TermCell *line, int col, int row, int cursor_col)
{
	unsigned style = line[col].style;

	if (selected(row * columns + col) ^ (cursor_col == col))
		style ^= TERM_REVERSE;
	return style;
}

static void paint_terminal(HWND window)
{
#ifdef PW_COLOUR
	static const COLORREF palette[] = {
		RGB(0,0,0), RGB(180,0,0), RGB(0,160,0), RGB(175,145,0),
		RGB(40,75,200), RGB(170,0,170), RGB(0,160,160), RGB(205,205,205),
		RGB(110,110,110), RGB(255,75,75), RGB(0,255,0), RGB(255,255,0),
		RGB(95,140,255), RGB(255,0,255), RGB(0,255,255), RGB(255,255,255)
	};
#else
	static const unsigned char shade[] = {0,1,2,3,1,2,2,3,1,2,3,3,2,3,3,3};
	static const COLORREF palette[] = {RGB(0, 0, 0), RGB(85, 85, 85), RGB(170, 170, 170), RGB(255, 255, 255)};
#endif
	PAINTSTRUCT paint;
	RECT area;
	HDC dc;
	const TermScreen *screen;
	const TermCell *line;
	WCHAR glyphs[TERM_COLS];
	int row, col, end, fg, bg, cursor_col, cursor;
	unsigned style;
	BOOL focused;

	dc = BeginPaint(window, &paint);
	FillRect(dc, &paint.rcPaint, (HBRUSH)GetStockObject(BLACK_BRUSH));
	if (active) {
		SelectObject(dc, terminal_font);
		screen = active->terminal.alt ? &active->terminal.alternate : &active->terminal.normal;
		focused = GetFocus() == window && !active->scroll && active->terminal.cursor;
		cursor_col = bound(screen->col, 0, columns - 1);
		for (row = 0; row < rows; ++row) {
			area.top = row * cell_height;
			area.bottom = area.top + cell_height;
			if (area.bottom <= paint.rcPaint.top || area.top >= paint.rcPaint.bottom)
				continue;
			line = term_line(&active->terminal, row, active->scroll);
			cursor = focused && row == screen->row ? cursor_col : -1;
			for (col = 0; col < columns; col = end) {
				style = render_style(line, col, row, cursor);
				glyphs[0] = line[col].glyph;
				for (end = col + 1; end < columns && style == render_style(line, end, row, cursor); ++end)
					glyphs[end - col] = line[end].glyph;
				area.left = col * cell_width;
				area.right = end * cell_width;
				if (area.right <= paint.rcPaint.left || area.left >= paint.rcPaint.right)
					continue;
				fg = style & 15;
				bg = (style >> 4) & 15;
#ifdef PW_COLOUR
				if (style & TERM_BOLD)
					fg |= 8;
#else
				fg = shade[fg];
				bg = shade[bg];
				if ((style & TERM_BOLD) && fg < 3)
					++fg;
#endif
				if (style & TERM_REVERSE) {
					int swap = fg;
					fg = bg;
					bg = swap;
				}
				SetTextColor(dc, palette[fg]);
				SetBkColor(dc, palette[bg]);
				ExtTextOutW(dc, area.left, area.top, ETO_OPAQUE | ETO_CLIPPED,
					&area, glyphs, end - col, NULL);
				if (style & TERM_UNDERLINE) {
					area.top = area.bottom - 1;
					SetBkColor(dc, palette[fg]);
					ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &area, NULL, 0, NULL);
					area.top = area.bottom - cell_height;
				}
			}
		}
	}
	EndPaint(window, &paint);
}

static int hit_cell(LPARAM packed)
{
	int col = cells_fit((short)LOWORD(packed), cell_width);
	int row = cells_fit((short)HIWORD(packed), cell_height);

	return bound(row, 0, rows - 1) * columns + bound(col, 0, columns - 1);
}

static void copy_selection(void)
{
	HLOCAL memory;
	WCHAR *text;
	const TermCell *line;
	int row, col, first, last, start, end, used = 0;

	if (!active || active->anchor < 0 || active->selection < 0)
		return;
	first = active->anchor < active->selection ? active->anchor : active->selection;
	last = active->anchor > active->selection ? active->anchor : active->selection;
	memory = LocalAlloc(LMEM_FIXED, (last - first + 1 + 2 * rows + 1) * sizeof(WCHAR));
	if (!memory)
		return;
	text = (WCHAR *)memory;
	for (row = 0; row < rows && row * columns <= last; ++row) {
		start = bound(first - row * columns, 0, columns);
		end = bound(last - row * columns + 1, 0, columns);
		if (start >= end)
			continue;
		line = term_line(&active->terminal, row, active->scroll);
		while (end > start && line[end - 1].glyph == ' ')
			--end;
		for (col = start; col < end; ++col)
			text[used++] = line[col].glyph;
		if ((row + 1) * columns <= last) {
			text[used++] = L'\r';
			text[used++] = L'\n';
		}
	}
	text[used] = 0;
	if (OpenClipboard(main_window)) {
		if (EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory))
			memory = NULL;
		CloseClipboard();
	}
	if (memory)
		LocalFree(memory);
}

static BOOL input_bytes(const unsigned char *bytes, int length)
{
	if (!active || active->transport.state != TRANSPORT_CONNECTED)
		return FALSE;
	/* Input can't go in the middle of a paste. */
	if (active->paste) {
		MessageBeep(0);
		return FALSE;
	}
	active->anchor = active->selection = -1;
	active->scroll = 0;
	if (!transport_send(&active->transport, bytes, length)) {
		MessageBeep(0);
		return FALSE;
	}
	refresh();
	return TRUE;
}

static int enter_bytes(unsigned char *bytes)
{
	int count = 0;

	if (active->profile.protocol == PROTO_SSH) {
		bytes[0] = '\r';
		return 1;
	}
	if (active->transport.line_ending != LINE_LF)
		bytes[count++] = '\r';
	if (active->transport.line_ending != LINE_CR)
		bytes[count++] = '\n';
	return count;
}

static void paste_selection(void)
{
	unsigned char eol[2], *queue = NULL;
	LPCWSTR text;
	Session *session = active;
	unsigned opened;
	int length = 0, size = 0, eol_length, bracketed, multiline = 0;

	if (!session || session->transport.state != TRANSPORT_CONNECTED)
		return;
	if (session->paste) {
		MessageBeep(0);
		return;
	}
	if (!OpenClipboard(main_window))
		return;
	opened = session->opened;
	bracketed = session->terminal.bracketed;
	eol_length = enter_bytes(eol);
	text = (LPCWSTR)GetClipboardData(CF_UNICODETEXT);
	while (text && length <= PASTE_LIMIT && text[length])
		++length;
	if (length && length <= PASTE_LIMIT)
		size = paste_encode(text, length, eol, eol_length, bracketed, NULL, &multiline);
	if (size && (queue = LocalAlloc(LMEM_FIXED, size)) != NULL)
		paste_encode(text, length, eol, eol_length, bracketed, queue, &multiline);
	CloseClipboard();
	if (length > PASTE_LIMIT) {
		MessageBoxW(main_window, L"Select a shorter block of text.", L"Paste", MB_OK);
		return;
	}
	if (!queue) {
		if (size)
			MessageBoxW(main_window, L"Not enough memory to paste.", L"Paste", MB_OK);
		return;
	}
	if ((bracketed || !multiline || MessageBoxW(main_window, L"Paste text with line breaks?",
	    L"Paste", MB_OKCANCEL) == IDOK) && session == active && session->used &&
	    session->opened == opened && !session->paste &&
	    session->transport.state == TRANSPORT_CONNECTED) {
		session->paste = queue;
		session->paste_length = size;
		session->paste_sent = 0;
		session->anchor = session->selection = -1;
		session->scroll = 0;
		pump_paste(session);
		refresh();
		return;
	}
	SecureZeroMemory(queue, size);
	LocalFree(queue);
}

static void find_text(BOOL repeat)
{
	int row, column, count;

	if (!active)
		return;
	if (!repeat || !active->query[0]) {
		if (!ssh_prompt(main_window, L"Find", L"Text", FALSE, active->query,
			sizeof active->query / sizeof *active->query) || !active->query[0])
			return;
		active->find_before = (TERM_HISTORY + TERM_ROWS) * TERM_COLS;
	}
	count = session_find(&active->terminal, active->query, active->find_before, &row, &column);
	if (!count) {
		MessageBoxW(main_window, L"No earlier match.", L"Find", MB_OK);
		active->find_before = (TERM_HISTORY + TERM_ROWS) * TERM_COLS;
		return;
	}
	active->find_before = (row + (active->terminal.alt ? 0 : active->terminal.history_count)) * columns + column;
	active->scroll = row < 0 ? -row : 0;
	active->anchor = (row + active->scroll) * columns + column;
	active->selection = active->anchor + count - 1;
	refresh();
}

static void start_log(void)
{
	WCHAR path[MAX_PATH] = L"\\My Documents\\session.log";
	HANDLE file;

	if (!active || active->log)
		return;
	if (vault_exists() && MessageBoxW(main_window, L"Session logs are written as plain text. Save a log?",
	                                  L"Start Log", MB_YESNO | MB_DEFBUTTON2) != IDYES)
		return;
	if (!ssh_prompt(main_window, L"Start Log", L"New file path", FALSE, path, MAX_PATH) || !path[0])
		return;
	CreateDirectoryW(L"\\pWhelk", NULL);
	file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		MessageBoxW(main_window, L"Could not create a new log file.", L"Start Log", MB_OK);
	else
		active->log = file;
	refresh();
}

static BOOL snippet_path(WCHAR *path)
{
	WCHAR name[SNIPPET_NAME] = L"";
	WCHAR *p;

	if (!ssh_prompt(main_window, L"Snippet", L"Name", FALSE, name, SNIPPET_NAME) || !name[0])
		return FALSE;
	for (p = name; *p; ++p) {
		if ((*p < 'a' || *p > 'z') && (*p < 'A' || *p > 'Z') &&
		    (*p < '0' || *p > '9') && *p != '_' && *p != '-') {
			MessageBoxW(main_window, L"Use letters, numbers, underscores and hyphens.", L"Snippet", MB_OK);
			return FALSE;
		}
	}
	wsprintfW(path, L"\\pWhelk\\snippet-%s.txt", name);
	return TRUE;
}

static void snippet_save(void)
{
	WCHAR path[SNIPPET_NAME + 25], command[SNIPPET_LIMIT] = L"";
	DWORD size;

	if (!snippet_path(path) ||
	    !ssh_prompt(main_window, L"Save Snippet", L"Command", FALSE, command, SNIPPET_LIMIT) || !command[0])
		return;
	for (size = 0; command[size]; ++size)
		;
	if (!vault_write(path, command, size * sizeof *command, CREATE_NEW))
		MessageBoxW(main_window, L"Could not create a new snippet.", L"Save Snippet", MB_OK);
}

static void snippet_delete(void)
{
	WCHAR path[SNIPPET_NAME + 25];

	if (!snippet_path(path) ||
	    MessageBoxW(main_window, L"Delete this snippet?", L"Delete Snippet",
	                MB_YESNO | MB_DEFBUTTON2) != IDYES)
		return;
	if (!vault_delete(path))
		MessageBoxW(main_window, GetLastError() == ERROR_FILE_NOT_FOUND ? L"Snippet not found." :
		    L"Could not delete the snippet.", L"Delete Snippet", MB_OK);
}

static int snippet_value(void *context, const unsigned short *name, unsigned short *value, int capacity)
{
	return ssh_prompt((HWND)context, L"Snippet Value", name, FALSE, value, capacity);
}

static void snippet_send(void)
{
	WCHAR path[SNIPPET_NAME + 25], pattern[SNIPPET_LIMIT], output[SNIPPET_LIMIT];
	unsigned char bytes[3 * SNIPPET_LIMIT];
	int length, count = 0, i;
	DWORD size;
	unsigned short high = 0;

	if (!active || active->transport.state != TRANSPORT_CONNECTED || !snippet_path(path))
		return;
	if (vault_read(path, pattern, sizeof pattern - sizeof *pattern, &size) && size && !(size & 1)) {
		pattern[size >> 1] = 0;
		length = snippet_expand(pattern, output, SNIPPET_LIMIT, snippet_value, main_window);
		if (!length)
			return;
		if (length > 0) {
			for (i = 0; i < length && (output[i] >= 32 || output[i] == '\t'); ++i)
				count += session_utf8(&high, output[i], bytes + count);
			if (i == length) {
				count += session_utf8(&high, 0, bytes + count);
				input_bytes(bytes, count);
				return;
			}
		}
		MessageBoxW(main_window, L"The snippet is too long or has an invalid placeholder or line break.", L"Snippet", MB_OK);
		return;
	}
	MessageBoxW(main_window, L"Could not read the snippet.", L"Snippet", MB_OK);
}

static unsigned short prompt_port(LPCWSTR title, LPCWSTR label)
{
	WCHAR value[6] = L"", *p;
	unsigned long port = 0;

	if (!ssh_prompt(main_window, title, label, FALSE, value, 6) || !value[0])
		return 0;
	for (p = value; *p >= '0' && *p <= '9'; ++p)
		port = port * 10 + *p - '0';
	if (*p || !port || port > 65535) {
		MessageBoxW(main_window, L"Use a port from 1 to 65535.", title, MB_OK);
		return 0;
	}
	return (unsigned short)port;
}

static void start_forward(int mode)
{
	WCHAR host[PROFILE_HOST] = L"";
	unsigned short listen_port, port = 0;
	LPCWSTR title = mode == FORWARD_LOCAL ? L"Local Forward" :
		mode == FORWARD_REMOTE ? L"Remote Forward" : L"SOCKS Proxy";

	if (!active || active->transport.state != TRANSPORT_CONNECTED || !active->transport.ssh) {
		MessageBoxW(main_window, L"Connect to an SSH server first.", title, MB_OK);
		return;
	}
	listen_port = prompt_port(title, L"Loopback listen port");
	if (!listen_port)
		return;
	if (mode != FORWARD_SOCKS) {
		if (!ssh_prompt(main_window, title, mode == FORWARD_REMOTE ? L"Target IPv4 address" : L"Target host",
		    FALSE, host, PROFILE_HOST) || !host[0])
			return;
		port = prompt_port(title, L"Target port");
		if (!port)
			return;
	}
	if (active->transport.state != TRANSPORT_CONNECTED) {
		MessageBoxW(main_window, L"The SSH session has closed.", title, MB_OK);
		return;
	}
	if (!ssh_start_forward(active->transport.ssh, mode, listen_port, host, port))
		MessageBoxW(main_window, L"Could not start the forward. Check the target and listen port.", title, MB_OK);
}

static BOOL terminal_key(WPARAM key)
{
	unsigned char bytes[8];
	int count;
	BOOL shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
	BOOL control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;

	if (!active)
		return FALSE;
	if (shift && (key == VK_PRIOR || key == VK_NEXT)) {
		scroll_by(key == VK_PRIOR ? rows - 1 : 1 - rows);
		return TRUE;
	}
	if (control && shift && (key == 'C' || key == 'V')) {
		if (key == 'C')
			copy_selection();
		else
			paste_selection();
		return TRUE;
	}
	if (control && shift && key == 'F') {
		find_text(FALSE);
		return TRUE;
	}
	if (control && key == VK_TAB) {
		int index, step;

		for (index = 0; index < SESSION_LIMIT && active != &sessions[index]; ++index)
			;
		for (step = 0; step < SESSION_LIMIT; ++step) {
			index += shift ? -1 : 1;
			if (index == SESSION_LIMIT)
				index = 0;
			else if (index < 0)
				index = SESSION_LIMIT - 1;
			if (sessions[index].used) {
				show_session(&sessions[index]);
				break;
			}
		}
		return TRUE;
	}
	count = term_key(&active->terminal, (unsigned)key, bytes);
	if (count) {
		input_bytes(bytes, count);
		return TRUE;
	}
	return FALSE;
}

static LRESULT CALLBACK view_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	unsigned char bytes[8];
	int count;

	switch (message) {
	case WM_PAINT:
		paint_terminal(window);
		return 0;
	case WM_ERASEBKGND:
		return 1;
	case WM_SETFOCUS: case WM_KILLFOCUS:
		InvalidateRect(window, NULL, FALSE);
		return 0;
	case WM_LBUTTONDOWN:
		if (active) {
			SetFocus(window);
			active->anchor = active->selection = hit_cell(lparam);
			selecting = TRUE;
			SetCapture(window);
			InvalidateRect(window, NULL, FALSE);
		}
		return 0;
	case WM_MOUSEMOVE:
		if (selecting && active) {
			active->selection = hit_cell(lparam);
			InvalidateRect(window, NULL, FALSE);
		}
		return 0;
	case WM_LBUTTONUP:
		if (selecting && active) {
			active->selection = hit_cell(lparam);
			selecting = FALSE;
			ReleaseCapture();
			InvalidateRect(window, NULL, FALSE);
		}
		return 0;
	case WM_CHAR:
		if (active) {
#ifdef PW_MOBILE
			if (ctrl_next) {
				if (wparam >= 'a' && wparam <= 'z')
					wparam -= 'a' - 'A';
				if ((wparam >= '@' && wparam <= '_') || wparam == ' ')
					wparam &= 31;
				ctrl_next = FALSE;
				SendMessageW(touch[0], BM_SETCHECK, 0, 0);
			}
#endif
			count = session_utf8(&active->high,
				(unsigned short)(wparam == '\r' ? 0 : wparam), bytes);
			if (wparam == '\r')
				count += enter_bytes(bytes + count);
			else if (!wparam)
				bytes[count++] = 0;
			/* A high surrogate waits for its pair. */
			if (!count)
				return 0;
			if (input_bytes(bytes, count) && active->profile.protocol == PROTO_TELNET &&
			    !telnet_remote_echo(&active->transport.telnet)) {
				if (wparam == '\r') {
					bytes[0] = '\r';
					bytes[1] = '\n';
					count = 2;
				} else if (wparam < ' ' && wparam != '\b' && wparam != '\t') {
					count = 0;
				}
				term_feed(&active->terminal, bytes, count, NULL, NULL);
			}
		}
		return 0;
	case WM_GETDLGCODE:
		return DLGC_WANTALLKEYS;
	}
	return DefWindowProcW(window, message, wparam, lparam);
}

static BOOL create_session_controls(HWND window, HINSTANCE instance)
{
	static WNDCLASSW view_class;
	HMENU menu, edit, forwarding;
	HDC dc;
	TEXTMETRICW metric;
	static LOGFONTW font;
	static const WCHAR face[] = L"Courier New";
	int index;

	view_class.lpfnWndProc = view_proc;
	view_class.hInstance = instance;
	view_class.lpszClassName = L"pWhelkTerminal";
	if (!RegisterClassW(&view_class))
		return FALSE;
#ifndef PW_MOBILE
	command_bar = CommandBar_Create(instance, window, 601);
	if (!command_bar)
		return FALSE;
#endif
	status_bar = CreateStatusWindowW(WS_CHILD, L"", window, 602);
	terminal_window = CreateWindowExW(0, view_class.lpszClassName, L"", WS_CHILD,
		0, 0, 0, 0, window, NULL, instance, NULL);
	if (!status_bar || !terminal_window)
		return FALSE;
	menu = CreateMenu();
	session_menu = CreatePopupMenu();
	edit = CreatePopupMenu();
	forwarding = CreatePopupMenu();
	if (!menu || !session_menu || !edit || !forwarding)
		return FALSE;
#ifdef PW_MOBILE
	AppendMenuW(menu, MF_POPUP | MF_STRING, (UINT)session_menu, L"Session");
	AppendMenuW(menu, MF_POPUP | MF_STRING, (UINT)edit, L"Edit");
#else
	AppendMenuW(menu, MF_POPUP | MF_STRING, (UINT)session_menu, L"&Session");
	AppendMenuW(menu, MF_POPUP | MF_STRING, (UINT)edit, L"&Edit");
#endif
#ifdef PW_MOBILE
	AppendMenuW(edit, MF_POPUP | MF_STRING, (UINT)forwarding, L"&Forwarding");
#else
	AppendMenuW(menu, MF_POPUP | MF_STRING, (UINT)forwarding, L"&Forwarding");
#endif
	AppendMenuW(forwarding, MF_STRING, ID_LOCAL_FORWARD, L"&Local Forward...");
	AppendMenuW(forwarding, MF_STRING, ID_REMOTE_FORWARD, L"&Remote Forward...");
	AppendMenuW(forwarding, MF_STRING, ID_SOCKS_FORWARD, L"&SOCKS Proxy...");
	AppendMenuW(forwarding, MF_STRING, ID_FORWARD_STATUS, L"S&tatus");
	AppendMenuW(forwarding, MF_STRING, ID_STOP_FORWARD, L"Sto&p");
	AppendMenuW(session_menu, MF_STRING, ID_CONNECTIONS, L"&Connections");
	AppendMenuW(session_menu, MF_STRING, ID_DISCONNECT, L"&Disconnect");
	AppendMenuW(session_menu, MF_STRING, ID_RECONNECT, L"&Reconnect");
	AppendMenuW(session_menu, MF_STRING, ID_CLOSE_SESSION, L"C&lose Session");
	AppendMenuW(session_menu, MF_STRING, ID_SSH_FILES, L"SSH &Files...");
	AppendMenuW(session_menu, MF_STRING, ID_LOG, L"Start &Log...");
	AppendMenuW(session_menu, MF_STRING, ID_STOP_LOG, L"Stop Lo&g");
	AppendMenuW(session_menu, MF_SEPARATOR, 0, NULL);
	AppendMenuW(edit, MF_STRING, ID_COPY, L"&Copy" MENU_KEY(L"Ctrl+Shift+C"));
	AppendMenuW(edit, MF_STRING, ID_PASTE, L"&Paste" MENU_KEY(L"Ctrl+Shift+V"));
	AppendMenuW(edit, MF_STRING, ID_FIND, L"&Find..." MENU_KEY(L"Ctrl+Shift+F"));
	AppendMenuW(edit, MF_STRING, ID_FIND_PREVIOUS, L"Find Pre&vious");
	AppendMenuW(edit, MF_STRING, ID_SNIPPET_SAVE, L"Save &Snippet...");
	AppendMenuW(edit, MF_STRING, ID_SNIPPET_SEND, L"Type &Snippet...");
	AppendMenuW(edit, MF_STRING, ID_SNIPPET_DELETE, L"&Delete Snippet...");
	AppendMenuW(edit, MF_SEPARATOR, 0, NULL);
	AppendMenuW(edit, MF_STRING, ID_SCROLL_BACK, L"Page &Up" MENU_KEY(L"Shift+PgUp"));
	AppendMenuW(edit, MF_STRING, ID_SCROLL_FORWARD, L"Page &Down" MENU_KEY(L"Shift+PgDn"));
#ifdef PW_MOBILE
	{
		static const WCHAR *const key[] = {L"Ctrl", L"Esc", L"Tab", L"Left", L"Up", L"Down", L"Right"};
		command_bar = wm_bar(window, menu);
		if (!command_bar)
			return FALSE;
		for (index = 0; index < 7; ++index) {
			touch[index] = CreateWindowExW(0, L"BUTTON", key[index],
				WS_CHILD | (index ? BS_PUSHBUTTON : BS_AUTOCHECKBOX | BS_PUSHLIKE),
				0, 0, 0, 0, window, (HMENU)(TOUCH_BASE + index), instance, NULL);
			if (!touch[index])
				return FALSE;
		}
	}
	font.lfHeight = -WM_S(10);
#else
	if (!CommandBar_InsertMenubarEx(command_bar, NULL, (LPTSTR)menu, 0) ||
	    !CommandBar_AddAdornments(command_bar, 0, 0))
		return FALSE;
	font.lfHeight = -10;
#endif
	font.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
	for (index = 0; index < sizeof face / sizeof *face; ++index)
		font.lfFaceName[index] = face[index];
	terminal_font = CreateFontIndirectW(&font);
	if (!terminal_font)
		return FALSE;
	dc = GetDC(terminal_window);
	if (dc) {
		SelectObject(dc, terminal_font);
		if (GetTextMetricsW(dc, &metric)) {
			if (metric.tmAveCharWidth > 0)
				cell_width = metric.tmAveCharWidth;
			if (metric.tmHeight > 0)
				cell_height = metric.tmHeight;
		}
		ReleaseDC(terminal_window, dc);
	}
	return TRUE;
}

static void layout_controls(int width, int height)
{
	int index, top = 0;
	RECT status;
#ifndef PW_MOBILE
	top = CommandBar_Height(command_bar);
#endif

	workspace_layout(width, height);
	SendMessageW(status_bar, WM_SIZE, 0, 0);
	GetClientRect(status_bar, &status);
	height = bound(height - top - status.bottom, 1, height);
#ifdef PW_MOBILE
	height = bound(height - WM_S(24), 1, height);
	for (index = 0; index < 7; ++index) {
		/* Leave more room for Down and Right on a 240 pixel screen. */
		static const int edge[] = {0, 14, 27, 40, 54, 65, 83, 100};
		int x = width * edge[index] / 100;
		MoveWindow(touch[index], x, height,
			width * edge[index + 1] / 100 - x, WM_S(24), TRUE);
	}
#endif
	MoveWindow(terminal_window, 0, top, width, height, TRUE);
	columns = bound(cells_fit(width, cell_width), 1, TERM_COLS);
	rows = bound(cells_fit(height, cell_height), 1, TERM_ROWS);
	for (index = 0; index < SESSION_LIMIT; ++index) {
		if (sessions[index].used) {
			term_resize(&sessions[index].terminal, columns, rows);
			transport_resize(&sessions[index].transport, columns, rows);
			sessions[index].anchor = sessions[index].selection = -1;
		}
	}
	refresh();
}

static BOOL session_command(int id)
{
	if (id >= ID_SESSION_FIRST && id < ID_SESSION_FIRST + SESSION_LIMIT) {
		if (sessions[id - ID_SESSION_FIRST].used)
			show_session(&sessions[id - ID_SESSION_FIRST]);
		return TRUE;
	}
	switch (id) {
	case ID_CONNECTIONS: show_session(NULL); break;
	case ID_CLOSE_SESSION: close_session(); break;
	case ID_DISCONNECT:
		if (active) {
			transport_close(&active->transport, L"Disconnected");
			drop_paste(active);
			refresh();
		}
		break;
	case ID_RECONNECT:
		if (active) {
			transport_close(&active->transport, L"Disconnected");
			drop_paste(active);
			active->high = 0;
			++active->opened;
			if (transport_open(&active->transport, main_window, &active->profile, columns, rows)) {
				static const unsigned char reconnect_line[] = "\r\n";

				term_reconnect(&active->terminal);
				term_feed(&active->terminal, reconnect_line, sizeof reconnect_line - 1, NULL, NULL);
				active->scroll = 0;
				active->anchor = active->selection = -1;
			}
			refresh();
		}
		break;
	case ID_SSH_FILES:
		if (active && active->transport.ssh && active->transport.state == TRANSPORT_CONNECTED)
			files_window(main_window, app_instance, &active->transport.ssh);
		else
			MessageBoxW(main_window, L"Connect to an SSH server first.", L"SSH Files", MB_OK);
		break;
	case ID_LOG: start_log(); break;
	case ID_STOP_LOG: if (active) { stop_log(active); refresh(); } break;
	case ID_LOCAL_FORWARD: start_forward(FORWARD_LOCAL); break;
	case ID_REMOTE_FORWARD: start_forward(FORWARD_REMOTE); break;
	case ID_SOCKS_FORWARD: start_forward(FORWARD_SOCKS); break;
	case ID_FORWARD_STATUS:
		if (active)
			MessageBoxW(main_window, ssh_forward_status(active->transport.ssh), L"Forwarding", MB_OK);
		break;
	case ID_STOP_FORWARD:
		if (active)
			ssh_stop_forward(active->transport.ssh);
		break;
	case ID_FIND: find_text(FALSE); break;
	case ID_FIND_PREVIOUS: find_text(TRUE); break;
	case ID_SNIPPET_SAVE: snippet_save(); break;
	case ID_SNIPPET_SEND: snippet_send(); break;
	case ID_SNIPPET_DELETE: snippet_delete(); break;
	case ID_COPY: copy_selection(); break;
	case ID_PASTE: paste_selection(); break;
	case ID_SCROLL_BACK: scroll_by(rows - 1); break;
	case ID_SCROLL_FORWARD: scroll_by(1 - rows); break;
	default: return FALSE;
	}
	return TRUE;
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	int index;

	switch (message) {
	case WM_CREATE:
		main_window = window;
		app_instance = ((CREATESTRUCTW *)lparam)->hInstance;
		return 0;
#ifdef PW_MOBILE
	case WM_ACTIVATE:
	case WM_SETTINGCHANGE:
		wm_shell_msg(window, message, wparam, lparam);
		break;
#endif
	case WM_SIZE:
		if (terminal_font && LOWORD(lparam) >= 200 && HIWORD(lparam) >= 70)
			layout_controls(LOWORD(lparam), HIWORD(lparam));
		return 0;
	case WM_NOTIFY:
		if (polling_sessions || vault_options_active())
			return 0;
		if (workspace_notify(window, lparam))
			return 0;
		break;
	case WM_COMMAND:
		if (polling_sessions || vault_options_active())
			return 0;
#ifdef PW_MOBILE
		index = LOWORD(wparam) - TOUCH_BASE;
		if (active && index >= 0 && index < 7) {
			static const int arrow[] = {VK_LEFT, VK_UP, VK_DOWN, VK_RIGHT};
			SetFocus(terminal_window);
			if (!index)
				ctrl_next = SendMessageW(touch[0], BM_GETCHECK, 0, 0) == BST_CHECKED;
			else if (index <= 2)
				SendMessageW(terminal_window, WM_CHAR, index == 1 ? 27 : '\t', 0);
			else
				terminal_key(arrow[index - 3]);
			return 0;
		}
#endif
		if (session_command(LOWORD(wparam)) || workspace_command(window, wparam))
			return 0;
		break;
	case WM_CLOSE:
		if (polling_sessions || vault_options_active()) {
			close_pending = TRUE;
			return 0;
		}
		break;
	case WM_TIMER:
		if (wparam == POLL_TIMER)
			poll_sessions();
		return 0;
	case WM_DESTROY:
		KillTimer(window, POLL_TIMER);
		for (index = 0; index < SESSION_LIMIT; ++index)
			if (sessions[index].used) {
				stop_log(&sessions[index]);
				drop_paste(&sessions[index]);
				transport_close(&sessions[index].transport, L"Disconnected");
			}
		if (terminal_font)
			DeleteObject(terminal_font);
		vault_clear();
		ssh_shutdown();
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProcW(window, message, wparam, lparam);
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPWSTR arguments, int show)
{
	static WNDCLASSW window_class;
	HWND window;
	HANDLE small_icon;
	RECT area;
	MSG message;
	int result;

	(void)previous;
	(void)arguments;
	(void)show;
	window = FindWindowW(L"pWhelk", NULL);
	if (window) {
		SetForegroundWindow(window);
		return 0;
	}
#ifdef PW_MOBILE
	wm_init(instance);
#endif
	ssh_set_instance(instance);
	if (!vault_acquire()) {
		MessageBoxW(NULL, L"Could not open the pWhelk data folder.", L"pWhelk", MB_OK | MB_ICONEXCLAMATION);
		return 1;
	}
	window_class.lpfnWndProc = window_proc;
	window_class.hInstance = instance;
	window_class.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
	window_class.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
	window_class.lpszClassName = L"pWhelk";
	if (!RegisterClassW(&window_class)) {
		vault_release();
		return 1;
	}
	if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &area, 0)) {
		area.left = area.top = 0;
		area.right = GetSystemMetrics(SM_CXSCREEN);
		area.bottom = GetSystemMetrics(SM_CYSCREEN) - 26;
	}
	window = CreateWindowExW(0, L"pWhelk", L"pWhelk",
		WS_CLIPCHILDREN,
		area.left, area.top, area.right - area.left, area.bottom - area.top,
		NULL, NULL, instance, NULL);
	if (!window) {
		vault_release();
		return 1;
	}
	small_icon = LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON, 16, 16, 0);
	if (small_icon)
		SendMessageW(window, WM_SETICON, ICON_SMALL, (LPARAM)small_icon);
	if (vault_exists()) {
		ShowWindow(window, SW_SHOW);
		SetForegroundWindow(window);
		if (!vault_startup(window) || close_pending) {
			SendMessageW(window, WM_CLOSE, 0, 0);
			vault_release();
			return 0;
		}
	} else {
		vault_warn_missing(window);
	}
	if (!workspace_create(window, instance, open_profile) || !create_session_controls(window, instance) ||
	    !SetTimer(window, POLL_TIMER, 40, NULL)) {
		SendMessageW(window, WM_CLOSE, 0, 0);
		vault_release();
		return 1;
	}
	GetClientRect(window, &area);
	layout_controls(area.right, area.bottom);
	show_session(NULL);
	ShowWindow(window, SW_SHOW);
	SetForegroundWindow(window);
	while ((result = GetMessageW(&message, NULL, 0, 0)) > 0) {
		if (active && message.hwnd == terminal_window) {
			if (message.message == WM_KEYDOWN && terminal_key(message.wParam))
				continue;
			if (message.message != WM_SYSKEYDOWN && message.message != WM_SYSKEYUP) {
				TranslateMessage(&message);
				DispatchMessageW(&message);
				continue;
			}
		}
		if (!active && workspace_key(window, &message))
			continue;
		if (!IsDialogMessageW(window, &message)) {
			TranslateMessage(&message);
			DispatchMessageW(&message);
		}
	}
	vault_release();
	return result < 0 ? 1 : (int)message.wParam;
}
