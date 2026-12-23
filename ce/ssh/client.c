#include <windows.h>
#include <winsock.h>
#include "vault.h"
#include "profiles.h"
#include "client.h"
#include "dialog.h"
#include "ssh-api.h"
#include "forward.h"
#include "files.h"
#include "keyfile.h"
#include "include/errno.h"

#define KEY_PATH 240
#define KEY_LIMIT 16384
#define SECRET_LIMIT 128
/* A server's own prompt, after the host name. */
#define PROMPT_LIMIT 115
#define LABEL_LIMIT (PROFILE_HOST + PROMPT_LIMIT + 16)
#define AUTH_TIMEOUT 90000UL
/* Seconds, in effect never. An open libssh2 gave up on could be answered later
 * and be taken for the next one, so only the timeouts in this app apply. */
#define LIBSSH2_READ_WAIT 0x3fffffffL
#define SSH_WINDOW 65536
#define SSH_PACKET 16384

enum { PHASE_HANDSHAKE, PHASE_METHODS, PHASE_AUTH, PHASE_CHANNEL, PHASE_PTY, PHASE_SHELL, PHASE_READY, PHASE_GATEWAY };
enum { AUTH_PASSWORD, AUTH_INTERACTIVE, AUTH_KEY };
enum { RETRY_NONE, RETRY_RESIZE, RETRY_WRITE, RETRY_READ };

typedef struct Gateway {
	unsigned char to_target[4096], from_target[4096];
	int to_count, to_offset, from_count, from_offset, writing;
	BOOL reading;
} Gateway;

struct SshClient {
	HWND window;
	SOCKET socket;
	LIBSSH2_SESSION *session;
	LIBSSH2_CHANNEL *channel;
	DWORD started;
	unsigned short phase, port;
	int auth, columns, rows, requested_columns, requested_rows;
	BOOL cancelled, forward_held, gateway_only;
	Gateway *gateway;
	SshClient *parent;
	Forward *forward;
	Files *files;
	LPCWSTR forward_note;
	int retry;
	WCHAR host[PROFILE_HOST], username[PROFILE_USER], key_path[KEY_PATH + 5];
	char user[3 * PROFILE_USER], secret[3 * SECRET_LIMIT];
	char *public_key, *private_key;
	unsigned int public_size, private_size;
	int write_count;
	unsigned char write_buffer[1024];
};

extern BOOL ssh_runtime_start(LPCWSTR *status);
extern void *ssh_ce_realloc(void *, unsigned int);
extern void *SecureZeroMemory(void *, unsigned int);
extern int mbedtls_sha256(const unsigned char *, unsigned int, unsigned char *, int);
extern void *calloc(unsigned int, unsigned int);
extern void free(void *);
extern unsigned int strlen(const char *);
extern int memcmp(const void *, const void *, unsigned int);
extern void *memcpy(void *, const void *, unsigned int);
extern void *memmove(void *, const void *, unsigned int);

static void copy_text(WCHAR *output, LPCWSTR input, int capacity)
{
	while (--capacity && *input)
		*output++ = *input++;
	*output = 0;
}

static int utf8(LPCWSTR text, char *out, int capacity)
{
	int count = 0;
	unsigned long value;

	while (*text) {
		value = *text++;
		if (value >= 0xd800 && value <= 0xdbff && *text >= 0xdc00 && *text <= 0xdfff) {
			value = 0x10000 + ((value - 0xd800) << 10) + (*text++ - 0xdc00);
		} else if (value >= 0xd800 && value <= 0xdfff)
			return -1;
		if (value >= 0x10000) {
			if (capacity - count <= 4)
				return -1;
			out[count++] = (char)(0xf0 | (value >> 18));
			out[count++] = (char)(0x80 | ((value >> 12) & 63));
		} else if (value >= 0x800) {
			if (capacity - count <= 3)
				return -1;
			out[count++] = (char)(0xe0 | (value >> 12));
		} else if (value >= 0x80) {
			if (capacity - count <= 2)
				return -1;
			out[count++] = (char)(0xc0 | (value >> 6));
			out[count++] = (char)(0x80 | (value & 63));
			continue;
		} else {
			if (capacity - count <= 1)
				return -1;
			out[count++] = (char)value;
			continue;
		}
		out[count++] = (char)(0x80 | ((value >> 6) & 63));
		out[count++] = (char)(0x80 | (value & 63));
	}
	out[count] = 0;
	return count;
}

