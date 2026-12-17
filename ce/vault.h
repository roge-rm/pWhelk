#ifndef PWHELK_VAULT_H
#define PWHELK_VAULT_H

#include <windows.h>

#define VAULT_PASS_LIMIT 100

BOOL vault_acquire(void);
void vault_release(void);

BOOL vault_exists(void);
BOOL vault_cleanup_pending(void);
BOOL vault_unlock(LPCWSTR password);
BOOL vault_enable(LPCWSTR password, LPCWSTR *error);
BOOL vault_change(LPCWSTR old_password, LPCWSTR new_password, LPCWSTR *error);
void vault_clear(void);

BOOL vault_storage_path(LPCWSTR path, WCHAR *output, DWORD capacity);
BOOL vault_read(LPCWSTR path, void *buffer, DWORD capacity, DWORD *size);
BOOL vault_write(LPCWSTR path, const void *buffer, DWORD size, DWORD mode);
BOOL vault_delete(LPCWSTR path);

#endif
