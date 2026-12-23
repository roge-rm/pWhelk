#ifndef PWHELK_KEYFILE_H
#define PWHELK_KEYFILE_H

/* Each round takes the 60 MHz SH3 about 1.8 s, and sshd drops a login after
 * 120 s by default. ssh-keygen uses 24 rounds unless told otherwise. */
#define KEY_ROUNDS_LIMIT 32

/* Checks the decoded text of an OpenSSH key file. Returns 1 and the bcrypt
 * rounds for an AES-256-CTR key, or 0 for anything else. */
int keyfile_rounds(const unsigned char *data, unsigned int size, unsigned long *rounds);

#endif
