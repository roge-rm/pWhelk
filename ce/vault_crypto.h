#ifndef PWHELK_VAULT_CRYPTO_H
#define PWHELK_VAULT_CRYPTO_H

#define VAULT_KEY_SIZE 64
#define VAULT_SALT_SIZE 16
#define VAULT_TAG_SIZE 16

int vault_derive(const unsigned char *password, unsigned length, const unsigned char salt[16],
                 unsigned long iterations, unsigned char key[64]);

/* Input and output may be the same buffer. Tag storage must be separate. */
int vault_seal(const unsigned char key[64], const unsigned char *ad, unsigned ad_size,
               const unsigned char *input, unsigned size, unsigned char *output,
               unsigned char tag[16]);
/* Clears output when decryption or tag verification fails. */
int vault_open(const unsigned char key[64], const unsigned char *ad, unsigned ad_size,
               const unsigned char *input, unsigned size, unsigned char *output,
               const unsigned char tag[16]);

#endif