static void *allocate(unsigned int size, void **context)
{
	(void)context;
	return calloc(1, size);
}

static void release(void *pointer, void **context)
{
	(void)context;
	if (pointer) {
		SecureZeroMemory(pointer, LocalSize(pointer));
		free(pointer);
	}
}

static void *resize(void *pointer, unsigned int size, void **context)
{
	(void)context;
	return ssh_ce_realloc(pointer, size);
}

static int read_file(LPCWSTR path, void *output, DWORD capacity, DWORD *count)
{
	HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	BOOL read;
	DWORD error;

	if (file == INVALID_HANDLE_VALUE) {
		error = GetLastError();
		return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : -1;
	}
	read = ReadFile(file, output, capacity, count, NULL);
	CloseHandle(file);
	return read ? 1 : -1;
}

static int read_record(LPCWSTR path, void *output, DWORD capacity, DWORD *count)
{
	DWORD error;

	if (vault_read(path, output, capacity, count))
		return 1;
	error = GetLastError();
	return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? 0 : -1;
}

static BOOL record_path(WCHAR *path, LPCWSTR prefix, const char *name, int count)
{
	static const WCHAR hex[] = L"0123456789abcdef";
	unsigned char digest[32];
	unsigned int index;

	if (mbedtls_sha256((const unsigned char *)name, count, digest, 0))
		return FALSE;
	while (*prefix)
		*path++ = *prefix++;
	for (index = 0; index < sizeof digest; ++index) {
		*path++ = hex[digest[index] >> 4];
		*path++ = hex[digest[index] & 15];
	}
	*path = 0;
	return TRUE;
}

static void fingerprint(WCHAR *display, const unsigned char *hash)
{
	static const WCHAR digits[] = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	unsigned int i, bits = 0, word = 0;

	for (i = 0; i < 32; ++i) {
		word = (word << 8) | hash[i];
		bits += 8;
		while (bits >= 6) {
			bits -= 6;
			*display++ = digits[(word >> bits) & 63];
		}
	}
	if (bits)
		*display++ = digits[(word << (6 - bits)) & 63];
	*display = 0;
}

static int question(SshClient *client, LPCWSTR text, LPCWSTR title, UINT style)
{
	int answer;

	network_pause();
	answer = MessageBoxW(client->window, text, title, style);
	network_resume();
	return answer;
}

/* Puts the host that's asking on the line above a question. */
static void host_label(SshClient *client, WCHAR *label, LPCWSTR text)
{
	wsprintfW(label, L"%s: %s\r\n%s", client->gateway_only ? L"Jump host" : L"Host", client->host, text);
}

static BOOL check_host_key(SshClient *client, LPCWSTR *status)
{
	const unsigned char *hash = (const unsigned char *)libssh2_hostkey_hash(client->session, HASH_SHA256);
	unsigned char saved[33];
	char name[3 * PROFILE_HOST + 2];
	WCHAR path[96], stored[MAX_PATH], new_fp[44], old_fp[44], message[700];
	int length, mode, answer;
	DWORD count;
	unsigned int i;

	length = utf8(client->host, name, sizeof name - 2);
	if (!hash || length < 1) {
		*status = L"Could not read SSH host key";
		return FALSE;
	}
	for (i = 0; i < (unsigned int)length; ++i)
		if (name[i] >= 'A' && name[i] <= 'Z')
			name[i] += 'a' - 'A';
	name[length++] = (char)(client->port >> 8);
	name[length++] = (char)client->port;
	if (!record_path(path, L"\\pWhelk\\host-", name, length)) {
		*status = L"Could not locate host key record";
		return FALSE;
	}
	mode = read_record(path, saved, sizeof saved, &count);
	if (mode < 0 || (mode > 0 && count != sizeof saved - 1)) {
		*status = L"SSH host key record cannot be read";
		return FALSE;
	}
	if (mode > 0 && !memcmp(saved, hash, 32))
		return TRUE;

	fingerprint(new_fp, hash);
	if (mode > 0) {
		fingerprint(old_fp, saved);
		wsprintfW(message, L"The saved host key for %s:%u changed.\r\n\r\n"
			L"Saved SHA256:%s\r\nNew SHA256:%s\r\n\r\n"
			L"Check the new key separately before removing\r\n%s",
			client->host, client->port, old_fp, new_fp,
			vault_storage_path(path, stored, MAX_PATH) ? stored : path);
		question(client, message, L"SSH Host Key Changed", MB_OK | MB_ICONEXCLAMATION);
		*status = L"SSH host key changed";
		return FALSE;
	}
	wsprintfW(message, L"Trust the host key for %s:%u?\r\n\r\nSHA256:%s\r\n\r\n"
		L"Compare the fingerprint before choosing Yes.", client->host, client->port, new_fp);
	answer = question(client, message, L"SSH Host Key", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION);
	if (answer != IDYES) {
		*status = L"SSH host key was declined";
		return FALSE;
	}
	if (!vault_write(path, hash, 32, CREATE_NEW)) {
		*status = L"Could not save the SSH host key";
		return FALSE;
	}
	return TRUE;
}

