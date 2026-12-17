#include <windows.h>
#include "vault.h"
#include "vault-ui.h"
#include "ssh/dialog.h"

#define PASS_CAPACITY (VAULT_PASS_LIMIT + 1)

void *SecureZeroMemory(void *data, unsigned int size);
static BOOL options_active;

BOOL vault_options_active(void)
{
	return options_active;
}

BOOL vault_startup(HWND window)
{
	WCHAR pass[PASS_CAPACITY] = L"";
	BOOL unlocked;

	if (!vault_exists())
		return TRUE;
	options_active = TRUE;
	while (ssh_prompt(window, L"Unlock pWhelk", L"Passphrase", TRUE, pass, PASS_CAPACITY)) {
		unlocked = vault_unlock(pass);
		SecureZeroMemory(pass, sizeof pass);
		if (unlocked) {
			if (vault_cleanup_pending())
				MessageBoxW(window, L"Some original files remain in the pWhelk folder.",
				            L"Unlock pWhelk", MB_OK | MB_ICONEXCLAMATION);
			options_active = FALSE;
			return TRUE;
		}
		MessageBoxW(window, L"The passphrase did not unlock these files.", L"Unlock pWhelk", MB_OK | MB_ICONEXCLAMATION);
	}
	SecureZeroMemory(pass, sizeof pass);
	options_active = FALSE;
	return FALSE;
}

void vault_options(HWND window)
{
	WCHAR old[PASS_CAPACITY] = L"", pass[PASS_CAPACITY] = L"", again[PASS_CAPACITY] = L"";
	BOOL change = vault_exists(), saved;
	int index;
	LPCWSTR title = change ? L"Change Passphrase" : L"Set Passphrase";
	LPCWSTR detail = NULL;

	options_active = TRUE;
	if (change && !ssh_prompt(window, title, L"Current passphrase", TRUE, old, PASS_CAPACITY))
		goto done;
	if (!ssh_prompt(window, title, L"New passphrase (12 characters or more)", TRUE, pass, PASS_CAPACITY))
		goto done;
	for (index = 0; pass[index]; ++index)
		;
	if (index < 12) {
		MessageBoxW(window, L"Use at least 12 characters.", title, MB_OK | MB_ICONEXCLAMATION);
		goto done;
	}
	if (!ssh_prompt(window, title, L"Enter the new passphrase again", TRUE, again, PASS_CAPACITY))
		goto done;
	for (index = 0; pass[index] && pass[index] == again[index]; ++index)
		;
	if (pass[index] != again[index]) {
		MessageBoxW(window, L"The passphrases differ.", title, MB_OK | MB_ICONEXCLAMATION);
		goto done;
	}
	saved = change ? vault_change(old, pass, &detail) : vault_enable(pass, &detail);
	if (!saved || detail)
		MessageBoxW(window, detail ? detail : L"Could not save the passphrase.", title, MB_OK | MB_ICONEXCLAMATION);
	else
		MessageBoxW(window, change ? L"Passphrase changed." : L"Saved connection files are encrypted.", title, MB_OK);
done:
	SecureZeroMemory(old, sizeof old);
	SecureZeroMemory(pass, sizeof pass);
	SecureZeroMemory(again, sizeof again);
	options_active = FALSE;
}
