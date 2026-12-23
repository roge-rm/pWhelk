#include <assert.h>
#include <string.h>
#include "profile_share.h"
#include "proxy.h"
#include "route_kinds.h"
#include "ssh/keyfile.h"

static int response(Proxy *proxy, const unsigned char *bytes, unsigned int count)
{
	int state = 0;

	while (count-- && !state)
		state = proxy_consume(proxy, *bytes++);
	return state;
}

/* A key header up to its rounds, with one key and a public key after it. */
static const unsigned char key_header[] =
	"openssh-key-v1\0" "\0\0\0\12aes256-ctr" "\0\0\0\6bcrypt"
	"\0\0\0\30\0\0\0\20" "0123456789abcdef" "\0\0\0\30" "\0\0\0\1" "\0\0\0\3abc";
#define KEY_HEADER_SIZE (sizeof key_header - 1)
#define KDF_NAME 33
#define ROUNDS 63

static void test_keyfile(void)
{
	unsigned char key[KEY_HEADER_SIZE];
	unsigned long rounds = 0;
	unsigned int size;

	memcpy(key, key_header, sizeof key);
	assert(keyfile_rounds(key, sizeof key, &rounds) && rounds == 24);
	for (size = 0; size < ROUNDS + 4; ++size)
		assert(!keyfile_rounds(key, size, &rounds));
	assert(keyfile_rounds(key, ROUNDS + 4, &rounds));
	key[ROUNDS] = 0xff;
	assert(keyfile_rounds(key, sizeof key, &rounds) && rounds == 0xff000018UL);
	key[ROUNDS] = key[ROUNDS + 3] = 0;
	assert(!keyfile_rounds(key, sizeof key, &rounds));
	key[ROUNDS + 3] = 24;
	/* Options too short for their own salt and rounds. */
	key[ROUNDS - 21] = 0x17;
	assert(!keyfile_rounds(key, sizeof key, &rounds));
	key[ROUNDS - 21] = 0x18;
	key[ROUNDS - 20] = 0xff;
	assert(!keyfile_rounds(key, sizeof key, &rounds));
	key[ROUNDS - 20] = 0;
	key[KDF_NAME] = 'n';
	assert(!keyfile_rounds(key, sizeof key, &rounds));
	key[KDF_NAME] = 'b';
	key[25] = '1';
	assert(!keyfile_rounds(key, sizeof key, &rounds));
}

int main(void)
{
	static const ProfileChar hostname[] = {'a','b','c','-','1','2',0};
	static const ProfileChar injection[] = {'a','\r','\n',0};
	static const unsigned char greeting[] = {5, 0};
	static const unsigned char refusal[] = {5, 255};
	static const unsigned char ipv4[] = {5, 0, 0, 1, 127, 0, 0, 1, 0, 80};
	static const unsigned char domain[] = {5, 0, 0, 3, 3, 'f','o','o', 0, 80};
	static const unsigned char http[] = "HTTP/1.1 200 Connection established\r\nFoo: Bar\r\n\r\n";
	static const unsigned char denied[] = "HTTP/1.1 403 Forbidden\r\n\r\n";
	static const char request[] = "CONNECT abc-12:443 HTTP/1.1\r\nHost: abc-12:443\r\n\r\n";
	Profile source, restored;
	ProfileShare share;
	Proxy proxy;

	memset(&source, 0, sizeof source);
	source.name[0] = 'N';
	source.host[0] = 'H';
	source.group[0] = 'G';
	source.user[0] = 'U';
	source.dial[0] = 'D';
	source.port = 22;
	source.protocol = PROTO_SSH;
	source.line_ending = LINE_CR;
	profile_export(&share, &source);
	assert(profile_import(&restored, &share));
	assert(restored.host[0] == 'H' && restored.group[0] == 'G' && restored.port == 22);
	assert(!restored.user[0] && !restored.dial[0]);
	share.profile.host[0] = '\r';
	assert(!profile_import(&restored, &share) && restored.host[0] == 'H');
	share.version = 2;
	assert(!profile_import(&restored, &share));

	assert(!proxy_start(&proxy, ROUTE_HTTP, injection, 443));
	assert(proxy_start(&proxy, ROUTE_HTTP, hostname, 443));
	assert(proxy.pending == sizeof request - 1 && !memcmp(proxy.request, request, proxy.pending));
	assert(response(&proxy, http, sizeof http - 1) == PROXY_READY);
	assert(proxy_start(&proxy, ROUTE_HTTP, hostname, 443));
	assert(response(&proxy, denied, sizeof denied - 1) == PROXY_FAILED);

	assert(proxy_start(&proxy, ROUTE_SOCKS, hostname, 2222));
	assert(response(&proxy, refusal, sizeof refusal) == PROXY_FAILED);
	assert(proxy_start(&proxy, ROUTE_SOCKS, hostname, 2222));
	assert(response(&proxy, greeting, sizeof greeting) == PROXY_WAITING);
	assert(proxy.pending == 13 && proxy.request[3] == 3 && proxy.request[4] == 6);
	assert(proxy.request[11] == 8 && proxy.request[12] == 174);
	assert(response(&proxy, ipv4, sizeof ipv4 - 1) == PROXY_WAITING);
	assert(response(&proxy, ipv4 + sizeof ipv4 - 1, 1) == PROXY_READY);
	assert(proxy_start(&proxy, ROUTE_SOCKS, hostname, 2222));
	assert(response(&proxy, greeting, sizeof greeting) == PROXY_WAITING);
	assert(response(&proxy, domain, sizeof domain) == PROXY_READY);
	test_keyfile();
	return 0;
}
