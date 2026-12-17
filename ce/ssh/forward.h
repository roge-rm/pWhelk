#ifndef PWHELK_FORWARD_H
#define PWHELK_FORWARD_H

#include "client.h"

typedef struct Forward Forward;
Forward *forward_start(int mode, unsigned short listen_port, const char *host,
                      unsigned short port);
void forward_stop(Forward *forward);
void forward_destroy(Forward *forward);
int forward_pump(Forward *forward, LIBSSH2_SESSION *session, BOOL *held);
LPCWSTR forward_status(Forward *forward);

#endif
