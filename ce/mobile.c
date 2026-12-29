/* Pocket PC shell and scrolling adapted from pMail, GPLv3. */
#include <windows.h>
#include <string.h>
#include <aygshell.h>
#include <commctrl.h>

#include "mobile.h"

static HINSTANCE app_inst;

#ifndef SHCMBF_HMENU
#define SHCMBF_HMENU 0x0010
#endif

int wm_dpi = 96;

static SHACTIVATEINFO sai;
/* The dialogs scrolling (one may open over another): each one's full height and where it is. */
#define SCROLLS 4
static HWND sc_d[SCROLLS];
static int sc_h[SCROLLS], sc_pos[SCROLLS];
static HWND scroll_d;
static int scroll_h, scroll_pos;

/* Makes d's entry the current one in scroll_d, scroll_h and scroll_pos; 0 when d has none. */
static int
scroll_pick(HWND d)
{
	int i;

	for (i = 0; i < SCROLLS && sc_d[i] != d; i++) {
	}
	if (i == SCROLLS || d == NULL) {
		return 0;
	}
	scroll_d = d;
	scroll_h = sc_h[i];
	scroll_pos = sc_pos[i];
	return 1;
}

static void
scroll_keep(void)
{
	int i;

	for (i = 0; i < SCROLLS && sc_d[i] != scroll_d; i++) {
	}
	if (i < SCROLLS) {
		sc_h[i] = scroll_h;
		sc_pos[i] = scroll_pos;
	}
}

void
wm_init(HINSTANCE instance)
{
	HDC dc = GetDC(NULL);

	app_inst = instance;
	wm_dpi = GetDeviceCaps(dc, LOGPIXELSX);
	ReleaseDC(NULL, dc);
	if (wm_dpi < 96) {
		wm_dpi = 96;
	}
	memset(&sai, 0, sizeof sai);
	sai.cbSize = sizeof sai;
}

HWND
wm_bar(HWND w, HMENU menu)
{
	SHMENUBARINFO mb;

	memset(&mb, 0, sizeof mb);
	mb.cbSize = sizeof mb;
	mb.hwndParent = w;
	mb.dwFlags = SHCMBF_HMENU;
	mb.nToolBarId = (UINT)menu;
	mb.hInstRes = app_inst;
	if (!SHCreateMenuBar(&mb)) {
		return NULL;
	}
	return mb.hwndMB;
}

