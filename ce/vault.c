#include "vault.h"
#include "vault_crypto.h"

#define RECORD_LIMIT 32768
#define RECORD_NAME_LIMIT 80
#define SALT_SIZE 16
#define TAG_SIZE 16
#define KEY_SIZE 64
#define KDF_ITERATIONS 12000UL
#define HEADER_AD_SIZE 28
#define HEADER_SIZE (HEADER_AD_SIZE + TAG_SIZE + KEY_SIZE)
#define FILE_AD_SIZE 8
#define FILE_HEADER_SIZE (FILE_AD_SIZE + TAG_SIZE)

extern BOOL ssh_runtime_start(LPCWSTR *status);
extern int _libssh2_mbedtls_random(unsigned char *data, unsigned int size);
extern void *SecureZeroMemory(void *data, unsigned int size);

static const WCHAR data_dir[] = L"\\pWhelk";
static const WCHAR sealed_dir[] = L"\\pWhelk\\vault";
static const WCHAR header_path[] = L"\\pWhelk\\vault.key";
static const WCHAR lock_path[] = L"\\pWhelk\\vault.lock";
/* There while the first setup runs, so its leftovers can be told apart. */
static const WCHAR setup_path[] = L"\\pWhelk\\vault.setup";
static const unsigned char header_magic[8] = {'P', 'W', 'V', 'K', 1, 0, 0, 0};
static const unsigned char record_magic[8] = {'P', 'W', 'V', 'R', 1, 0, 0, 0};

static unsigned char master[KEY_SIZE];
static HANDLE instance_lock = INVALID_HANDLE_VALUE;
static BOOL unlocked;
static BOOL cleanup_pending;

static BOOL migrate(BOOL remove_clear);
static BOOL legacy_files_present(void);

static BOOL fail(DWORD error)
{
	SetLastError(error);
	return FALSE;
}

