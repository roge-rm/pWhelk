#ifdef PW_MOBILE
#include "../mobile.h"
#endif
#include <windows.h>
#include "client.h"
#include "dialog.h"

enum { PATH_FIELD = 700, FILE_LIST, STATUS, OPEN_FOLDER, DOWNLOAD_FILE, UPLOAD_FILE };
typedef struct {
	HINSTANCE instance;
	SshClient **slot, *original;
	/* The folder listed, and the one being opened if any. */
	WCHAR directory[256], opening[256];
} FileWindow;

static FileWindow *current;

static SshClient *client_at_window(void)
{
	return *current->slot == current->original ? current->original : NULL;
}

static HWND control(HWND dialog, LPCWSTR kind, LPCWSTR text, DWORD style, int id,
                    int x, int y, int width, int height)
{
	return CreateWindowExW(0, kind, text, WS_CHILD | WS_VISIBLE | style, x, y, width, height,
		dialog, (HMENU)id, current->instance, NULL);
}

static BOOL append_text(WCHAR *dest, LPCWSTR text, int *length, int capacity)
{
	while (*text && *length + 1 < capacity)
		dest[(*length)++] = *text++;
	dest[*length] = 0;
	return !*text;
}

static BOOL selected_path(HWND dialog, WCHAR *path, WCHAR *name)
{
	HWND list = GetDlgItem(dialog, FILE_LIST);
	int selection = SendMessageW(list, LB_GETCURSEL, 0, 0);
	int size = 0;

	if (selection < 0 || SendMessageW(list, LB_GETTEXTLEN, selection, 0) >= 256)
		return FALSE;
	if (SendMessageW(list, LB_GETTEXT, selection, (LPARAM)name) <= 0)
		return FALSE;
	return append_text(path, current->directory, &size, 256) &&
		(path[size - 1] == '/' || append_text(path, L"/", &size, 256)) &&
		append_text(path, name, &size, 256);
}

/* Moves to the folder that was being opened if it could be read. */
static void finish_opening(HWND dialog, SshClient *ssh)
{
	int size = 0;

	if (!current->opening[0] || (ssh && ssh_files_busy(ssh)))
		return;
	if (ssh && ssh_files_opened(ssh)) {
		append_text(current->directory, current->opening, &size, 256);
		/* Leave a path that's being typed alone. */
		if (!SendMessageW(GetDlgItem(dialog, PATH_FIELD), EM_GETMODIFY, 0, 0))
			SetWindowTextW(GetDlgItem(dialog, PATH_FIELD), current->directory);
	}
	current->opening[0] = 0;
}

static void operation(HWND dialog, int id)
{
	SshClient *ssh = client_at_window();
	WCHAR local[MAX_PATH] = L"\\My Documents\\";
	WCHAR path[256], name[256] = L"";
	int size = 0, action = SSH_FILES_BROWSE;
	WCHAR *p;

	if (!ssh || ssh_files_busy(ssh))
		return;
	finish_opening(dialog, ssh);
	if (id == OPEN_FOLDER) {
		GetWindowTextW(GetDlgItem(dialog, PATH_FIELD), path, 256);
		if (!path[0])
			return;
	} else if (id == FILE_LIST || id == DOWNLOAD_FILE) {
		if (!selected_path(dialog, path, name))
			return;
		if (id == DOWNLOAD_FILE) {
			for (p = name; *p && *p != ':' && *p != '*' && *p != '?' && *p != '"' &&
			     *p != '<' && *p != '>' && *p != '|'; ++p)
				;
			if (!*p && p != name && p[-1] != ' ' && p[-1] != '.') {
				while (local[size])
					++size;
				append_text(local, name, &size, MAX_PATH);
			}
			if (!ssh_prompt(dialog, L"Download", L"New local file", FALSE, local, MAX_PATH) || !local[0])
				return;
			action = SSH_FILES_DOWNLOAD;
		}
	} else {
		if (!ssh_prompt(dialog, L"Upload", L"Local file", FALSE, local, MAX_PATH) || !local[0])
			return;
		size = 0;
		if (!append_text(path, current->directory, &size, 256) ||
		    (path[size - 1] != '/' && !append_text(path, L"/", &size, 256)))
			return;
		if (!ssh_prompt(dialog, L"Upload", L"New remote file", FALSE, path, 256) || !path[0])
			return;
		action = SSH_FILES_UPLOAD;
	}
	ssh = client_at_window();
	if (!ssh)
		return;
	if (!ssh_files_start(ssh, action, local, path, GetDlgItem(dialog, FILE_LIST)))
		SetWindowTextW(GetDlgItem(dialog, STATUS), L"Could not start file operation");
	else if (action == SSH_FILES_BROWSE) {
		size = 0;
		append_text(current->opening, path, &size, 256);
		SendMessageW(GetDlgItem(dialog, PATH_FIELD), EM_SETMODIFY, FALSE, 0);
	}
}

