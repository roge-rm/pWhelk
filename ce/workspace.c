#include <windows.h>
#include <commctrl.h>
#include "workspace.h"
#include "profile_share.h"
#include "route.h"
#include "ssh/dialog.h"
#include "vault.h"
#include "vault-ui.h"
#include "pwhelk-version.h"

enum {
	ID_NEW = 200, ID_EDIT, ID_CONNECT_PROFILE, ID_DELETE, ID_QUICK,
	ID_ALL, ID_RECENT, ID_EXIT, ID_ABOUT, ID_GROUP, ID_LIST,
	ID_NAME, ID_TYPE, ID_HOST, ID_PORT, ID_FOLDER, ID_USER,
	ID_LINE_ENDING, ID_DIAL, ID_OPTIONS, ID_MOVE_UP, ID_MOVE_DOWN, ID_IMPORT, ID_EXPORT, ID_ROUTE,
	ID_PASSPHRASE
};

/* Six digits, for 115200 baud. */
#define PORT_TEXT 7

static const WCHAR *const slot_names[] = {L"\\pWhelk\\profiles.a", L"\\pWhelk\\profiles.b"};
static const WCHAR *const protocols[] = {L"Telnet", L"Raw TCP", L"SSH", L"Serial"};
static const WCHAR *const endings[] = {L"CRLF", L"CR", L"LF"};
static HINSTANCE app;
static HWND bar, status, group, list;
static WNDPROC list_proc;
static POINT press;
static BOOL holding;
static Profiles profiles, slots[2];
static int active_slot = -1;
/* Slots that exist but can't be used; each is copied aside before a write. */
static int bad_slot[2];
static BOOL (*connect_profile)(const Profile *);
static Profile editing;
static BOOL quick, options;
static HWND fields[8], labels[8], options_button, okay, cancel;

static void copy_bytes(void *dest, const void *source, unsigned count)
{
	unsigned char *out = dest;
	const unsigned char *in = source;

	while (count--)
		*out++ = *in++;
}

static BOOL equal_text(const WCHAR *first, const WCHAR *second)
{
	while (*first && *first == *second) {
		++first;
		++second;
	}
	return *first == *second;
}

static void load_profiles(void)
{
	DWORD bytes, error;
	int i, found[2];

	profiles_defaults(&profiles);
	for (i = 0; i < 2; ++i) {
		if (vault_read(slot_names[i], &slots[i], sizeof slots[i], &bytes)) {
			found[i] = bytes == sizeof slots[i] ? 1 : -1;
		} else {
			error = GetLastError();
			found[i] = error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : -1;
		}
	}
	active_slot = profiles_slots(slots, found, bad_slot);
	if (active_slot >= 0)
		copy_bytes(&profiles, &slots[active_slot], sizeof profiles);
}

static BOOL set_aside(int slot)
{
	if (!bad_slot[slot])
		return TRUE;
	if (!vault_set_aside(slot_names[slot]))
		return FALSE;
	bad_slot[slot] = 0;
	return TRUE;
}