static BOOL secret_prompt(SshClient *client, LPCWSTR title, LPCWSTR request, BOOL secret,
                          char *out, int capacity)
{
	WCHAR text[SECRET_LIMIT], label[LABEL_LIMIT];
	BOOL ok;

	text[0] = 0;
	host_label(client, label, request);
	ok = ssh_prompt(client->window, title, label, secret, text, SECRET_LIMIT);
	if (ok)
		ok = utf8(text, out, capacity) >= 0;
	SecureZeroMemory(text, sizeof text);
	return ok;
}

static void interactive(const char *name, int name_length, const char *instruction,
                        int instruction_length, int count, const SshPrompt *requests,
                        SshResponse *responses, void **abstract)
{
	SshClient *client = (SshClient *)*abstract;
	WCHAR label[PROMPT_LIMIT];
	char code[3 * SECRET_LIMIT];
	int index, byte, length;

	(void)name;
	(void)name_length;
	(void)instruction;
	(void)instruction_length;
	if (count > 8)
		client->cancelled = TRUE;
	for (index = 0; index < count && !client->cancelled; ++index) {
		for (byte = 0; byte < sizeof label / sizeof label[0] - 1 &&
		     byte < (int)requests[index].length; ++byte) {
			unsigned char ch = requests[index].text[byte];
			label[byte] = ch >= 32 && ch < 127 ? ch : L' ';
		}
		label[byte] = 0;
		if (!secret_prompt(client, L"SSH Keyboard-interactive", label, !requests[index].echo,
		                   code, sizeof code)) {
			client->cancelled = TRUE;
			break;
		}
		length = strlen(code);
		responses[index].text = allocate(length + 1, NULL);
		if (!responses[index].text)
			client->cancelled = TRUE;
		else {
			memcpy(responses[index].text, code, length + 1);
			responses[index].length = length;
		}
		SecureZeroMemory(code, sizeof code);
	}
	SecureZeroMemory(code, sizeof code);
	if (client->cancelled)
		shutdown(client->socket, 2);
}

static BOOL offered(const char *list, const char *method)
{
	unsigned int size = strlen(method);

	while (*list) {
		const char *next = list;
		while (*next && *next != ',')
			++next;
		if (next - list == (int)size && !memcmp(list, method, size))
			return TRUE;
		list = *next ? next + 1 : next;
	}
	return FALSE;
}

static BOOL identity_path(SshClient *client, WCHAR *path)
{
	return record_path(path, L"\\pWhelk\\identity-", client->user, strlen(client->user));
}

/* Returns the bcrypt rounds, or 0 if it isn't an encrypted key this app takes. */
static unsigned long encrypted_key(SshClient *client)
{
	static const char banner[] = "-----BEGIN OPENSSH PRIVATE KEY-----";
	const char *first, *last;
	char *decoded = NULL;
	unsigned int count = 0;
	unsigned long rounds = 0;

	if (client->private_size <= sizeof banner || memcmp(client->private_key, banner, sizeof banner - 1))
		return 0;
	first = client->private_key + sizeof banner - 1;
	while (*first == '\r' || *first == '\n')
		++first;
	for (last = first; *last && *last != '-'; ++last)
		;
	if (libssh2_base64_decode(client->session, &decoded, &count, first, last - first) ||
	    !keyfile_rounds((const unsigned char *)decoded, count, &rounds))
		rounds = 0;
	release(decoded, NULL);
	return rounds;
}

static char *read_key(LPCWSTR path, unsigned int *length)
{
	DWORD count;
	char *key = allocate(KEY_LIMIT + 1, NULL);
	if (!key)
		return NULL;
	if (read_file(path, key, KEY_LIMIT + 1, &count) == 1 && count && count <= KEY_LIMIT) {
		key[count] = 0;
		*length = count;
		return key;
	}
	release(key, NULL);
	return NULL;
}