#ifdef PW_MOBILE
static void file_layout(HWND d)
{
	RECT r;
	int m = WM_S(4), h = WM_S(24), y = h + 2*m, list;
	GetClientRect(d, &r);
	r.right -= GetSystemMetrics(SM_CXVSCROLL);
	list = r.bottom - 3*h - 6*m;
	if (list < WM_S(64))
		list = WM_S(64);
	MoveWindow(GetDlgItem(d, PATH_FIELD), m, m, r.right - WM_S(54) - 3*m, h, TRUE);
	MoveWindow(GetDlgItem(d, OPEN_FOLDER), r.right - WM_S(54) - m, m, WM_S(54), h, TRUE);
	MoveWindow(GetDlgItem(d, FILE_LIST), m, y, r.right - 2*m, list, TRUE);
	y += list + m;
	MoveWindow(GetDlgItem(d, STATUS), m, y, r.right - 2*m, h, TRUE);
	y += h + m;
	MoveWindow(GetDlgItem(d, DOWNLOAD_FILE), m, y, r.right * 40 / 100 - m, h, TRUE);
	MoveWindow(GetDlgItem(d, UPLOAD_FILE), r.right * 40 / 100, y, r.right / 3, h, TRUE);
	MoveWindow(GetDlgItem(d, IDCANCEL), r.right * 74 / 100, y, r.right / 4, h, TRUE);
	wm_scroll_set(d, y + h + m);
}
#endif

static BOOL CALLBACK file_dialog(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam)
{
	SshClient *ssh;
	UINT command;

	(void)lparam;
#ifdef PW_MOBILE
	if (wm_dialog_msg(dialog, message, wparam, lparam))
		return TRUE;
#endif
	switch (message) {
#ifdef PW_MOBILE
	case WM_SIZE:
		if (GetDlgItem(dialog, IDCANCEL))
			file_layout(dialog);
		return FALSE;
#endif
	case WM_INITDIALOG:
		SetWindowTextW(dialog, L"SSH Files");
		if (!control(dialog, L"EDIT", L".", WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, PATH_FIELD, 8, 8, 316, 21) ||
		    !control(dialog, L"BUTTON", L"Open", WS_TABSTOP | BS_DEFPUSHBUTTON, OPEN_FOLDER, 331, 8, 64, 21) ||
		    !control(dialog, L"LISTBOX", L"", WS_TABSTOP | WS_BORDER | WS_VSCROLL | LBS_NOTIFY, FILE_LIST, 8, 34, 388, 104) ||
		    !control(dialog, L"STATIC", L"Ready", 0, STATUS, 8, 142, 390, 16) ||
		    !control(dialog, L"BUTTON", L"Download...", WS_TABSTOP, DOWNLOAD_FILE, 8, 163, 92, 21) ||
		    !control(dialog, L"BUTTON", L"Upload...", WS_TABSTOP, UPLOAD_FILE, 107, 163, 84, 21) ||
		    !control(dialog, L"BUTTON", L"Close", WS_TABSTOP, IDCANCEL, 324, 163, 71, 21) ||
		    !SetTimer(dialog, 1, 150, NULL)) {
			EndDialog(dialog, IDCANCEL);
			return TRUE;
		}
		SendMessageW(GetDlgItem(dialog, PATH_FIELD), EM_LIMITTEXT, 255, 0);
#ifdef PW_MOBILE
		file_layout(dialog);
#endif
		operation(dialog, OPEN_FOLDER);
		return TRUE;
	case WM_TIMER:
		ssh = client_at_window();
		finish_opening(dialog, ssh);
		SetWindowTextW(GetDlgItem(dialog, STATUS), ssh ? ssh_files_status(ssh) : L"SSH session closed");
		EnableWindow(GetDlgItem(dialog, OPEN_FOLDER), ssh && !ssh_files_busy(ssh));
		EnableWindow(GetDlgItem(dialog, DOWNLOAD_FILE), ssh && !ssh_files_busy(ssh));
		EnableWindow(GetDlgItem(dialog, UPLOAD_FILE), ssh && !ssh_files_busy(ssh));
		return TRUE;
	case WM_COMMAND:
		command = LOWORD(wparam);
		if (command == OPEN_FOLDER || command == IDOK || command == DOWNLOAD_FILE ||
		    command == UPLOAD_FILE || (command == FILE_LIST && HIWORD(wparam) == LBN_DBLCLK)) {
			operation(dialog, command == IDOK ? OPEN_FOLDER : command);
			return TRUE;
		}
		if (command != IDCANCEL)
			break;
		/* fall through */
	case WM_CLOSE:
		ssh = client_at_window();
		if (ssh)
			ssh_files_cancel(ssh);
		KillTimer(dialog, 1);
		EndDialog(dialog, IDCANCEL);
		return TRUE;
	}
	return FALSE;
}

void files_window(HWND parent, HINSTANCE instance, SshClient **client)
{
	DWORD words[8] = {0};
	DLGTEMPLATE *layout = (DLGTEMPLATE *)words;
	FileWindow window;

	if (current || !*client)
		return;
	layout->style = WS_POPUP | WS_VISIBLE | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
	layout->cx = 274;
	layout->cy = 128;
	window.instance = instance;
	window.slot = client;
	window.original = *client;
	window.directory[0] = '.';
	window.directory[1] = 0;
	window.opening[0] = 0;
	current = &window;
	DialogBoxIndirectParamW(instance, layout, parent, file_dialog, 0);
	current = NULL;
}
