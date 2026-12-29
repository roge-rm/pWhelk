#ifndef PWHELK_WORKSPACE_H
#define PWHELK_WORKSPACE_H

#include "profiles.h"

/* The Pocket PC menus can draw the shortcut tab as a square. */
#ifdef PW_MOBILE
#define MENU_KEY(key)
#else
#define MENU_KEY(key) L"\t" key
#endif

BOOL workspace_create(HWND window, HINSTANCE instance, BOOL (*open_profile)(const Profile *));
void workspace_layout(int width, int height);
void workspace_show(BOOL show);
BOOL workspace_command(HWND window, WPARAM command);
BOOL workspace_notify(HWND window, LPARAM notification);
HMENU workspace_session_menu(void);
BOOL workspace_key(HWND window, const MSG *message);

#endif
