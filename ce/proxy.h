#ifndef PWHELK_PROXY_H
#define PWHELK_PROXY_H

#include "profiles.h"

#define PROXY_HTTP_LIMIT 4096
enum { PROXY_FAILED = -1, PROXY_WAITING, PROXY_READY };
typedef struct Proxy {
	unsigned char request[640], response[32];
	char host[PROFILE_HOST];
	unsigned int sent, pending, received, expected, port, kind, step, end;
} Proxy;

int proxy_start(Proxy *proxy, unsigned kind, const ProfileChar *host, unsigned int port);
int proxy_consume(Proxy *proxy, unsigned char byte);
#endif