static BOOL missing(DWORD error)
{
	return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static unsigned text_length(LPCWSTR text)
{
	unsigned size = 0;

	while (text[size])
		++size;
	return size;
}

static void join(WCHAR *path, LPCWSTR prefix, LPCWSTR suffix)
{
	while (*prefix)
		*path++ = *prefix++;
	while (*suffix)
		*path++ = *suffix++;
	*path = 0;
}

static BOOL starts(LPCWSTR text, LPCWSTR prefix)
{
	while (*prefix)
		if (*text++ != *prefix++)
			return FALSE;
	return TRUE;
}

static void copy_bytes(unsigned char *out, const unsigned char *in, unsigned count)
{
	while (count--)
		*out++ = *in++;
}

static BOOL equal_bytes(const unsigned char *a, const unsigned char *b, unsigned count)
{
	unsigned different = 0;

	while (count--)
		different |= *a++ ^ *b++;
	return different == 0;
}

static unsigned long read_le32(const unsigned char *bytes)
{
	return (unsigned long)bytes[0] | (unsigned long)bytes[1] << 8 |
	       (unsigned long)bytes[2] << 16 | (unsigned long)bytes[3] << 24;
}

static void put_le32(unsigned char *bytes, unsigned long number)
{
	unsigned index;

	for (index = 0; index < 4; ++index) {
		bytes[index] = (unsigned char)number;
		number >>= 8;
	}
}

static BOOL ensure_directory(LPCWSTR path)
{
	DWORD attributes;

	if (CreateDirectoryW(path, NULL))
		return TRUE;
	attributes = GetFileAttributesW(path);
	return attributes != (DWORD)-1 && (attributes & FILE_ATTRIBUTE_DIRECTORY);
}

/* Zero is absent, one is present and -1 means the path could not be checked. */
static int path_state(LPCWSTR path)
{
	if (GetFileAttributesW(path) != (DWORD)-1)
		return 1;
	return missing(GetLastError()) ? 0 : -1;
}

BOOL vault_acquire(void)
{
	if (instance_lock != INVALID_HANDLE_VALUE)
		return TRUE;
	if (!ensure_directory(data_dir))
		return FALSE;
	instance_lock = CreateFileW(lock_path, GENERIC_READ | GENERIC_WRITE, 0, NULL,
		OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	return instance_lock != INVALID_HANDLE_VALUE;
}

void vault_clear(void)
{
	SecureZeroMemory(master, sizeof master);
	unlocked = FALSE;
	cleanup_pending = FALSE;
}

void vault_release(void)
{
	vault_clear();
	if (instance_lock != INVALID_HANDLE_VALUE) {
		CloseHandle(instance_lock);
		instance_lock = INVALID_HANDLE_VALUE;
	}
}

BOOL vault_exists(void)
{
	WCHAR backup[MAX_PATH];

	if (path_state(header_path))
		return TRUE;
	join(backup, header_path, L".bak");
	return path_state(backup) != 0;
}

BOOL vault_cleanup_pending(void)
{
	return cleanup_pending;
}

static HANDLE open_current(LPCWSTR path, BOOL recover)
{
	HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
		OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	WCHAR backup[MAX_PATH];

	if (file == INVALID_HANDLE_VALUE && recover && missing(GetLastError())) {
		join(backup, path, L".bak");
		file = CreateFileW(backup, GENERIC_READ, FILE_SHARE_READ, NULL,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	}
	if (file == INVALID_HANDLE_VALUE && missing(GetLastError()))
		SetLastError(ERROR_FILE_NOT_FOUND);
	return file;
}

static BOOL read_all(HANDLE file, void *data, DWORD size)
{
	DWORD read;

	return ReadFile(file, data, size, &read, NULL) && read == size;
}

static BOOL write_all(LPCWSTR path, const void *data, DWORD size, DWORD mode)
{
	HANDLE file = CreateFileW(path, GENERIC_WRITE, 0, NULL, mode, FILE_ATTRIBUTE_NORMAL, NULL);
	DWORD written, error = ERROR_WRITE_FAULT;
	BOOL ok;

	if (file == INVALID_HANDLE_VALUE)
		return FALSE;
	ok = WriteFile(file, data, size, &written, NULL) && written == size && FlushFileBuffers(file);
	if (!ok && GetLastError())
		error = GetLastError();
	if (!CloseHandle(file)) {
		error = GetLastError();
		ok = FALSE;
	}
	if (!ok) {
		DeleteFileW(path);
		SetLastError(error);
	}
	return ok;
}

/* A flushed replacement becomes current only after it can be renamed into
 * place. The backup is read only if the current name is absent. */
static BOOL replace_file(LPCWSTR path, const void *data, DWORD size, DWORD mode, BOOL *backup_left)
{
	WCHAR backup[MAX_PATH], stage[MAX_PATH];
	DWORD error;
	int current, old;

	join(backup, path, L".bak");
	join(stage, path, L".new");
	current = path_state(path);
	if (current < 0)
		return FALSE;
	old = path_state(backup);
	if (old < 0)
		return FALSE;
	if (mode == CREATE_NEW && (current || old))
		return fail(ERROR_FILE_EXISTS);
	if (!write_all(stage, data, size, CREATE_ALWAYS))
		return FALSE;
	if (current && ((old && !DeleteFileW(backup)) || !MoveFileW(path, backup))) {
		error = GetLastError();
		DeleteFileW(stage);
		return fail(error);
	}
	if (!MoveFileW(stage, path)) {
		error = GetLastError();
		if (current)
			MoveFileW(backup, path);
		DeleteFileW(stage);
		return fail(error);
	}
	if ((current || old) && !DeleteFileW(backup) && backup_left)
		*backup_left = TRUE;
	return TRUE;
}

static BOOL password_key(LPCWSTR password, const unsigned char *salt, unsigned long iterations,
                         unsigned char *key)
{
	unsigned char bytes[2 * VAULT_PASS_LIMIT];
	unsigned index, count = text_length(password);
	BOOL ok;

	if (!count || count > VAULT_PASS_LIMIT)
		return FALSE;
	for (index = 0; index < count; ++index) {
		bytes[2 * index] = (unsigned char)password[index];
		bytes[2 * index + 1] = (unsigned char)(password[index] >> 8);
	}
	ok = vault_derive(bytes, 2 * count, salt, iterations, key);
	SecureZeroMemory(bytes, sizeof bytes);
	return ok;
}

static BOOL unlock_key(LPCWSTR password, unsigned char *key)
{
	unsigned char header[HEADER_SIZE], wrapping[KEY_SIZE];
	HANDLE file = open_current(header_path, TRUE);
	unsigned long iterations;
	BOOL ok = FALSE;

	if (file == INVALID_HANDLE_VALUE)
		return FALSE;
	if (GetFileSize(file, NULL) == sizeof header && read_all(file, header, sizeof header) &&
	    equal_bytes(header, header_magic, sizeof header_magic)) {
		iterations = read_le32(header + 8);
		if (iterations >= KDF_ITERATIONS && iterations <= 60000UL &&
		    password_key(password, header + 12, iterations, wrapping))
			ok = vault_open(wrapping, header, HEADER_AD_SIZE, header + HEADER_AD_SIZE + TAG_SIZE,
				KEY_SIZE, key, header + HEADER_AD_SIZE);
	}
	CloseHandle(file);
	SecureZeroMemory(wrapping, sizeof wrapping);
	return ok;
}

BOOL vault_unlock(LPCWSTR password)
{
	vault_clear();
	unlocked = unlock_key(password, master);
	if (!unlocked)
		vault_clear();
	else {
		DeleteFileW(setup_path);
		cleanup_pending = !migrate(TRUE) || legacy_files_present();
	}
	return unlocked;
}

static BOOL write_header(LPCWSTR password, DWORD mode, LPCWSTR *error)
{
	unsigned char header[HEADER_SIZE], wrapping[KEY_SIZE];
	BOOL ok = FALSE, backup_left = FALSE;

	copy_bytes(header, header_magic, sizeof header_magic);
	put_le32(header + 8, KDF_ITERATIONS);
	if (_libssh2_mbedtls_random(header + 12, SALT_SIZE)) {
		*error = L"Could not get randomness for the vault";
		return FALSE;
	}
	if (password_key(password, header + 12, KDF_ITERATIONS, wrapping) &&
	    vault_seal(wrapping, header, HEADER_AD_SIZE, master, KEY_SIZE,
		header + HEADER_AD_SIZE + TAG_SIZE, header + HEADER_AD_SIZE)) {
		ok = replace_file(header_path, header, sizeof header, mode, &backup_left);
	}
	SecureZeroMemory(wrapping, sizeof wrapping);
	if (!ok)
		*error = L"Could not save passphrase protection";
	else if (backup_left)
		*error = L"The old passphrase file could not be removed. Remove vault.key.bak from the pWhelk folder.";
	return ok;
}

static BOOL normalize_name(LPCWSTR name, WCHAR *lower)
{
	unsigned index, prefix;
	WCHAR c;

	for (index = 0; name[index]; ++index) {
		c = name[index];
		if (index >= RECORD_NAME_LIMIT || (c != '-' && c != '_' && c != '.' &&
		    (c < '0' || c > '9') && (c < 'A' || c > 'Z') && (c < 'a' || c > 'z')))
			return FALSE;
		lower[index] = c >= 'A' && c <= 'Z' ? c + 'a' - 'A' : c;
	}
	lower[index] = 0;
	if (!lstrcmpiW(lower, L"profiles.a") || !lstrcmpiW(lower, L"profiles.b"))
		return TRUE;
	if (starts(lower, L"snippet-"))
		return index > 12 && !lstrcmpiW(lower + index - 4, L".txt");
	if (starts(lower, L"route-") && index == 72 && lower[70] == '.' &&
	    (lower[71] == 'a' || lower[71] == 'b'))
		prefix = 6;
	else if (starts(lower, L"host-") && index == 69)
		prefix = 5;
	else if (starts(lower, L"identity-") && index == 73)
		prefix = 9;
	else
		return FALSE;
	for (index = prefix; index < prefix + 64; ++index) {
		c = lower[index];
		if ((c < '0' || c > '9') && (c < 'a' || c > 'f'))
			return FALSE;
	}
	return TRUE;
}

static BOOL managed_name(LPCWSTR path, WCHAR *lower)
{
	return starts(path, L"\\pWhelk\\") && normalize_name(path + 8, lower);
}

static unsigned context(unsigned char *data, const unsigned char *prefix, LPCWSTR name)
{
	unsigned size = FILE_AD_SIZE;

	copy_bytes(data, prefix, FILE_AD_SIZE);
	while (*name)
		data[size++] = (unsigned char)*name++;
	return size;
}

static BOOL sealed_path(LPCWSTR name, WCHAR *path, DWORD capacity)
{
	static const WCHAR hex[] = L"0123456789abcdef";
	static const WCHAR prefix[] = L"\\pWhelk\\vault\\";
	static const unsigned char name_domain[FILE_AD_SIZE] = {'P', 'W', 'V', 'N', 1, 0, 0, 0};
	unsigned char ad[FILE_AD_SIZE + RECORD_NAME_LIMIT], tag[TAG_SIZE];
	unsigned index, position = sizeof prefix / sizeof *prefix - 1;

	if (capacity < position + 2 * TAG_SIZE + 1)
		return fail(ERROR_INSUFFICIENT_BUFFER);
	if (!vault_seal(master, ad, context(ad, name_domain, name), NULL, 0, NULL, tag))
		return fail(ERROR_INVALID_DATA);
	join(path, prefix, L"");
	for (index = 0; index < sizeof tag; ++index) {
		path[position++] = hex[tag[index] >> 4];
		path[position++] = hex[tag[index] & 15];
	}
	path[position] = 0;
	return TRUE;
}

BOOL vault_storage_path(LPCWSTR path, WCHAR *output, DWORD capacity)
{
	WCHAR name[RECORD_NAME_LIMIT + 1];

	if (!managed_name(path, name))
		return fail(ERROR_INVALID_NAME);
	if (vault_exists()) {
		if (!unlocked)
			return fail(ERROR_ACCESS_DENIED);
		return sealed_path(name, output, capacity);
	}
	if (text_length(path) >= capacity)
		return fail(ERROR_INSUFFICIENT_BUFFER);
	join(output, path, L"");
	return TRUE;
}

static BOOL write_record(LPCWSTR name, const void *buffer, DWORD size, DWORD mode)
{
	WCHAR path[MAX_PATH];
	unsigned char ad[FILE_AD_SIZE + RECORD_NAME_LIMIT], *packet;
	DWORD error;
	BOOL ok;

	if (size > RECORD_LIMIT)
		return fail(ERROR_INSUFFICIENT_BUFFER);
	if (!sealed_path(name, path, MAX_PATH))
		return FALSE;
	packet = LocalAlloc(LMEM_FIXED, FILE_HEADER_SIZE + size);
	if (!packet)
		return fail(ERROR_NOT_ENOUGH_MEMORY);
	copy_bytes(packet, record_magic, sizeof record_magic);
	ok = vault_seal(master, ad, context(ad, record_magic, name), buffer, size,
		packet + FILE_HEADER_SIZE, packet + FILE_AD_SIZE);
	if (!ok)
		SetLastError(ERROR_INVALID_DATA);
	else
		ok = replace_file(path, packet, FILE_HEADER_SIZE + size, mode, NULL);
	error = GetLastError();
	LocalFree(packet);
	if (!ok)
		SetLastError(error);
	return ok;
}

static BOOL read_record(LPCWSTR name, void *buffer, DWORD capacity, DWORD *size)
{
	WCHAR path[MAX_PATH];
	unsigned char ad[FILE_AD_SIZE + RECORD_NAME_LIMIT], *packet = NULL;
	HANDLE file;
	DWORD length, error = ERROR_INVALID_DATA;
	BOOL ok = FALSE;

	if (!sealed_path(name, path, MAX_PATH))
		return FALSE;
	file = open_current(path, TRUE);
	if (file == INVALID_HANDLE_VALUE)
		return FALSE;
	length = GetFileSize(file, NULL);
	if (length >= FILE_HEADER_SIZE && length <= FILE_HEADER_SIZE + RECORD_LIMIT &&
	    length - FILE_HEADER_SIZE <= capacity) {
		packet = LocalAlloc(LMEM_FIXED, length);
		if (!packet)
			error = ERROR_NOT_ENOUGH_MEMORY;
		else if (read_all(file, packet, length) && equal_bytes(packet, record_magic, sizeof record_magic))
			ok = vault_open(master, ad, context(ad, record_magic, name), packet + FILE_HEADER_SIZE,
				length - FILE_HEADER_SIZE, buffer, packet + FILE_AD_SIZE);
	}
	CloseHandle(file);
	if (packet)
		LocalFree(packet);
	if (!ok)
		return fail(error);
	*size = length - FILE_HEADER_SIZE;
	return TRUE;
}

BOOL vault_read(LPCWSTR path, void *buffer, DWORD capacity, DWORD *size)
{
	WCHAR name[RECORD_NAME_LIMIT + 1];
	HANDLE file;
	BOOL ok;
	DWORD length;

	*size = 0;
	if (!managed_name(path, name))
		return fail(ERROR_INVALID_NAME);
	if (vault_exists()) {
		if (!unlocked)
			return fail(ERROR_ACCESS_DENIED);
		return read_record(name, buffer, capacity, size);
	}
	file = open_current(path, FALSE);
	if (file == INVALID_HANDLE_VALUE)
		return FALSE;
	length = GetFileSize(file, NULL);
	ok = length <= capacity && read_all(file, buffer, length);
	CloseHandle(file);
	if (!ok)
		return fail(ERROR_INVALID_DATA);
	*size = length;
	return TRUE;
}

BOOL vault_write(LPCWSTR path, const void *buffer, DWORD size, DWORD mode)
{
	WCHAR name[RECORD_NAME_LIMIT + 1];

	if (!managed_name(path, name) || (mode != CREATE_NEW && mode != CREATE_ALWAYS))
		return fail(ERROR_INVALID_NAME);
	if (vault_exists()) {
		if (!unlocked)
			return fail(ERROR_ACCESS_DENIED);
		return write_record(name, buffer, size, mode);
	}
	return write_all(path, buffer, size, mode);
}

static BOOL delete_if_present(LPCWSTR path)
{
	return DeleteFileW(path) || missing(GetLastError());
}

BOOL vault_delete(LPCWSTR path)
{
	WCHAR stored[MAX_PATH], backup[MAX_PATH];
	BOOL found = FALSE;

	if (!vault_storage_path(path, stored, MAX_PATH))
		return FALSE;
	if (vault_exists()) {
		join(backup, stored, L".bak");
		if (DeleteFileW(backup))
			found = TRUE;
		else if (!missing(GetLastError()))
			return FALSE;
	}
	if (DeleteFileW(stored))
		return TRUE;
	if (!missing(GetLastError()))
		return FALSE;
	return found ? TRUE : fail(ERROR_FILE_NOT_FOUND);
}

/* Copies a file to the first unused .badN name. A missing file is fine. */
static BOOL copy_aside(LPCWSTR source, LPCWSTR name)
{
	unsigned char buffer[512];
	WCHAR path[MAX_PATH];
	HANDLE from, to = INVALID_HANDLE_VALUE;
	DWORD read, written;
	int number;
	BOOL ok = TRUE;

	from = CreateFileW(source, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL, NULL);
	if (from == INVALID_HANDLE_VALUE)
		return missing(GetLastError());
	for (number = 1; number < 100 && to == INVALID_HANDLE_VALUE; ++number) {
		wsprintfW(path, L"%s.bad%d", name, number);
		to = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
	}
	if (to == INVALID_HANDLE_VALUE) {
		CloseHandle(from);
		return FALSE;
	}
	do {
		ok = ReadFile(from, buffer, sizeof buffer, &read, NULL) &&
			(!read || (WriteFile(to, buffer, read, &written, NULL) && written == read));
	} while (ok && read);
	ok = ok && FlushFileBuffers(to);
	CloseHandle(from);
	if (!CloseHandle(to))
		ok = FALSE;
	if (!ok)
		DeleteFileW(path);
	return ok;
}

BOOL vault_copies_left(BOOL remove)
{
	WIN32_FIND_DATAW item;
	WCHAR path[MAX_PATH + 12];
	HANDLE search;

	for (;;) {
		search = FindFirstFileW(L"\\pWhelk\\*.bad*", &item);
		if (search == INVALID_HANDLE_VALUE)
			return !missing(GetLastError()) && GetLastError() != ERROR_NO_MORE_FILES;
		FindClose(search);
		if (!remove)
			return TRUE;
		join(path, L"\\pWhelk\\", item.cFileName);
		if (!DeleteFileW(path))
			return TRUE;
	}
}

BOOL vault_set_aside(LPCWSTR path)
{
	WCHAR stored[MAX_PATH], backup[MAX_PATH + 4];

	if (!vault_storage_path(path, stored, MAX_PATH) || !copy_aside(stored, path))
		return FALSE;
	/* An encrypted record may only be left under its backup name. */
	if (vault_exists()) {
		join(backup, stored, L".bak");
		return copy_aside(backup, path);
	}
	return TRUE;
}

static BOOL staged_name(LPCWSTR name)
{
	unsigned index;
	WCHAR c;

	for (index = 0; index < 2 * TAG_SIZE; ++index) {
		c = name[index];
		if ((c < '0' || c > '9') && (c < 'a' || c > 'f'))
			return FALSE;
	}
	return !name[index] || !lstrcmpiW(name + index, L".bak") || !lstrcmpiW(name + index, L".new");
}

static BOOL clear_stage(void)
{
	static const WCHAR pattern[] = L"\\pWhelk\\vault\\*";
	WIN32_FIND_DATAW item;
	HANDLE search = FindFirstFileW(pattern, &item);
	WCHAR path[MAX_PATH];
	BOOL ok = TRUE;

	if (search == INVALID_HANDLE_VALUE)
		return missing(GetLastError()) || GetLastError() == ERROR_NO_MORE_FILES;
	do {
		if (lstrcmpiW(item.cFileName, L".") && lstrcmpiW(item.cFileName, L"..")) {
			if ((item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !staged_name(item.cFileName)) {
				ok = FALSE;
				break;
			}
			join(path, L"\\pWhelk\\vault\\", item.cFileName);
			ok = DeleteFileW(path);
		}
	} while (ok && FindNextFileW(search, &item));
	if (ok && GetLastError() != ERROR_NO_MORE_FILES)
		ok = FALSE;
	FindClose(search);
	return ok;
}

static BOOL migrate(BOOL remove_clear)
{
	static const WCHAR pattern[] = L"\\pWhelk\\*";
	WIN32_FIND_DATAW item;
	HANDLE search = FindFirstFileW(pattern, &item);
	WCHAR name[RECORD_NAME_LIMIT + 1], path[MAX_PATH];
	unsigned char *buffer = NULL;
	DWORD length;
	BOOL ok = TRUE;

	if (search == INVALID_HANDLE_VALUE)
		return missing(GetLastError()) || GetLastError() == ERROR_NO_MORE_FILES;
	buffer = LocalAlloc(LMEM_FIXED, RECORD_LIMIT);
	ok = buffer != NULL;
	if (ok) {
		do {
			if (!(item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && normalize_name(item.cFileName, name)) {
				join(path, L"\\pWhelk\\", item.cFileName);
				if (remove_clear) {
					/* A restart may find legacy files left after the key was committed. */
					if (!read_record(name, buffer, RECORD_LIMIT, &length) ||
					    !delete_if_present(path))
						ok = FALSE;
				} else if (!vault_read(path, buffer, RECORD_LIMIT, &length) ||
				    !write_record(name, buffer, length, CREATE_ALWAYS)) {
					ok = FALSE;
					break;
				}
			}
		} while (FindNextFileW(search, &item));
		if (ok && GetLastError() != ERROR_NO_MORE_FILES)
			ok = FALSE;
	}
	FindClose(search);
	if (buffer) {
		SecureZeroMemory(buffer, RECORD_LIMIT);
		LocalFree(buffer);
	}
	return ok;
}

static BOOL legacy_files_present(void)
{
	WIN32_FIND_DATAW item;
	HANDLE search = FindFirstFileW(L"\\pWhelk\\*", &item);
	WCHAR name[RECORD_NAME_LIMIT + 1];
	BOOL present;

	if (search == INVALID_HANDLE_VALUE)
		return !missing(GetLastError()) && GetLastError() != ERROR_NO_MORE_FILES;
	do {
		present = !(item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
		          normalize_name(item.cFileName, name);
	} while (!present && FindNextFileW(search, &item));
	if (!present)
		present = GetLastError() != ERROR_NO_MORE_FILES;
	FindClose(search);
	return present;
}

static BOOL sealed_files_present(void)
{
	WIN32_FIND_DATAW item;
	HANDLE search = FindFirstFileW(L"\\pWhelk\\vault\\*", &item);
	BOOL present;

	if (search == INVALID_HANDLE_VALUE)
		return !missing(GetLastError()) && GetLastError() != ERROR_NO_MORE_FILES;
	do {
		present = lstrcmpiW(item.cFileName, L".") && lstrcmpiW(item.cFileName, L"..");
	} while (!present && FindNextFileW(search, &item));
	if (!present)
		present = GetLastError() != ERROR_NO_MORE_FILES;
	FindClose(search);
	return present;
}

BOOL vault_orphaned(void)
{
	if (vault_exists() || !sealed_files_present())
		return FALSE;
	/* An interrupted first setup still has the marker and the plain files. */
	return path_state(setup_path) != 1 || !legacy_files_present();
}

BOOL vault_enable(LPCWSTR password, BOOL discard, LPCWSTR *error)
{
	*error = NULL;
	if (vault_exists()) {
		*error = L"Passphrase protection is already set";
		return FALSE;
	}
	if (!discard && vault_orphaned()) {
		*error = L"Encrypted files from an earlier passphrase are still there";
		return FALSE;
	}
	if (!ensure_directory(data_dir) || !ensure_directory(sealed_dir) || !clear_stage() ||
	    !write_all(setup_path, "", 1, CREATE_ALWAYS)) {
		*error = L"Could not prepare the vault folder";
		return FALSE;
	}
	if (!ssh_runtime_start(error))
		return FALSE;
	if (_libssh2_mbedtls_random(master, KEY_SIZE)) {
		*error = L"Could not get randomness for the vault";
		vault_clear();
		return FALSE;
	}
	if (!migrate(FALSE)) {
		*error = L"Could not encrypt the saved files. The original files are still in the pWhelk folder.";
		vault_clear();
		return FALSE;
	}
	if (!write_header(password, CREATE_NEW, error)) {
		vault_clear();
		return FALSE;
	}
	unlocked = TRUE;
	DeleteFileW(setup_path);
	cleanup_pending = !migrate(TRUE) || legacy_files_present();
	if (cleanup_pending)
		*error = L"Protected copies were saved. Some original files could not be removed from the pWhelk folder.";
	return TRUE;
}

BOOL vault_change(LPCWSTR old_password, LPCWSTR new_password, LPCWSTR *error)
{
	unsigned char old_key[KEY_SIZE];
	BOOL verified;

	*error = NULL;
	verified = unlocked && unlock_key(old_password, old_key) && equal_bytes(master, old_key, sizeof master);
	SecureZeroMemory(old_key, sizeof old_key);
	if (!verified) {
		*error = L"Could not verify the old passphrase";
		return FALSE;
	}
	if (!ssh_runtime_start(error))
		return FALSE;
	return write_header(new_password, CREATE_ALWAYS, error);
}