static BOOL load_identity(SshClient *client, LPCWSTR *status)
{
	WCHAR path[96], label[LABEL_LIMIT], *end;
	DWORD count;
	unsigned long rounds;
	BOOL okay;

	client->key_path[0] = 0;
	if (identity_path(client, path) &&
	    (read_record(path, client->key_path, KEY_PATH * sizeof(WCHAR), &count) != 1 ||
	     count < 2 || (count & 1) || client->key_path[count / 2 - 1] != 0))
		client->key_path[0] = 0;

	host_label(client, label, L"Path to encrypted ECDSA key");
	okay = ssh_prompt(client->window, L"SSH Identity", label,
	                  FALSE, client->key_path, KEY_PATH);
	if (!okay || !client->key_path[0]) {
		*status = L"SSH login cancelled";
		return FALSE;
	}
	client->private_key = read_key(client->key_path, &client->private_size);
	rounds = client->private_key ? encrypted_key(client) : 0;
	if (!rounds) {
		*status = L"Use an encrypted OpenSSH AES-256-CTR key";
		return FALSE;
	}
	if (rounds > KEY_ROUNDS_LIMIT) {
		*status = L"Key has too many rounds. Lower them with ssh-keygen -p -a 24";
		return FALSE;
	}
	for (end = client->key_path; *end; ++end)
		;
	end[0] = L'.'; end[1] = L'p'; end[2] = L'u'; end[3] = L'b'; end[4] = 0;
	client->public_key = read_key(client->key_path, &client->public_size);
	*end = 0;
	if (!client->public_key || client->public_size < 20 ||
	    memcmp(client->public_key, "ecdsa-sha2-nistp256 ", 20)) {
		*status = L"An ECDSA P-256 .pub file is required";
		return FALSE;
	}
	if (!secret_prompt(client, L"SSH Identity", L"Key passphrase", TRUE, client->secret,
	                   sizeof client->secret) || !client->secret[0]) {
		*status = L"SSH login cancelled";
		return FALSE;
	}
	return TRUE;
}

static BOOL select_method(SshClient *client, const char *list, LPCWSTR *status)
{
	int choices[3], count = 0;
	BOOL has_saved = FALSE;
	WCHAR path[96], label[LABEL_LIMIT];
	DWORD read;

	if (identity_path(client, path))
		has_saved = read_record(path, client->key_path, KEY_PATH * sizeof(WCHAR), &read) == 1 && read;
	if (has_saved && offered(list, "publickey"))
		choices[count++] = AUTH_KEY;
	if (offered(list, "password"))
		choices[count++] = AUTH_PASSWORD;
	if (offered(list, "keyboard-interactive"))
		choices[count++] = AUTH_INTERACTIVE;
	if (!has_saved && offered(list, "publickey"))
		choices[count++] = AUTH_KEY;
	if (!count) {
		*status = L"No supported SSH login method";
		return FALSE;
	}
	if (count == 1)
		client->auth = choices[0];
	else {
		host_label(client, label, L"Authentication method");
		client->auth = ssh_method(client->window, label, choices, count);
	}
	if (client->auth < 0) {
		*status = L"SSH login cancelled";
		return FALSE;
	}
	if (client->auth == AUTH_PASSWORD &&
	    !secret_prompt(client, L"SSH Login", L"Password", TRUE, client->secret, sizeof client->secret)) {
		*status = L"SSH login cancelled";
		return FALSE;
	}
	return client->auth != AUTH_KEY || load_identity(client, status);
}

static int socket_read(SOCKET socket, void *data, unsigned int count, int flags, void **context)
{
	fd_set readable;
	struct timeval timeout;
	int result, error;

	(void)context;
	/* CE Winsock can wait on a repeated recv after the available packet drains. */
	readable.fd_count = 1;
	readable.fd_array[0] = socket;
	timeout.tv_sec = timeout.tv_usec = 0;
	result = select(0, &readable, NULL, NULL, &timeout);
	if (!result)
		return -EAGAIN;
	if (result != SOCKET_ERROR)
		result = recv(socket, (char *)data, count, flags);
	if (result != SOCKET_ERROR)
		return result;
	error = WSAGetLastError();
	return error == WSAEWOULDBLOCK || error == WSAEINTR ? -EAGAIN : -EIO;
}