void
wm_fit(HWND w, HWND bar)
{
	RECT r, b;

	SystemParametersInfoW(SPI_GETWORKAREA, 0, &r, 0);
	if (bar != NULL && GetWindowRect(bar, &b) && b.top > r.top && b.top < r.bottom) {
		r.bottom = b.top;
	}
	MoveWindow(w, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
}

void
wm_shell_msg(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	/* Each window keeps its own SIP state: the main window and compose. */
	static HWND who[4];
	static SHACTIVATEINFO two[4];
	SHACTIVATEINFO *a = &sai;
	int i;

	if (GetParent(w)) {
		for (i = 0; i < 4 && who[i] != w; i++) {
		}
		if (i == 4) {
			for (i = 0; i < 4 && who[i] != NULL && IsWindow(who[i]); i++) {
			}
			if (i == 4) {
				i = 0;
			}
			who[i] = w;
			memset(&two[i], 0, sizeof two[i]);
			two[i].cbSize = sizeof two[i];
		}
		a = &two[i];
	}
	if (msg == WM_ACTIVATE) {
		SHHandleWMActivate(w, wp, lp, a, 0);
	} else if (msg == WM_SETTINGCHANGE) {
		SHHandleWMSettingChange(w, wp, lp, a);
	}
}

void wm_dialog(HWND d)
{
	SHINITDLGINFO di;
	SHMENUBARINFO mb;
	memset(&di, 0, sizeof di);
	di.dwMask = SHIDIM_FLAGS;
	di.hDlg = d;
	di.dwFlags = SHIDIF_SIZEDLGFULLSCREEN | SHIDIF_SIPDOWN;
	SHInitDialog(&di);
	memset(&mb, 0, sizeof mb);
	mb.cbSize = sizeof mb;
	mb.hwndParent = d;
	mb.dwFlags = SHCMBF_EMPTYBAR;
	SHCreateMenuBar(&mb);
}

static void scroll_info(HWND d)
{
	SCROLLINFO si;
	RECT r;

	GetClientRect(d, &r);
	memset(&si, 0, sizeof si);
	si.cbSize = sizeof si;
	si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
	si.nMax = scroll_h - 1;
	si.nPage = (UINT)r.bottom;
	si.nPos = scroll_pos;
	SetScrollInfo(d, SB_VERT, &si, TRUE);
}

static void
scroll_by(HWND d, int to)
{
	RECT r;
	int max;

	GetClientRect(d, &r);
	max = scroll_h - r.bottom;
	if (to > max) {
		to = max;
	}
	if (to < 0) {
		to = 0;
	}
	if (to != scroll_pos) {
		ScrollWindowEx(d, 0, scroll_pos - to, NULL, NULL, NULL, NULL,
			SW_SCROLLCHILDREN | SW_INVALIDATE | SW_ERASE);
		scroll_pos = to;
	}
	scroll_info(d);
	scroll_keep();
}

void
wm_scroll_set(HWND d, int h)
{
	int i;

	for (i = 0; i < SCROLLS && sc_d[i] != d; i++) {
	}
	if (i == SCROLLS) {
		for (i = 0; i < SCROLLS && sc_d[i] != NULL && IsWindow(sc_d[i]); i++) {
		}
		if (i == SCROLLS) {
			i = 0;
		}
	}
	sc_d[i] = d;
	sc_h[i] = h;
	sc_pos[i] = 0;
	scroll_d = d;
	scroll_h = h;
	scroll_pos = 0;
	scroll_info(d);
}

int
wm_scroll_msg(HWND d, UINT msg, WPARAM wp)
{
	RECT r;
	int to;

	if (msg != WM_VSCROLL || !scroll_pick(d)) {
		return 0;
	}
	GetClientRect(d, &r);
	to = scroll_pos;
	switch (LOWORD(wp)) {
	case SB_LINEUP:
		to -= WM_S(20);
		break;
	case SB_LINEDOWN:
		to += WM_S(20);
		break;
	case SB_PAGEUP:
		to -= r.bottom;
		break;
	case SB_PAGEDOWN:
		to += r.bottom;
		break;
	case SB_THUMBTRACK:
	case SB_THUMBPOSITION:
		to = HIWORD(wp);
		break;
	default:
		return 1;
	}
	scroll_by(d, to);
	return 1;
}

void
wm_scroll_to(HWND d, HWND c)
{
	RECT r, cr;
	POINT p;

	if (c == NULL || !scroll_pick(d)) {
		return;
	}
	GetClientRect(d, &r);
	GetWindowRect(c, &cr);
	p.x = cr.left;
	p.y = cr.top;
	ScreenToClient(d, &p);
	if (p.y < 0) {
		scroll_by(d, scroll_pos + p.y - WM_S(4));
	} else if (p.y + (cr.bottom - cr.top) > r.bottom) {
		scroll_by(d, scroll_pos + p.y + (cr.bottom - cr.top) - r.bottom + WM_S(4));
	}
}


int wm_dialog_msg(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
	if (msg == WM_INITDIALOG)
		wm_dialog(d);
	if (msg == WM_ACTIVATE || msg == WM_SETTINGCHANGE)
		wm_shell_msg(d, msg, wp, lp);
	if (msg == WM_COMMAND && lp && GetFocus() == (HWND)lp)
		wm_scroll_to(d, (HWND)lp);
	return wm_scroll_msg(d, msg, wp);
}
