#ifdef PW_MOBILE
#include "../mobile.h"
#endif
#include <windows.h>
#include "dialog.h"
#include "client.h"

typedef struct {
	LPCWSTR title, label;
	WCHAR *text;
	int capacity;
	BOOL secret;
	const int *choices;
	int count, method;
} Prompt;

static Prompt *current;
static HINSTANCE app_instance;
static DWORD paused_at, paused_total;
static int pauses;

DWORD network_ticks(void)
{
	return (pauses ? paused_at : GetTickCount()) - paused_total;
}

void network_pause(void)
{
	if (!pauses++)
		paused_at = GetTickCount();
}

void network_resume(void)
{
	if (!--pauses)
		paused_total += GetTickCount() - paused_at;
}

void ssh_set_instance(HINSTANCE instance)
{
	app_instance = instance;
}

static HWND control(HWND dialog, LPCWSTR type, LPCWSTR text, DWORD style, int id,
                    int x, int y, int width, int height)
{
	return CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, x, y, width, height,
		dialog, (HMENU)id, app_instance, NULL);
}

#ifdef PW_MOBILE
static void prompt_layout(HWND d)
{
	RECT r;
	int m = WM_S(5), h = WM_S(24), y = WM_S(80);
	GetClientRect(d, &r);
	r.right -= GetSystemMetrics(SM_CXVSCROLL);
	MoveWindow(GetDlgItem(d, 11), m, m, r.right - 2*m, y - 2*m, TRUE);
	MoveWindow(GetDlgItem(d, 10), m, y, r.right - 2*m, current->choices ? WM_S(112) : h, TRUE);
	y += h + m;
	MoveWindow(GetDlgItem(d, IDOK), m, y, r.right / 2 - 2*m, h, TRUE);
	MoveWindow(GetDlgItem(d, IDCANCEL), r.right / 2, y, r.right / 2 - m, h, TRUE);
	wm_scroll_set(d, y + h + m);
}
#endif

static BOOL CALLBACK dialog_proc(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam)
{
	static const WCHAR *const methods[] = {L"Password", L"Keyboard-interactive", L"Encrypted key file"};
	HWND entry;
	int index;

	(void)lparam;
#ifdef PW_MOBILE
	if (wm_dialog_msg(dialog, message, wparam, lparam))
		return TRUE;
#endif
	switch (message) {
#ifdef PW_MOBILE
	case WM_SIZE:
		if (GetDlgItem(dialog, 10)) {
			prompt_layout(dialog);
			wm_scroll_to(dialog, GetFocus());
		}
		return FALSE;
#endif
	case WM_INITDIALOG:
		SetWindowTextW(dialog, current->title);
		if (!control(dialog, L"STATIC", current->label, 0, 11, 8, 7, 320, 46) ||
		    !control(dialog, L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, IDOK, 162, 87, 72, 22) ||
		    !control(dialog, L"BUTTON", L"Cancel", WS_TABSTOP, IDCANCEL, 249, 87, 72, 22)) {
			EndDialog(dialog, IDCANCEL);
			return TRUE;
		}
		if (current->choices) {
			entry = control(dialog, L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
				10, 8, 54, 311, 70);
			if (entry) {
				for (index = 0; index < current->count; ++index)
					SendMessageW(entry, CB_ADDSTRING, 0, (LPARAM)methods[current->choices[index]]);
				SendMessageW(entry, CB_SETCURSEL, 0, 0);
			}
		} else {
			entry = control(dialog, L"EDIT", current->text, WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL |
				(current->secret ? ES_PASSWORD : 0), 10, 8, 55, 311, 22);
			if (entry) {
				SendMessageW(entry, EM_LIMITTEXT, current->capacity - 1, 0);
				SendMessageW(entry, EM_SETSEL, 0, -1);
			}
		}
		if (!entry)
			EndDialog(dialog, IDCANCEL);
		else {
#ifdef PW_MOBILE
			prompt_layout(dialog);
#endif
			SetFocus(entry);
		}
		return FALSE;
	case WM_COMMAND:
		if (LOWORD(wparam) == IDOK) {
			entry = GetDlgItem(dialog, 10);
			if (current->choices) {
				index = SendMessageW(entry, CB_GETCURSEL, 0, 0);
				if (index < 0 || index >= current->count)
					return TRUE;
				current->method = current->choices[index];
			} else {
				GetWindowTextW(entry, current->text, current->capacity);
				SetWindowTextW(entry, L"");
			}
			EndDialog(dialog, IDOK);
			return TRUE;
		}
		if (LOWORD(wparam) == IDCANCEL) {
			entry = GetDlgItem(dialog, 10);
			if (entry && current->secret)
				SetWindowTextW(entry, L"");
			EndDialog(dialog, IDCANCEL);
			return TRUE;
		}
		break;
	}
	return FALSE;
}

static BOOL show_prompt(HWND parent, Prompt *prompt)
{
	DWORD layout[8];
	DLGTEMPLATE *dialog = (DLGTEMPLATE *)layout;
	int i;
	BOOL result;

	if (current)
		return FALSE;
	for (i = 0; i < sizeof layout / sizeof layout[0]; ++i)
		layout[i] = 0;
	dialog->style = WS_POPUP | WS_VISIBLE | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER;
	dialog->cx = 226;
	dialog->cy = 78;
	current = prompt;
	network_pause();
	result = DialogBoxIndirectParamW(app_instance, dialog, parent, dialog_proc, 0) == IDOK;
	network_resume();
	current = NULL;
	return result;
}

BOOL ssh_prompt(HWND parent, LPCWSTR title, LPCWSTR label, BOOL secret, WCHAR *text, int capacity)
{
	Prompt prompt;
	prompt.title = title;
	prompt.label = label;
	prompt.text = text;
	prompt.capacity = capacity;
	prompt.secret = secret;
	prompt.choices = NULL;
	return show_prompt(parent, &prompt);
}

BOOL ssh_prompt_active(void)
{
	return current != NULL;
}

int ssh_method(HWND parent, LPCWSTR label, const int *choices, int count)
{
	Prompt prompt;
	prompt.title = L"SSH Login";
	prompt.label = label;
	prompt.choices = choices;
	prompt.count = count;
	prompt.secret = FALSE;
	return show_prompt(parent, &prompt) ? prompt.method : -1;
}
