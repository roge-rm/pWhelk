#ifndef PW_SSH_H
#define PW_SSH_H

/* Reset consumes a 32-byte seed and writes its successor to the same buffer.
 * Save it before calling handshake. Confirm the fingerprint before auth.
 * Retry busy operations with the same input. */
enum { PW_RESET, PW_HANDSHAKE, PW_AUTH, PW_READ, PW_WRITE, PW_CLOSE };
int pw_ssh(int op, unsigned char *buf, int len, const char *user, const char *pass);
int pw_send(const void *buf, int len);
int pw_recv(void *buf, int len);
unsigned long pw_time(void);
void *pw_alloc(unsigned long bytes);
void pw_free(void *ptr);
#endif
