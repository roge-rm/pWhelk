/* Declarations for the shared libssh2 port and its file stubs. */
#include "../../ce/ssh/port.h"
#include <stdio.h>

void *SecureZeroMemory(void *data, size_t size);
int feof(FILE *file);
void rewind(FILE *file);
int mbedtls_pk_parse_keyfile(void *context, const char *path, const char *password,
	int (*random)(void *, unsigned char *, size_t), void *random_state);
