#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>

extern int ssh_ce_seeded;
int _libssh2_mbedtls_random(unsigned char *bytes, size_t count);

void *SecureZeroMemory(void *data, size_t size)
{
    volatile unsigned char *byte = data;
    while (size--)
        *byte++ = 0;
    return data;
}

int mbedtls_psa_external_get_random(void *context, unsigned char *bytes,
                                   size_t size, size_t *written)
{
    (void)context;
    *written = 0;
    if (!ssh_ce_seeded || _libssh2_mbedtls_random(bytes, size))
        return -148;
    *written = size;
    return 0;
}

int pm_mbedtls_snprintf(char *buf, size_t size, const char *format, ...)
{
    va_list arguments;
    int result;

    va_start(arguments, format);
    result = vsnprintf(buf, size, format, arguments);
    va_end(arguments);
    return result;
}

/* The probe ends before authentication. File-based key loading fails closed. */
int mbedtls_pk_parse_keyfile(void *context, const char *path, const char *password,
                            int (*random)(void *, unsigned char *, size_t), void *random_state)
{
    (void)context;
    (void)path;
    (void)password;
    (void)random;
    (void)random_state;
    return -1;
}

int mbedtls_pk_load_file(const char *path, unsigned char **bytes, size_t *size)
{
    (void)path;
    *bytes = NULL;
    *size = 0;
    return -1;
}

void mbedtls_strerror(int error, char *buffer, size_t size)
{
    snprintf(buffer, size, "Mbed TLS error %d", error);
}

FILE *stderr;

int fprintf(FILE *file, const char *format, ...)
{
    (void)file;
    (void)format;
    return -1;
}

FILE *fopen(const char *path, const char *mode)
{
    (void)path;
    (void)mode;
    return NULL;
}

int fclose(FILE *file)
{
    (void)file;
    return EOF;
}

int feof(FILE *file)
{
    (void)file;
    return 1;
}

char *fgets(char *data, int size, FILE *file)
{
    (void)data;
    (void)size;
    (void)file;
    return NULL;
}

size_t fread(void *data, size_t size, size_t count, FILE *file)
{
    (void)data;
    (void)size;
    (void)count;
    (void)file;
    return 0;
}

void rewind(FILE *file)
{
    (void)file;
}