static int routed_read(SOCKET socket, void *data, unsigned int capacity, int flags, void **context)
{
	SshClient *client = (SshClient *)*context;
	Gateway *pipe = client->parent->gateway;
	int count = pipe->from_count - pipe->from_offset;

	(void)socket;
	(void)flags;
	if (!count)
		return -EAGAIN;
	if ((unsigned int)count > capacity)
		count = capacity;
	memcpy(data, pipe->from_target + pipe->from_offset, count);
	pipe->from_offset += count;
	if (pipe->from_offset == pipe->from_count)
		pipe->from_offset = pipe->from_count = 0;
	return count;
}

static int routed_write(SOCKET socket, const void *data, unsigned int length, int flags, void **context)
{
	SshClient *client = (SshClient *)*context;
	Gateway *pipe = client->parent->gateway;

	(void)socket;
	(void)flags;
	/* Keep the bytes at the same address until libssh2 finishes a partial send. */
	if (!pipe->writing && pipe->to_offset) {
		pipe->to_count -= pipe->to_offset;
		memmove(pipe->to_target, pipe->to_target + pipe->to_offset, pipe->to_count);
		pipe->to_offset = 0;
	}
	if (length > sizeof pipe->to_target - pipe->to_count)
		length = sizeof pipe->to_target - pipe->to_count;
	if (!length)
		return -EAGAIN;
	memcpy(pipe->to_target + pipe->to_count, data, length);
	pipe->to_count += length;
	return length;
}

static SshClient *start_client(HWND window, SOCKET connection, LPCWSTR host, unsigned short port,
                              LPCWSTR user, BOOL gateway, SshClient *parent, LPCWSTR *status)
{
	SshClient *client;

	if (!ssh_runtime_start(status))
		return NULL;
	client = allocate(sizeof *client, NULL);
	if (!client) {
		*status = L"Could not allocate SSH session";
		return NULL;
	}
	client->window = window;
	client->socket = connection;
	client->port = port;
	client->parent = parent;
	client->gateway_only = gateway;
	copy_text(client->host, host, PROFILE_HOST);
	copy_text(client->username, user, PROFILE_USER);
	client->started = network_ticks();
	client->session = libssh2_session_init_ex(allocate, release, resize, client);
	if (!client->session || libssh2_session_method_pref(client->session, METHOD_KEX, "ecdh-sha2-nistp256") ||
	    libssh2_session_method_pref(client->session, METHOD_HOSTKEY, "ecdsa-sha2-nistp256,rsa-sha2-256,rsa-sha2-512") ||
	    libssh2_session_method_pref(client->session, METHOD_CRYPT_CS, "chacha20-poly1305@openssh.com,aes128-ctr,aes256-ctr") ||
	    libssh2_session_method_pref(client->session, METHOD_CRYPT_SC, "chacha20-poly1305@openssh.com,aes128-ctr,aes256-ctr") ||
	    libssh2_session_method_pref(client->session, METHOD_MAC_CS, "hmac-sha2-256,hmac-sha2-512") ||
	    libssh2_session_method_pref(client->session, METHOD_MAC_SC, "hmac-sha2-256,hmac-sha2-512")) {
		*status = L"Could not select SSH algorithms";
		ssh_stop(client);
		return NULL;
	}
	libssh2_session_set_blocking(client->session, 0);
	libssh2_session_set_read_timeout(client->session, LIBSSH2_READ_WAIT);
	libssh2_session_callback_set2(client->session, SSH_CALLBACK_RECV,
		(SshCallback *)(parent ? routed_read : socket_read));
	if (parent)
		libssh2_session_callback_set2(client->session, SSH_CALLBACK_SEND, (SshCallback *)routed_write);
	*status = L"Negotiating SSH";
	return client;
}

SshClient *ssh_start(HWND window, SOCKET connection, LPCWSTR host, unsigned short port,
                     LPCWSTR user, LPCWSTR *status)
{
	return start_client(window, connection, host, port, user, FALSE, NULL, status);
}

SshClient *ssh_start_gateway(HWND window, SOCKET connection, LPCWSTR host, unsigned short port,
                             LPCWSTR user, LPCWSTR *status)
{
	return start_client(window, connection, host, port, user, TRUE, NULL, status);
}

SshClient *ssh_start_via(SshClient *gateway, LPCWSTR host, unsigned short port, LPCWSTR user, LPCWSTR *status)
{
	return start_client(gateway->window, gateway->socket, host, port, user, FALSE, gateway, status);
}

