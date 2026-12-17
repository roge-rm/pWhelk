#ifndef PWHELK_REMOTE_H
#define PWHELK_REMOTE_H

#include <windows.h>

enum { REMOTE_IDLE, REMOTE_DIALLING, REMOTE_UP, REMOTE_DOWN };

int remote_acquire(HWND window, LPCWSTR entry, DWORD *error);
int remote_check(DWORD *error);
void remote_release(void);

#endif
