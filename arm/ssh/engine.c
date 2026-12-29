#include "api.h"
#include "../pm_arm.h"
#include <stdlib.h>
#include <string.h>
#include <libssh2.h>
#include <mbedtls/platform.h>
#include <mbedtls/sha512.h>

extern int pw_closing;
int _libssh2_mbedtls_random(unsigned char *, size_t);
void ssh_ce_drop_pending(LIBSSH2_SESSION *);

static LIBSSH2_SESSION *session;
static LIBSSH2_CHANNEL *channel;
static enum { OFF, CONNECT, PASSWORD, OPEN, PTY, SHELL, ACTIVE } stage;
static unsigned char entropy[64];
static size_t available;
int ssh_ce_seeded;

int ssh_ce_entropy(void *ctx, unsigned char *out, size_t n)
{
	if (n > available) return -1;
	available -= n;
	memcpy(out, entropy + available, n);
	SecureZeroMemory(entropy + available, n);
	return 0;
}

static void shutdown_session(void)
{
	pw_closing = 1;
	if (session) {
		ssh_ce_drop_pending(session);
		libssh2_session_free(session);
		session = NULL;
	}
	channel = NULL;
	if (stage != OFF) libssh2_exit();
	stage = OFF;
	ssh_ce_seeded = 0;
}

static int reset(unsigned char *seed, int len)
{
	static const char *const methods[] = {
		"ecdh-sha2-nistp256",
		"ecdsa-sha2-nistp256,rsa-sha2-256,rsa-sha2-512",
		"chacha20-poly1305@openssh.com,aes128-ctr,aes256-ctr",
		"chacha20-poly1305@openssh.com,aes128-ctr,aes256-ctr",
		"hmac-sha2-256,hmac-sha2-512", "hmac-sha2-256,hmac-sha2-512"
	};
	int result, i;

	shutdown_session();
	if (!seed || len != 32 || mbedtls_platform_set_calloc_free(calloc, free))
		return -1;
	/* Expand the external secret to the DRBG's entropy input size.
	 * The next launch's seed is the first output, before any network I/O. */
	result = mbedtls_sha512(seed, len, entropy, 0);
	if (!result) {
		available = sizeof entropy;
		result = libssh2_init(0);
		if (!result) stage = CONNECT;
	}
	SecureZeroMemory(entropy, sizeof entropy);
	available = 0;
	if (result || !ssh_ce_seeded || _libssh2_mbedtls_random(seed, len))
		goto fail;
	session = libssh2_session_init();
	if (!session) goto fail;
	libssh2_session_set_blocking(session, 0);
	for (i = 0; i < 6; ++i)
		if (libssh2_session_method_pref(session, i, methods[i])) goto fail;
	pw_closing = 0;
	return 1;
fail:
	shutdown_session();
	return -1;
}

static int handshake(unsigned char *buf, int len)
{
	static const char alphabet[] =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	const unsigned char *hash;
	unsigned bits = 0;
	int result, n = 0, i, pos = 7;
	if (stage != CONNECT || !buf || len < 51) return -1;
	result = libssh2_session_handshake(session, 1);
	if (result) return result == LIBSSH2_ERROR_EAGAIN ? 0 : -1;
	hash = (const unsigned char *)libssh2_hostkey_hash(session, LIBSSH2_HOSTKEY_HASH_SHA256);
	if (!hash) return -1;
	memcpy(buf, "SHA256:", pos);
	for (i = 0; i < 32; ++i) {
		bits = bits << 8 | hash[i];
		n += 8;
		while (n >= 6) {
			n -= 6;
			buf[pos++] = alphabet[(bits >> n) & 63];
		}
	}
	buf[pos++] = alphabet[(bits << (6 - n)) & 63];
	buf[pos] = 0;
	stage = PASSWORD;
	return 1;
}

static int authenticate(const char *user, const char *pass)
{
	static const char modes[] = {3, 0, 0, 0, 127, 0};
	int result;
	switch (stage) {
	case PASSWORD:
		if (!user || !pass) return -1;
		result = libssh2_userauth_password(session, user, pass);
		break;
	case OPEN:
		channel = libssh2_channel_open_ex(session, "session", 7, 65536, 16384, NULL, 0);
		result = channel ? 0 : libssh2_session_last_errno(session);
		if (!channel && !result) return -1;
		break;
	case PTY:
		result = libssh2_channel_request_pty_ex(channel, "vt100", 5, modes,
			sizeof modes, COLS, ROWS, 0, 0);
		break;
	case SHELL:
		result = libssh2_channel_shell(channel);
		break;
	default:
		return -1;
	}
	if (result) return result == LIBSSH2_ERROR_EAGAIN ? 0 : -1;
	return ++stage == ACTIVE;
}

int pw_ssh(int op, unsigned char *buf, int len, const char *user, const char *pass)
{
	int n;
	switch (op) {
	case PW_RESET: return reset(buf, len);
	case PW_HANDSHAKE: return handshake(buf, len);
	case PW_AUTH: return authenticate(user, pass);
	case PW_CLOSE:
		shutdown_session();
		return 1;
	case PW_READ:
	case PW_WRITE:
		if (stage != ACTIVE || !buf || len < 1) return -1;
		n = op == PW_READ ? libssh2_channel_read(channel, (char *)buf, len) :
			libssh2_channel_write(channel, (const char *)buf, len);
		if (n > 0) return n;
		if ((n == LIBSSH2_ERROR_EAGAIN || !n) && !libssh2_channel_eof(channel))
			return 0;
	}
	return -1;
}
