/* SSH crypto configuration adapted from pMail (GNU GPL v3). */
#ifndef PWHELK_MBED_CONFIG_H
#define PWHELK_MBED_CONFIG_H

/* Platform */
#define MBEDTLS_PLATFORM_C
#define MBEDTLS_PLATFORM_MEMORY
#define MBEDTLS_PLATFORM_NO_STD_FUNCTIONS
#define MBEDTLS_PLATFORM_SNPRINTF_MACRO      pm_mbedtls_snprintf
#define MBEDTLS_NO_PLATFORM_ENTROPY
#define MBEDTLS_PSA_CRYPTO_EXTERNAL_RNG

/* Before the pool is set up nothing should allocate. */
#define MBEDTLS_PLATFORM_STD_CALLOC          pm_mbedtls_no_calloc
#define MBEDTLS_PLATFORM_STD_FREE            pm_mbedtls_no_free

/* Big numbers and elliptic curves */
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_MPI_MAX_SIZE                 512  /* RSA-4096 roots */
#define MBEDTLS_MPI_WINDOW_SIZE              2
#define MBEDTLS_ECP_C
#define MBEDTLS_ECP_WINDOW_SIZE             4
#define MBEDTLS_ECP_FIXED_POINT_OPTIM       1
#define MBEDTLS_ECP_NIST_OPTIM
#define MBEDTLS_ECP_DP_CURVE25519_ENABLED
#define MBEDTLS_ECP_DP_SECP256R1_ENABLED
#define MBEDTLS_ECP_DP_SECP384R1_ENABLED
#define MBEDTLS_ECDH_C
#define MBEDTLS_ECDSA_C
#define MBEDTLS_RSA_C
/* SHCL's 64-bit division is slower than the bignum fallback. */
#define MBEDTLS_NO_UDBL_DIVISION

#ifdef _SH3_
/* SH3 bignum inner multiply, using dmulu.l. */
unsigned long pm_sh_mla(unsigned long *d, const unsigned long *s, unsigned long n,
	unsigned long b, unsigned long c);
#define MULADDC_X1_INIT {
#define MULADDC_X1_CORE c = pm_sh_mla(d, s, 1, b, c); d++; s++;
#define MULADDC_X1_STOP }
#define MULADDC_X8_INIT {
#define MULADDC_X8_CORE c = pm_sh_mla(d, s, 8, b, c); d += 8; s += 8;
#define MULADDC_X8_STOP }
/* SHCL /O2 loses the high masks in the standard 64-bit byte swap. */
#define MBEDTLS_BSWAP64(x) \
	((((uint64_t)MBEDTLS_BSWAP32((uint32_t)(x))) << 32) \
	| (uint64_t)MBEDTLS_BSWAP32((uint32_t)((uint64_t)(x) >> 32)))
#endif
#define MBEDTLS_PKCS1_V15
#define MBEDTLS_PKCS1_V21

/* Hashes, ciphers and the SSH random generator. */
#define MBEDTLS_MD_C
#define MBEDTLS_SHA1_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_SHA384_C
#define MBEDTLS_SHA512_C
#define MBEDTLS_SHA256_SMALLER
#define MBEDTLS_SHA512_SMALLER
#define MBEDTLS_CIPHER_C
#define MBEDTLS_CIPHER_MODE_CTR
#define MBEDTLS_AES_C
#define MBEDTLS_CMAC_C
#define MBEDTLS_AES_ROM_TABLES
#define MBEDTLS_AES_FEWER_TABLES
#define MBEDTLS_BLOCK_CIPHER_NO_DECRYPT
#define MBEDTLS_GCM_C
#define MBEDTLS_CHACHA20_C
#define MBEDTLS_POLY1305_C
#define MBEDTLS_CHACHAPOLY_C
#define MBEDTLS_CTR_DRBG_C

/* PSA crypto. */
#define MBEDTLS_PSA_CRYPTO_C
#define MBEDTLS_PSA_KEY_SLOT_COUNT           8

/* Key parsing. */
#define MBEDTLS_ASN1_PARSE_C
#define MBEDTLS_ASN1_WRITE_C
#define MBEDTLS_OID_C
#define MBEDTLS_PK_C
#define MBEDTLS_PK_PARSE_C
#define MBEDTLS_PKCS5_C

#include <stddef.h>
void *pm_mbedtls_no_calloc(size_t n, size_t size);
void pm_mbedtls_no_free(void *p);
int pm_mbedtls_snprintf(char *s, size_t n, const char *fmt, ...);

#endif
