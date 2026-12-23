#ifndef PWHELK_SSH_DIALOG_H
#define PWHELK_SSH_DIALOG_H

BOOL ssh_prompt(HWND parent, LPCWSTR title, LPCWSTR label, BOOL secret, WCHAR *text, int capacity);
BOOL ssh_prompt_active(void);
int ssh_method(HWND parent, LPCWSTR label, const int *choices, int count);

/* The clock for network timeouts. It stands still between network_pause and
 * network_resume, which can nest, so questions don't use up a timeout. */
DWORD network_ticks(void);
void network_pause(void);
void network_resume(void);

#endif