/* FALSE leaves the app closed; nothing unreadable has been written over. */
static BOOL open_profiles(HWND window)
{
	for (;;) {
		load_profiles();
		if (active_slot >= 0) {
			if (bad_slot[0] || bad_slot[1])
				MessageBoxW(window, L"One connections file could not be read, so the list may be out of date. "
				    L"It is copied aside before it is replaced.", L"pWhelk", MB_OK | MB_ICONEXCLAMATION);
			return TRUE;
		}
		if (!bad_slot[0] && !bad_slot[1])
			return TRUE;
		if (MessageBoxW(window, L"The saved connections could not be read. Try again?", L"pWhelk",
		                MB_RETRYCANCEL | MB_ICONEXCLAMATION) == IDRETRY)
			continue;
		if (MessageBoxW(window, L"Start with an empty list? The unreadable files are copied aside first.",
		                L"pWhelk", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
			return FALSE;
		if (set_aside(0) && set_aside(1)) {
			/* Both are copied, so the next start won't ask again. */
			vault_delete(slot_names[0]);
			vault_delete(slot_names[1]);
			return TRUE;
		}
		MessageBoxW(window, L"Could not copy the unreadable files.", L"pWhelk", MB_OK | MB_ICONEXCLAMATION);
	}
}

static BOOL save_profiles(HWND window)
{
	int slot = active_slot == 0 ? 1 : 0;

	++profiles.generation;
	profiles_seal(&profiles);
	/* The previous generation stays in the other slot until this write is complete. */
	if (set_aside(slot) &&
	    vault_write(slot_names[slot], &profiles, sizeof profiles, CREATE_ALWAYS)) {
		active_slot = slot;
		return TRUE;
	}
	--profiles.generation;
	profiles_seal(&profiles);
	MessageBoxW(window, L"Could not save connections.", L"pWhelk", MB_OK | MB_ICONEXCLAMATION);
	return FALSE;
}

static int selected_profile(void)
{
	int row = SendMessageW(list, LVM_GETNEXTITEM, (WPARAM)-1, LVNI_SELECTED);
	LVITEMW item;

	if (row < 0)
		return -1;
	item.mask = LVIF_PARAM;
	item.iItem = row;
	item.iSubItem = 0;
	if (!SendMessageW(list, LVM_GETITEMW, 0, (LPARAM)&item))
		return -1;
	return (int)item.lParam;
}

static void refresh_list(int select)
{
	int view = SendMessageW(group, LB_GETCURSEL, 0, 0);
	int row = 0;
	unsigned i, index;
	LVITEMW cell;
	WCHAR count[32], current[PROFILE_GROUP];
	const Profile *item;

	if (view >= 2)
		SendMessageW(group, LB_GETTEXT, view, (LPARAM)current);
	SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
	for (i = 0; i < profiles.count; ++i) {
		if (view == VIEW_RECENT && !profiles.recent[i])
			break;
		index = view == VIEW_RECENT ? profiles.recent[i] - 1 : i;
		item = &profiles.items[index];
		if (view >= 2 && !equal_text(item->group, current))
			continue;
		cell.mask = LVIF_TEXT | LVIF_PARAM;
		cell.iItem = row;
		cell.iSubItem = 0;
		cell.pszText = (WCHAR *)item->name;
		cell.lParam = index;
		if (SendMessageW(list, LVM_INSERTITEMW, 0, (LPARAM)&cell) < 0)
			break;
		cell.iSubItem = 1;
		cell.pszText = (WCHAR *)protocols[item->protocol];
		SendMessageW(list, LVM_SETITEMTEXTW, row, (LPARAM)&cell);
		cell.iSubItem = 2;
		cell.pszText = (WCHAR *)item->host;
		SendMessageW(list, LVM_SETITEMTEXTW, row, (LPARAM)&cell);
		if (select == (int)index || (select < 0 && row == 0)) {
			cell.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
			cell.state = cell.stateMask;
			SendMessageW(list, LVM_SETITEMSTATE, row, (LPARAM)&cell);
		}
		++row;
	}
	wsprintfW(count, L"%d connection%s", row, row == 1 ? L"" : L"s");
	SendMessageW(status, SB_SETTEXTW, 0, (LPARAM)L"Ready");
	SendMessageW(status, SB_SETTEXTW, 1, (LPARAM)count);
}

static void refresh_groups(void)
{
	unsigned i;
	int row, count;
	WCHAR previous[PROFILE_GROUP];
	const WCHAR *name;

	SendMessageW(group, LB_RESETCONTENT, 0, 0);
	SendMessageW(group, LB_ADDSTRING, 0, (LPARAM)L"All");
	SendMessageW(group, LB_ADDSTRING, 0, (LPARAM)L"Recent");
	for (i = 0; i < profiles.count; ++i) {
		name = profiles.items[i].group;
		if (!*name)
			continue;
		count = SendMessageW(group, LB_GETCOUNT, 0, 0);
		for (row = 2; row < count; ++row) {
			SendMessageW(group, LB_GETTEXT, row, (LPARAM)previous);
			if (equal_text(name, previous))
				break;
		}
		if (row == count)
			SendMessageW(group, LB_ADDSTRING, 0, (LPARAM)name);
	}
	SendMessageW(group, LB_SETCURSEL, profiles.view, 0);
}

static HWND make_control(HWND window, LPCWSTR type, LPCWSTR text, DWORD style,
                         int id, int left, int top, int width, int height)
{
	return CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style,
	                       left, top, width, height, window, (HMENU)id, app, NULL);
}

static void fill_combo(HWND control, const WCHAR *const *items, int count, int index)
{
	int i;

	for (i = 0; i < count; ++i)
		SendMessageW(control, CB_ADDSTRING, 0, (LPARAM)items[i]);
	SendMessageW(control, CB_SETCURSEL, index, 0);
}

static void editor_page(BOOL show_options)
{
	int i;
	int protocol = SendMessageW(fields[1], CB_GETCURSEL, 0, 0);
	BOOL ssh = protocol == PROTO_SSH;
	BOOL serial = protocol == PROTO_SERIAL;
	BOOL show;

	options = show_options;
	SetWindowTextW(labels[2], serial ? L"&COM port" : L"&Host");
	SetWindowTextW(labels[3], serial ? L"&Baud" : L"&Port");
	for (i = 0; i < 8; ++i) {
		show = show_options ? (i == 7 && !serial) || (i == 6 && !ssh) : i < 6 && (!quick || (i >= 1 && (i <= 3 || i == 5))) &&
		                                  (i != 5 || ssh);
		ShowWindow(fields[i], show ? SW_SHOW : SW_HIDE);
		ShowWindow(labels[i], show ? SW_SHOW : SW_HIDE);
	}
	SetWindowTextW(options_button, options ? L"&Connection..." : L"&Options...");
}

static BOOL read_editor(HWND dialog)
{
	WCHAR port[PORT_TEXT];
	unsigned long number = 0;
	const WCHAR *text;
	int protocol, ending;

	protocol = SendMessageW(fields[1], CB_GETCURSEL, 0, 0);
	ending = SendMessageW(fields[6], CB_GETCURSEL, 0, 0);
	GetWindowTextW(fields[3], port, PORT_TEXT);
	for (text = port; *text >= L'0' && *text <= L'9'; ++text)
		number = number * 10 + *text - L'0';
	if (protocol == PROTO_SERIAL)
		number = profile_baud_port(number);
	GetWindowTextW(fields[2], editing.host, PROFILE_HOST);
	GetWindowTextW(fields[0], editing.name, PROFILE_NAME);
	if (!editing.host[0] || (!quick && !editing.name[0]) || *text ||
	    !number || number > 65535 || protocol < 0 || ending < 0) {
		MessageBoxW(dialog, protocol == PROTO_SERIAL ? L"Enter a COM port and a baud rate up to 57600, or 115200. Saved connections need a name." :
		    L"Enter a host and a port from 1 to 65535. Saved connections need a name.",
		            L"pWhelk", MB_OK | MB_ICONEXCLAMATION);
		editor_page(FALSE);
		return FALSE;
	}
	editing.port = (unsigned short)number;
	editing.protocol = (unsigned short)protocol;
	editing.line_ending = (unsigned short)ending;
	GetWindowTextW(fields[4], editing.group, PROFILE_GROUP);
	GetWindowTextW(fields[5], editing.user, PROFILE_USER);
	GetWindowTextW(fields[7], editing.dial, PROFILE_DIAL);
	return TRUE;
}

static BOOL CALLBACK editor(HWND dialog, UINT msg, WPARAM wparam, LPARAM lparam)
{
	static const WCHAR *const titles[] = {
		L"&Name", L"&Type", L"&Host", L"&Port", L"&Group", L"&User", L"&Line ending", L"&Dial entry"
	};
	static const int ids[] = {
		ID_NAME, ID_TYPE, ID_HOST, ID_PORT, ID_FOLDER, ID_USER, ID_LINE_ENDING, ID_DIAL
	};
	int limits[] = {PROFILE_NAME, 0, PROFILE_HOST, PORT_TEXT, PROFILE_GROUP, PROFILE_USER, 0, PROFILE_DIAL};
	WCHAR port[PORT_TEXT];
	const WCHAR *values[8];
	int i, y, type;
	BOOL combo;

	switch (msg) {
	case WM_INITDIALOG:
		SetWindowTextW(dialog, (LPCWSTR)lparam);
		wsprintfW(port, L"%lu", editing.protocol == PROTO_SERIAL ? profile_baud(editing.port) :
			(unsigned long)editing.port);
		values[0] = editing.name;
		values[2] = editing.host;
		values[3] = port;
		values[4] = editing.group;
		values[5] = editing.user;
		values[7] = editing.dial;
		for (i = 0; i < 8; ++i) {
			y = 5 + (i < 6 ? i : i - 6) * 21;
			combo = !limits[i];
			labels[i] = make_control(dialog, L"STATIC", titles[i], 0, 0, 9, y + 3, 78, 17);
			fields[i] = make_control(dialog, combo ? L"COMBOBOX" : L"EDIT",
				combo ? L"" : values[i],
				WS_TABSTOP | (combo ? CBS_DROPDOWNLIST | WS_VSCROLL : WS_BORDER | ES_AUTOHSCROLL),
				ids[i], 92, y, 190, combo ? 78 : 20);
			if (!labels[i] || !fields[i]) {
				EndDialog(dialog, IDCANCEL);
				return FALSE;
			}
			if (!combo)
				SendMessageW(fields[i], EM_LIMITTEXT, limits[i] - 1, 0);
		}
		fill_combo(fields[1], protocols, 4, editing.protocol);
		fill_combo(fields[6], endings, 3, editing.line_ending);
		options_button = make_control(dialog, L"BUTTON", L"&Options...", WS_TABSTOP, ID_OPTIONS, 9, 139, 90, 22);
		okay = make_control(dialog, L"BUTTON", quick ? L"Connect" : L"OK",
		                    WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, 132, 139, 70, 22);
		cancel = make_control(dialog, L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL, 212, 139, 70, 22);
		if (!options_button || !okay || !cancel) {
			EndDialog(dialog, IDCANCEL);
			return FALSE;
		}
		ShowWindow(options_button, quick ? SW_HIDE : SW_SHOW);
		editor_page(FALSE);
		SetFocus(fields[quick ? 2 : 0]);
		return FALSE;
	case WM_COMMAND:
		switch (LOWORD(wparam)) {
		case ID_OPTIONS:
			editor_page(!options);
			SetFocus(fields[options ? (SendMessageW(fields[1], CB_GETCURSEL, 0, 0) == PROTO_SSH ? 7 : 6) : 0]);
			return TRUE;
		case ID_TYPE:
			if (HIWORD(wparam) == CBN_SELCHANGE) {
				type = SendMessageW(fields[1], CB_GETCURSEL, 0, 0);
				GetWindowTextW(fields[3], port, PORT_TEXT);
				if (type == PROTO_SERIAL) {
					SetWindowTextW(fields[3], L"9600");
					GetWindowTextW(fields[2], editing.host, PROFILE_HOST);
					if (!editing.host[0])
						SetWindowTextW(fields[2], L"COM1:");
				} else if (!port[0] || equal_text(port, L"22") || equal_text(port, L"23") ||
				    equal_text(port, L"9600") || equal_text(port, L"115200"))
					SetWindowTextW(fields[3], type == PROTO_SSH ? L"22" : L"23");
				editor_page(FALSE);
			}
			return TRUE;
		case IDOK:
			if (read_editor(dialog))
				EndDialog(dialog, IDOK);
			return TRUE;
		case IDCANCEL:
			EndDialog(dialog, IDCANCEL);
			return TRUE;
		}
		break;
	}
	return FALSE;
}

static BOOL edit_profile(HWND window, int index, BOOL is_quick)
{
	static DWORD layout[8];
	DLGTEMPLATE *dialog = (DLGTEMPLATE *)layout;
	const WCHAR *title;
	unsigned i;
	unsigned char *bytes = (unsigned char *)&editing;

	quick = is_quick;
	if (index >= 0)
		copy_bytes(&editing, &profiles.items[index], sizeof editing);
	else if (index == -1) {
		for (i = 0; i < sizeof editing; ++i)
			bytes[i] = 0;
		editing.port = 23;
	}
	dialog->style = WS_POPUP | WS_VISIBLE | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
	dialog->cx = 195;
	dialog->cy = 114;
	title = quick ? L"Quick Connect" : index < 0 ? L"New Connection" : L"Connection Properties";
	return DialogBoxIndirectParamW(app, dialog, window, editor, (LPARAM)title) == IDOK;
}

static void connect_selected(HWND window)
{
	int index = selected_profile();

	if (index < 0)
		return;
	if (connect_profile(&profiles.items[index])) {
		profiles_recent(&profiles, index);
		save_profiles(window);
	}
}

static void select_view(HWND window, int view)
{
	SendMessageW(group, LB_SETCURSEL, view, 0);
	refresh_list(-1);
	if (profiles.view != view) {
		profiles.view = (unsigned short)view;
		save_profiles(window);
	}
}

static void share_profile(HWND window, int index, BOOL importing)
{
	WCHAR path[MAX_PATH] = L"\\My Documents\\connection.pwh";
	ProfileShare share;
	Profile item;
	HANDLE file;
	DWORD count;
	BOOL good;
	LPCWSTR title = importing ? L"Import Connection" : L"Export Connection";

	if ((!importing && index < 0) || (importing && profiles.count == PROFILE_LIMIT)) {
		MessageBoxW(window, importing ? L"The connection list is full." : L"Select a connection.", title, MB_OK);
		return;
	}
	if (!ssh_prompt(window, title, importing ? L"Connection file" : L"New connection file",
	    FALSE, path, MAX_PATH) || !path[0])
		return;
	if (importing) {
		file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
		if (file == INVALID_HANDLE_VALUE) {
			MessageBoxW(window, L"Could not open the connection file.", title, MB_OK);
			return;
		}
		good = GetFileSize(file, NULL) == sizeof share && ReadFile(file, &share, sizeof share, &count, NULL) &&
			count == sizeof share && profile_import(&item, &share);
		CloseHandle(file);
		if (!good) {
			MessageBoxW(window, L"Invalid connection file.", title, MB_OK);
			return;
		}
		copy_bytes(&editing, &item, sizeof editing);
		if (!edit_profile(window, -2, FALSE))
			return;
		index = profiles.count++;
		copy_bytes(&profiles.items[index], &editing, sizeof editing);
		if (!save_profiles(window)) {
			--profiles.count;
			profiles_seal(&profiles);
			return;
		}
		refresh_groups();
		refresh_list(index);
	} else {
		profile_export(&share, &profiles.items[index]);
		file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
		if (file != INVALID_HANDLE_VALUE) {
			good = WriteFile(file, &share, sizeof share, &count, NULL) &&
				count == sizeof share && FlushFileBuffers(file);
			CloseHandle(file);
			if (good)
				return;
			DeleteFileW(path);
		}
		MessageBoxW(window, L"Could not create a new connection file.", title, MB_OK);
	}
}

BOOL workspace_command(HWND window, WPARAM command)
{
	int index = selected_profile();

	switch (LOWORD(command)) {
	case ID_NEW:
		if (profiles.count == PROFILE_LIMIT) {
			MessageBoxW(window, L"The connection list is full.", L"pWhelk", MB_OK);
			return TRUE;
		}
		if (!edit_profile(window, -1, FALSE))
			return TRUE;
		index = profiles.count++;
		break;
	case ID_EDIT:
		if (index < 0 || !edit_profile(window, index, FALSE))
			return TRUE;
		break;
	case ID_CONNECT_PROFILE:
		connect_selected(window);
		return TRUE;
	case ID_DELETE:
		if (index >= 0 && MessageBoxW(window, L"Delete this connection?", L"pWhelk",
		                               MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
			profiles_delete(&profiles, index);
			save_profiles(window);
			refresh_groups();
			refresh_list(-1);
		}
		return TRUE;
	case ID_MOVE_UP:
	case ID_MOVE_DOWN:
		if (index >= 0) {
			int next = index + (LOWORD(command) == ID_MOVE_UP ? -1 : 1);
			if (next >= 0 && next < profiles.count) {
				profiles_move(&profiles, index, next);
				save_profiles(window);
				refresh_list(next);
			}
		}
		return TRUE;
	case ID_ROUTE:
		route_edit(window, index < 0 ? NULL : &profiles.items[index]);
		return TRUE;
	case ID_IMPORT:
	case ID_EXPORT:
		share_profile(window, index, LOWORD(command) == ID_IMPORT);
		return TRUE;
	case ID_QUICK:
		if (edit_profile(window, -1, TRUE))
			connect_profile(&editing);
		return TRUE;
	case ID_ALL:
		select_view(window, VIEW_ALL);
		return TRUE;
	case ID_RECENT:
		select_view(window, VIEW_RECENT);
		return TRUE;
	case ID_EXIT:
		SendMessageW(window, WM_CLOSE, 0, 0);
		return TRUE;
	case ID_PASSPHRASE:
		vault_options(window);
		return TRUE;
	case ID_ABOUT:
		MessageBoxW(window, L"pWhelk " PWHELK_VERSION L"\r\nWindows CE 2.0, HP 360LX", L"About pWhelk", MB_OK);
		return TRUE;
	case ID_GROUP:
		if (HIWORD(command) == LBN_SELCHANGE) {
			int view = SendMessageW(group, LB_GETCURSEL, 0, 0);
			if (view == VIEW_ALL || view == VIEW_RECENT)
				select_view(window, view);
			else
				refresh_list(-1);
		}
		return TRUE;
	default:
		return FALSE;
	}

	copy_bytes(&profiles.items[index], &editing, sizeof editing);
	save_profiles(window);
	refresh_groups();
	refresh_list(index);
	return TRUE;
}

static void context_menu(POINT position)
{
	HMENU menu;
	int flags = selected_profile() < 0 ? MF_GRAYED : MF_ENABLED;
	HWND owner = GetParent(list);

	menu = CreatePopupMenu();
	if (!menu)
		return;
	AppendMenuW(menu, MF_STRING | flags, ID_CONNECT_PROFILE, L"&Connect");
	AppendMenuW(menu, MF_STRING | flags, ID_EDIT, L"&Properties...");
	AppendMenuW(menu, MF_STRING | flags, ID_DELETE, L"&Delete");
	ClientToScreen(list, &position);
	TrackPopupMenuEx(menu, TPM_LEFTALIGN | TPM_TOPALIGN, position.x, position.y, owner, NULL);
	DestroyMenu(menu);
}

static void cancel_hold(HWND window)
{
	if (holding) {
		holding = FALSE;
		KillTimer(window, 1);
	}
}

static LRESULT CALLBACK connection_list(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
	POINT point;

	point.x = (short)LOWORD(lparam);
	point.y = (short)HIWORD(lparam);
	switch (message) {
	case WM_LBUTTONDOWN:
		cancel_hold(window);
		press = point;
		holding = SetTimer(window, 1, 650, NULL) != 0;
		break;
	case WM_MOUSEMOVE:
		if (point.x < press.x - 5 || point.x > press.x + 5 ||
		    point.y < press.y - 5 || point.y > press.y + 5)
			cancel_hold(window);
		break;
	case WM_LBUTTONUP:
	case WM_LBUTTONDBLCLK:
	case WM_CANCELMODE:
	case WM_KILLFOCUS:
	case WM_DESTROY:
		cancel_hold(window);
		break;
	case WM_TIMER:
		if (wparam == 1 && holding) {
			cancel_hold(window);
			ReleaseCapture();
			context_menu(press);
			return 0;
		}
		break;
	case WM_RBUTTONUP:
		context_menu(point);
		return 0;
	}
	return CallWindowProcW(list_proc, window, message, wparam, lparam);
}

BOOL workspace_notify(HWND window, LPARAM notification)
{
	const NMHDR *notice = (const NMHDR *)notification;

	if (notice->hwndFrom == list && notice->code == NM_DBLCLK) {
		connect_selected(window);
		return TRUE;
	}
	return FALSE;
}

BOOL workspace_key(HWND window, const MSG *message)
{
	if (!IsWindowVisible(list) || message->message != WM_KEYDOWN)
		return FALSE;
	if (GetKeyState(VK_CONTROL) < 0) {
		if (message->wParam == 'N')
			return workspace_command(window, ID_NEW);
		if (message->wParam == 'L')
			return workspace_command(window, ID_QUICK);
	}
	if (message->hwnd == list && message->wParam == VK_F10 && GetKeyState(VK_SHIFT) < 0) {
		POINT point;
		point.x = 8;
		point.y = 24;
		context_menu(point);
		return TRUE;
	}
	if (message->hwnd == list && message->wParam == VK_RETURN) {
		connect_selected(window);
		return TRUE;
	}
	if (message->hwnd == group && message->wParam == VK_RETURN) {
		SetFocus(list);
		return TRUE;
	}
	return FALSE;
}

static HMENU sessions_menu;

HMENU workspace_session_menu(void)
{
	return sessions_menu;
}

static HMENU make_menu(void)
{
	HMENU menu = CreateMenu();
	HMENU file = CreatePopupMenu(), connection = CreatePopupMenu();
	HMENU view = CreatePopupMenu(), help = CreatePopupMenu();

	AppendMenuW(file, MF_STRING, ID_NEW, L"&New Connection...\tCtrl+N");
	AppendMenuW(file, MF_STRING, ID_QUICK, L"&Quick Connect...\tCtrl+L");
	AppendMenuW(file, MF_STRING, ID_IMPORT, L"&Import Connection...");
	AppendMenuW(file, MF_STRING, ID_EXPORT, L"&Export Connection...");
	AppendMenuW(file, MF_SEPARATOR, 0, NULL);
	AppendMenuW(file, MF_STRING, ID_PASSPHRASE, L"&Passphrase...");
	AppendMenuW(file, MF_STRING, ID_EXIT, L"E&xit");
	AppendMenuW(connection, MF_STRING, ID_CONNECT_PROFILE, L"&Connect");
	AppendMenuW(connection, MF_STRING, ID_EDIT, L"&Properties...");
	AppendMenuW(connection, MF_STRING, ID_ROUTE, L"SSH &Route...");
	AppendMenuW(connection, MF_STRING, ID_DELETE, L"&Delete");
	AppendMenuW(connection, MF_SEPARATOR, 0, NULL);
	AppendMenuW(connection, MF_STRING, ID_MOVE_UP, L"Move &Up");
	AppendMenuW(connection, MF_STRING, ID_MOVE_DOWN, L"Move Dow&n");
	AppendMenuW(view, MF_STRING, ID_ALL, L"&All");
	AppendMenuW(view, MF_STRING, ID_RECENT, L"&Recent");
	AppendMenuW(help, MF_STRING, ID_ABOUT, L"&About pWhelk");
	AppendMenuW(menu, MF_POPUP, (UINT)file, L"&File");
	AppendMenuW(menu, MF_POPUP, (UINT)connection, L"&Connection");
	AppendMenuW(menu, MF_POPUP, (UINT)view, L"&View");
	sessions_menu = CreatePopupMenu();
	AppendMenuW(menu, MF_POPUP, (UINT)sessions_menu, L"&Sessions");
	AppendMenuW(menu, MF_POPUP, (UINT)help, L"&Help");
	return menu;
}

BOOL workspace_create(HWND window, HINSTANCE instance, BOOL (*open_profile)(const Profile *))
{
	static const WCHAR *const headers[] = {L"Name", L"Type", L"Host"};
	static const int widths[] = {180, 65, 220};
	static const int commands[] = {ID_NEW, ID_EDIT, ID_CONNECT_PROFILE};
	static TBBUTTON buttons[3];
	static LVCOLUMNW column;
	int i, bitmap;

	app = instance;
	connect_profile = open_profile;
	if (!open_profiles(window))
		return FALSE;
	InitCommonControls();
	bar = CommandBar_Create(app, window, 190);
	status = CreateStatusWindowW(WS_CHILD | WS_VISIBLE, L"", window, 191);
	group = make_control(window, L"LISTBOX", L"", WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY,
	                     ID_GROUP, 0, 0, 0, 0);
	list = make_control(window, WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT |
	                    LVS_SINGLESEL | LVS_SHOWSELALWAYS, ID_LIST, 0, 0, 0, 0);
	if (!bar || !status || !group || !list)
		return FALSE;
	list_proc = (WNDPROC)SetWindowLongW(list, GWL_WNDPROC, (LONG)connection_list);
	if (!CommandBar_InsertMenubarEx(bar, NULL, (LPTSTR)make_menu(), 0))
		return FALSE;
	bitmap = CommandBar_AddBitmap(bar, app, 101, 4, 16, 16);
	if (bitmap >= 0) {
		for (i = 0; i < 3; ++i) {
			buttons[i].iBitmap = bitmap + i;
			buttons[i].idCommand = commands[i];
			buttons[i].fsState = TBSTATE_ENABLED;
			buttons[i].fsStyle = TBSTYLE_BUTTON;
		}
		CommandBar_AddButtons(bar, 3, buttons);
	}
	if (!CommandBar_AddAdornments(bar, 0, 0))
		return FALSE;
	SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT);
	for (i = 0; i < 3; ++i) {
		column.mask = LVCF_TEXT | LVCF_WIDTH;
		column.pszText = (WCHAR *)headers[i];
		column.cx = widths[i];
		SendMessageW(list, LVM_INSERTCOLUMNW, i, (LPARAM)&column);
	}
	refresh_groups();
	refresh_list(-1);
	return TRUE;
}

void workspace_layout(int width, int height)
{
	int top, bottom, parts[2];
	RECT size;

	top = CommandBar_Height(bar);
	SendMessageW(status, WM_SIZE, 0, 0);
	GetClientRect(status, &size);
	bottom = height - size.bottom;
	parts[0] = width - (width >> 2);
	parts[1] = -1;
	SendMessageW(status, SB_SETPARTS, 2, (LPARAM)parts);
	MoveWindow(group, 0, top, 111, bottom - top, TRUE);
	MoveWindow(list, 112, top, width - 112, bottom - top, TRUE);
}

void workspace_show(BOOL show)
{
	int command = show ? SW_SHOW : SW_HIDE;

	CommandBar_Show(bar, show);
	ShowWindow(status, command);
	ShowWindow(group, command);
	ShowWindow(list, command);
	if (show) {
		refresh_list(selected_profile());
		SetFocus(list);
	}
}