int ssh_gateway_open(SshClient *gateway, LPCWSTR target, unsigned int port, LPCWSTR *status)
{
	char host[3 * PROFILE_HOST];

	if (!gateway->gateway) {
		gateway->gateway = (Gateway *)allocate(sizeof *gateway->gateway, NULL);
		if (!gateway->gateway) {
			*status = L"Could not allocate SSH jump buffers";
			return -1;
		}
	}
	if (utf8(target, host, sizeof host) <= 0) {
		*status = L"Invalid SSH target host";
		return -1;
	}
	gateway->channel = libssh2_channel_direct_tcpip_ex(gateway->session, host, port, "127.0.0.1", 0);
	if (gateway->channel)
		return 1;
	if (libssh2_session_last_errno(gateway->session) == SSH_AGAIN)
		return 0;
	*status = L"Jump host refused the target connection";
	return -1;
}

int ssh_gateway_pump(SshClient *gateway)
{
	Gateway *pipe = gateway->gateway;
	int result;

	if (!pipe->reading && pipe->to_count > pipe->to_offset) {
		if (!pipe->writing)
			pipe->writing = pipe->to_count - pipe->to_offset;
		result = libssh2_channel_write_ex(gateway->channel, 0,
			(const char *)pipe->to_target + pipe->to_offset, pipe->writing);
		if (result == SSH_AGAIN) {
			if (libssh2_session_block_directions(gateway->session) & SSH_BLOCK_OUTBOUND)
				return 0;
		} else {
			pipe->writing = 0;
			if (result <= 0)
				return -1;
			pipe->to_offset += result;
			if (pipe->to_offset == pipe->to_count)
				pipe->to_offset = pipe->to_count = 0;
		}
	}
	if (pipe->from_offset == pipe->from_count) {
		result = libssh2_channel_read_ex(gateway->channel, 0, (char *)pipe->from_target, sizeof pipe->from_target);
		pipe->reading = result == SSH_AGAIN &&
			(libssh2_session_block_directions(gateway->session) & SSH_BLOCK_OUTBOUND);
		if (result > 0) {
			pipe->from_offset = 0;
			pipe->from_count = result;
		} else if ((result < 0 && result != SSH_AGAIN) || libssh2_channel_eof(gateway->channel))
			return -1;
	}
	return 0;
}

static int closed_io(SOCKET socket, void *buffer, unsigned int count, int flags, void **context)
{
	(void)socket;
	(void)buffer;
	(void)count;
	(void)flags;
	(void)context;
	return -EIO;
}

void ssh_stop(SshClient *client)
{
	forward_destroy(client->forward);
	if (client->session) {
		libssh2_session_callback_set2(client->session, SSH_CALLBACK_RECV, (SshCallback *)closed_io);
		libssh2_session_callback_set2(client->session, SSH_CALLBACK_SEND, (SshCallback *)closed_io);
		ssh_ce_drop_pending(client->session);
		files_destroy(client->files);
		libssh2_session_free(client->session);
	}
	release(client->private_key, NULL);
	release(client->public_key, NULL);
	release(client->gateway, NULL);
	release(client, NULL);
}

static int authenticate(SshClient *client)
{
	WCHAR path[96], *end;
	int result;
	BOOL saved;
	unsigned int length = strlen(client->user);

	switch (client->auth) {
	case AUTH_PASSWORD:
		result = libssh2_userauth_password_ex(client->session, client->user, length,
			client->secret, strlen(client->secret), NULL);
		break;
	case AUTH_KEY:
		/* Unlocking the key can take most of a minute, with every session held up. */
		network_pause();
		result = libssh2_userauth_publickey_frommemory(client->session, client->user, length,
			client->public_key, client->public_size, client->private_key, client->private_size, client->secret);
		network_resume();
		break;
	default:
		result = libssh2_userauth_keyboard_interactive_ex(client->session, client->user, length, interactive);
	}
	if (result != SSH_AGAIN || client->cancelled) {
		SecureZeroMemory(client->secret, sizeof client->secret);
		release(client->private_key, NULL);
		release(client->public_key, NULL);
		client->private_key = client->public_key = NULL;
	}
	if (!result && client->auth == AUTH_KEY) {
		for (end = client->key_path; *end; ++end)
			;
		saved = identity_path(client, path) &&
			vault_write(path, client->key_path, (end - client->key_path + 1) * sizeof(WCHAR), CREATE_ALWAYS);
		if (!saved)
			question(client, L"Signed in, but could not save the key path.", L"SSH Identity",
				MB_OK | MB_ICONEXCLAMATION);
	}
	return result;
}

