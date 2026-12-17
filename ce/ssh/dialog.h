#ifndef PWHELK_SSH_DIALOG_H
#define PWHELK_SSH_DIALOG_H

BOOL ssh_prompt(HWND parent, LPCWSTR title, LPCWSTR label, BOOL secret, WCHAR *text, int capacity);
BOOL ssh_prompt_active(void);
int ssh_method(HWND parent, const int *choices, int count);

#endif
