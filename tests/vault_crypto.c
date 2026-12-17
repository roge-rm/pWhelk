#include "vault_crypto.h"
#include <assert.h>
#include <string.h>

static unsigned hex_digit(char c)
{
	return (unsigned)(c <= '9' ? c - '0' : c - 'a' + 10);
}

static void expect_hex(const unsigned char *data, unsigned size, const char *hex)
{
	unsigned i;

	assert(strlen(hex) == size * 2);
	for (i = 0; i < size; ++i)
		assert(data[i] == (hex_digit(hex[2 * i]) << 4 | hex_digit(hex[2 * i + 1])));
}

static void check_zero(const unsigned char *bytes, unsigned size)
{
	while (size--)
		assert(*bytes++ == 0);
}

int main(void)
{
	static const unsigned char pass[] = "test passphrase";
	static const unsigned char ad[] = "pWhelk test record";
	static const unsigned char short_text[] = "hello";
	unsigned char key[VAULT_KEY_SIZE], salt[VAULT_SALT_SIZE], tag[VAULT_TAG_SIZE];
	unsigned char long_text[39], buffer[39];
	unsigned i;

	for (i = 0; i < sizeof salt; ++i)
		salt[i] = (unsigned char)i;
	assert(vault_derive(pass, sizeof pass - 1, salt, 4096, key));
	/* PBKDF2-HMAC-SHA256 from Python hashlib. */
	expect_hex(key, sizeof key, "aeed383bc434558bea65f56d7f70e3bb5531dacf7800bac1773e4afef300f4453a"
	                            "756f23959e7cf840107cd012b790ff917a44f24d2a3c07050e1c263be337d0");
	assert(!vault_derive(pass, sizeof pass - 1, salt, 0, key));
	check_zero(key, sizeof key);
	for (i = 0; i < sizeof key; ++i)
		key[i] = (unsigned char)i;
	for (i = 0; i < sizeof long_text; ++i)
		long_text[i] = (unsigned char)i;

	/* AES-256-SIV vectors independently produced using OpenSSL EVP through AESSIV. */
	assert(vault_seal(key, ad, sizeof ad - 1, short_text, sizeof short_text - 1, buffer, tag));
	expect_hex(tag, sizeof tag, "e55f9383f222076de6b7474c806c100d");
	expect_hex(buffer, sizeof short_text - 1, "e3bab9650b");
	assert(vault_open(key, ad, sizeof ad - 1, buffer, sizeof short_text - 1, buffer, tag));
	assert(memcmp(short_text, buffer, sizeof short_text - 1) == 0);

	memcpy(buffer, long_text, sizeof buffer);
	assert(vault_seal(key, ad, sizeof ad - 1, buffer, sizeof buffer, buffer, tag));
	expect_hex(tag, sizeof tag, "d0b14ee682e2a0fd3d12405fe93dc734");
	expect_hex(buffer, sizeof buffer, "81c67983f6ff37f886fe7752a164f02e32615272dd183f6eb2657c702f4bc04888c3f932f70aba");
	assert(vault_open(key, ad, sizeof ad - 1, buffer, sizeof buffer, buffer, tag));
	assert(memcmp(long_text, buffer, sizeof buffer) == 0);

	assert(vault_seal(key, ad, sizeof ad - 1, long_text, sizeof buffer, buffer, tag));
	assert(!vault_open(key, ad, sizeof ad - 2, buffer, sizeof buffer, buffer, tag));
	check_zero(buffer, sizeof buffer);
	assert(vault_seal(key, ad, sizeof ad - 1, long_text, sizeof buffer, buffer, tag));
	buffer[5] ^= 1;
	assert(!vault_open(key, ad, sizeof ad - 1, buffer, sizeof buffer, buffer, tag));
	check_zero(buffer, sizeof buffer);
	assert(vault_seal(key, ad, sizeof ad - 1, long_text, sizeof buffer, buffer, tag));
	tag[0] ^= 1;
	assert(!vault_open(key, ad, sizeof ad - 1, buffer, sizeof buffer, buffer, tag));
	check_zero(buffer, sizeof buffer);
	assert(vault_seal(key, NULL, 0, NULL, 0, NULL, tag));
	assert(vault_open(key, NULL, 0, NULL, 0, NULL, tag));
	return 0;
}
