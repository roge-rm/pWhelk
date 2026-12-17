#include "vault_crypto.h"
#include <stdlib.h>
#include <string.h>
#include "mbedtls/aes.h"
#include "mbedtls/cmac.h"
#include "mbedtls/constant_time.h"
#include "mbedtls/pkcs5.h"
#include "mbedtls/platform.h"
#include "mbedtls/platform_util.h"

#define BLOCK_SIZE 16
#define HALF_KEY_SIZE 32
#define MAX_AD_SIZE 4096U
#define MAX_RECORD_SIZE (16U * 1024U * 1024U)
#define MAX_ITERATIONS 1000000UL

static int allocator_ready(void)
{
#ifdef MBEDTLS_PLATFORM_MEMORY
	/* Unlock can run before the first SSH connection. */
	return mbedtls_platform_set_calloc_free(calloc, free) == 0;
#else
	return 1;
#endif
}

int vault_derive(const unsigned char *password, unsigned length, const unsigned char salt[16],
                 unsigned long iterations, unsigned char key[64])
{
	int ok;

	if (!key)
		return 0;
	ok = password && salt && length && iterations && iterations <= MAX_ITERATIONS &&
	     allocator_ready() &&
	     mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, password, length, salt,
	                                 VAULT_SALT_SIZE, (unsigned int)iterations, VAULT_KEY_SIZE, key) == 0;
	if (!ok)
		mbedtls_platform_zeroize(key, VAULT_KEY_SIZE);
	return ok;
}

/* Doubling in RFC 5297, section 2.3. */
static void double_block(unsigned char block[16])
{
	unsigned carry = block[0] >> 7;
	int i;

	for (i = 0; i < BLOCK_SIZE - 1; ++i)
		block[i] = (unsigned char)((block[i] << 1) | (block[i + 1] >> 7));
	block[BLOCK_SIZE - 1] = (unsigned char)((block[BLOCK_SIZE - 1] << 1) ^ ((0U - carry) & 0x87U));
}

/* RFC 5297 S2V with one associated data string. */
static int synthetic_iv(const unsigned char *key, const unsigned char *ad, unsigned ad_size,
                        const unsigned char *input, unsigned size, unsigned char tag[16])
{
	static const unsigned char zero[BLOCK_SIZE];
	unsigned char d[BLOCK_SIZE], tail[BLOCK_SIZE];
	mbedtls_cipher_context_t cmac;
	const mbedtls_cipher_info_t *cipher = mbedtls_cipher_info_from_type(MBEDTLS_CIPHER_AES_256_ECB);
	unsigned prefix, i;
	int ok = 0;

	mbedtls_cipher_init(&cmac);
	if (mbedtls_cipher_setup(&cmac, cipher) ||
	    mbedtls_cipher_cmac_starts(&cmac, key, 8U * HALF_KEY_SIZE) ||
	    mbedtls_cipher_cmac_update(&cmac, zero, sizeof zero) ||
	    mbedtls_cipher_cmac_finish(&cmac, d) ||
	    mbedtls_cipher_cmac_reset(&cmac) ||
	    mbedtls_cipher_cmac_update(&cmac, ad_size ? ad : zero, ad_size) ||
	    mbedtls_cipher_cmac_finish(&cmac, tail) ||
	    mbedtls_cipher_cmac_reset(&cmac))
		goto done;

	double_block(d);
	for (i = 0; i < BLOCK_SIZE; ++i)
		d[i] ^= tail[i];
	if (size >= BLOCK_SIZE) {
		prefix = size - BLOCK_SIZE;
		if (prefix && mbedtls_cipher_cmac_update(&cmac, input, prefix))
			goto done;
		for (i = 0; i < BLOCK_SIZE; ++i)
			d[i] ^= input[prefix + i];
	} else {
		double_block(d);
		for (i = 0; i < size; ++i)
			d[i] ^= input[i];
		d[size] ^= 0x80U;
	}
	ok = mbedtls_cipher_cmac_update(&cmac, d, sizeof d) == 0 &&
	     mbedtls_cipher_cmac_finish(&cmac, tag) == 0;

done:
	mbedtls_cipher_free(&cmac);
	mbedtls_platform_zeroize(d, sizeof d);
	mbedtls_platform_zeroize(tail, sizeof tail);
	return ok;
}

static int counter_crypt(const unsigned char *key, const unsigned char *input, unsigned size,
                         unsigned char *output, const unsigned char tag[16])
{
	mbedtls_aes_context aes;
	unsigned char iv[BLOCK_SIZE], stream[BLOCK_SIZE] = {0};
	size_t offset = 0;
	int ok;

	if (!size)
		return 1;
	memcpy(iv, tag, sizeof iv);
	iv[8] &= 0x7fU;
	iv[12] &= 0x7fU;
	mbedtls_aes_init(&aes);
	ok = mbedtls_aes_setkey_enc(&aes, key + HALF_KEY_SIZE, 8U * HALF_KEY_SIZE) == 0 &&
	     mbedtls_aes_crypt_ctr(&aes, size, &offset, iv, stream, input, output) == 0;
	mbedtls_aes_free(&aes);
	mbedtls_platform_zeroize(iv, sizeof iv);
	mbedtls_platform_zeroize(stream, sizeof stream);
	return ok;
}

static int valid_record(const unsigned char *key, const unsigned char *ad, unsigned ad_size,
                        const unsigned char *input, unsigned size, unsigned char *output,
                        const unsigned char *tag)
{
	return key && tag && ad_size <= MAX_AD_SIZE && size <= MAX_RECORD_SIZE &&
	       (!ad_size || ad) && (!size || (input && output)) && allocator_ready();
}

int vault_seal(const unsigned char key[64], const unsigned char *ad, unsigned ad_size,
               const unsigned char *input, unsigned size, unsigned char *output,
               unsigned char tag[16])
{
	if (!valid_record(key, ad, ad_size, input, size, output, tag))
		return 0;
	if (synthetic_iv(key, ad, ad_size, input, size, tag) &&
	    counter_crypt(key, input, size, output, tag))
		return 1;
	mbedtls_platform_zeroize(tag, VAULT_TAG_SIZE);
	if (size)
		mbedtls_platform_zeroize(output, size);
	return 0;
}

int vault_open(const unsigned char key[64], const unsigned char *ad, unsigned ad_size,
               const unsigned char *input, unsigned size, unsigned char *output,
               const unsigned char tag[16])
{
	unsigned char expected[VAULT_TAG_SIZE];
	int ok;

	if (!valid_record(key, ad, ad_size, input, size, output, tag))
		return 0;
	ok = counter_crypt(key, input, size, output, tag) &&
	     synthetic_iv(key, ad, ad_size, output, size, expected) &&
	     mbedtls_ct_memcmp(expected, tag, sizeof expected) == 0;
	mbedtls_platform_zeroize(expected, sizeof expected);
	if (!ok && size)
		mbedtls_platform_zeroize(output, size);
	return ok;
}