static BOOL prompt_user(SshClient *client)
{
	WCHAR label[LABEL_LIMIT];
	BOOL okay = TRUE;

	if (!client->username[0]) {
		host_label(client, label, L"Username");
		okay = ssh_prompt(client->window, L"SSH Login", label, FALSE, client->username, PROFILE_USER);
	}
	return okay && utf8(client->username, client->user, sizeof client->user) > 0;
}

int ssh_advance(SshClient *client, int columns, int rows, LPCWSTR *status)
{
	/* VERASE is ^H, as Backspace sends it. */
	static const char modes[] = {3, 0, 0, 0, 8, 0};
	int result;
	const char *methods;

	if (network_ticks() - client->started >= AUTH_TIMEOUT) {
		*status = L"SSH login timed out";
		return -1;
	}
	switch (client->phase) {
	case PHASE_HANDSHAKE:
		result = libssh2_session_handshake(client->session, client->socket);
		if (result == SSH_AGAIN)
			return 0;
		if (result) {
			*status = L"SSH key exchange failed";
			return -1;
		}
		if (!check_host_key(client, status))
			return -1;
		if (!prompt_user(client)) {
			*status = L"SSH login cancelled";
			return -1;
		}
		client->phase = PHASE_METHODS;
		client->started = network_ticks();
		*status = L"Starting SSH login";
		return 0;
	case PHASE_METHODS:
		methods = libssh2_userauth_list(client->session, client->user, strlen(client->user));
		if (!methods) {
			if (libssh2_userauth_authenticated(client->session)) {
				client->phase = client->gateway_only ? PHASE_GATEWAY : PHASE_CHANNEL;
				return 0;
			}
			if (libssh2_session_last_errno(client->session) == SSH_AGAIN)
				return 0;
			*status = L"SSH server refused login";
			return -1;
		}
		if (!select_method(client, methods, status))
			return -1;
		client->phase = PHASE_AUTH;
		client->started = network_ticks();
		return 0;
	case PHASE_AUTH:
		result = authenticate(client);
		if (client->cancelled) {
			*status = L"SSH login cancelled";
			return -1;
		}
		if (result == SSH_AGAIN)
			return 0;
		if (result) {
			*status = L"SSH authentication failed";
			return -1;
		}
		client->phase = client->gateway_only ? PHASE_GATEWAY : PHASE_CHANNEL;
		*status = client->gateway_only ? L"Opening SSH jump channel" : L"Opening SSH terminal";
		return 0;
	case PHASE_CHANNEL:
		client->channel = libssh2_channel_open_ex(client->session, "session", 7,
			SSH_WINDOW, SSH_PACKET, NULL, 0);
		if (!client->channel) {
			if (libssh2_session_last_errno(client->session) == SSH_AGAIN)
				return 0;
			*status = L"SSH server refused a session";
			return -1;
		}
		client->requested_columns = columns;
		client->requested_rows = rows;
		client->phase = PHASE_PTY;
		return 0;
	case PHASE_PTY:
		result = libssh2_channel_request_pty_ex(client->channel, "vt100", 5, modes, sizeof modes,
			client->requested_columns, client->requested_rows, 0, 0);
		if (result == SSH_AGAIN)
			return 0;
		if (result) {
			*status = L"SSH server refused the terminal";
			return -1;
		}
		client->columns = client->requested_columns;
		client->rows = client->requested_rows;
		client->phase = PHASE_SHELL;
		return 0;
	case PHASE_SHELL:
		libssh2_channel_handle_extended_data2(client->channel, SSH_DATA_MERGE);
		result = libssh2_channel_process_startup(client->channel, "shell", 5, NULL, 0);
		if (result == SSH_AGAIN)
			return 0;
		if (result) {
			*status = L"SSH server refused the shell";
			return -1;
		}
		client->phase = PHASE_READY;
		*status = L"Connected (SSH)";
		return 1;
	default:
		return 1;
	}
}

static int write_channel(SshClient *client, const unsigned char *data, int count)
{
	int result;
	if (!client->write_count) {
		if (count > sizeof client->write_buffer)
			count = sizeof client->write_buffer;
		memcpy(client->write_buffer, data, count);
		client->write_count = count;
	}
	result = libssh2_channel_write_ex(client->channel, 0, (const char *)client->write_buffer, client->write_count);
	if (result == SSH_AGAIN) {
		if (libssh2_session_block_directions(client->session) & SSH_BLOCK_OUTBOUND)
			client->retry = RETRY_WRITE;
		return 0;
	}
	SecureZeroMemory(client->write_buffer, client->write_count);
	client->write_count = 0;
	return result;
}

