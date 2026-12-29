#ifndef PW_MOBILE_H
#define PW_MOBILE_H
#include <windows.h>
extern int wm_dpi;
#define WM_S(n) ((n) * wm_dpi / 96)
void wm_init(HINSTANCE instance);
HWND wm_bar(HWND window, HMENU menu);
void wm_fit(HWND window, HWND bar);
void wm_shell_msg(HWND window, UINT message, WPARAM wp, LPARAM lp);
void wm_dialog(HWND d);
int wm_dialog_msg(HWND d, UINT msg, WPARAM wp, LPARAM lp);
void wm_scroll_set(HWND d, int height);
void wm_scroll_to(HWND d, HWND child);
#endif