static int resize_channel(SshClient *client, int columns, int rows)
{
	int result;
	if (client->retry != RETRY_RESIZE) {
		if (columns == client->columns && rows == client->rows)
			return 0;
		client->requested_columns = columns;
		client->requested_rows = rows;
	}
	result = libssh2_channel_request_pty_size_ex(client->channel, client->requested_columns,
		client->requested_rows, 0, 0);
	if (result == SSH_AGAIN) {
		client->retry = RETRY_RESIZE;
		return 0;
	}
	if (!result) {
		client->retry = RETRY_NONE;
		client->columns = client->requested_columns;
		client->rows = client->requested_rows;
	}
	return result;
}

BOOL ssh_start_forward(SshClient *client, int mode, unsigned short listen_port,
                       LPCWSTR host, unsigned short port)
{
	char destination[256];

	if (!client || client->phase != PHASE_READY || client->forward ||
	    utf8(host, destination, sizeof destination) < 0)
		return FALSE;
	client->forward = forward_start(mode, listen_port, destination, port);
	return client->forward != NULL;
}

void ssh_stop_forward(SshClient *client)
{
	if (client)
		forward_stop(client->forward);
}

LPCWSTR ssh_forward_status(SshClient *client)
{
	if (!client)
		return L"No SSH session";
	if (client->forward)
		return forward_status(client->forward);
	return client->forward_note ? client->forward_note : L"No SSH forward";
}

BOOL ssh_files_start(SshClient *client, int operation, LPCWSTR local, LPCWSTR remote, HWND list)
{
	char path[768];
	Files *files;

	if (!client || client->phase != PHASE_READY || utf8(remote, path, sizeof path) <= 0)
		return FALSE;
	files = files_start(client->files, operation, local, path, list);
	if (!files)
		return FALSE;
	client->files = files;
	return TRUE;
}

void ssh_files_cancel(SshClient *client)
{
	files_cancel(client->files);
}

BOOL ssh_files_busy(SshClient *client)
{
	return files_busy(client->files);
}

BOOL ssh_files_opened(SshClient *client)
{
	return files_opened(client->files);
}

LPCWSTR ssh_files_status(SshClient *client)
{
	return files_status(client->files);
}

int ssh_pump(SshClient *client, unsigned char *input, int capacity,
             const unsigned char *output, int queued, int columns, int rows,
             int *written, LPCWSTR *error)
{
	int previously = client->retry;
	int result;

	*written = 0;
	if (files_busy(client->files) && !client->forward_held && previously == RETRY_NONE &&
	    !(forward_opening(client->forward) && files_wait(client->files))) {
		if (files_pump(client->files, client->session) < 0) {
			*error = L"SFTP timed out";
			return -1;
		}
		return 0;
	}
	if (client->forward && (client->forward_held || previously == RETRY_NONE)) {
		result = forward_pump(client->forward, client->session, &client->forward_held);
		if (result) {
			client->forward_note = forward_status(client->forward);
			forward_destroy(client->forward);
			client->forward = NULL;
		}
		if (client->forward_held)
			return 0;
	}
	/* libssh2 needs the same operation to finish sending a partial packet. */
	if (previously == RETRY_RESIZE || previously == RETRY_NONE) {
		if (resize_channel(client, columns, rows)) {
			*error = L"SSH PTY resize failed";
			return -1;
		}
		if (client->retry == RETRY_RESIZE)
			return 0;
	}
	if (previously != RETRY_READ && queued) {
		client->retry = RETRY_NONE;
		*written = write_channel(client, output, queued);
		if (*written < 0) {
			*error = L"SSH write failed";
			return -1;
		}
		if (client->retry == RETRY_WRITE)
			return 0;
	}
	client->retry = RETRY_NONE;
	result = libssh2_channel_read_ex(client->channel, 0, (char *)input, capacity);
	if (libssh2_session_block_directions(client->session) & SSH_BLOCK_OUTBOUND)
		client->retry = RETRY_READ;
	if (result > 0)
		return result;
	if (result < 0 && result != SSH_AGAIN) {
		*error = L"SSH read failed";
		return -1;
	}
	if (libssh2_channel_eof(client->channel)) {
		*error = L"Remote SSH session closed";
		return -1;
	}
	return 0;
}
