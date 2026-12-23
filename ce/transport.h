#ifndef PWHELK_TRANSPORT_H
#define PWHELK_TRANSPORT_H

#include <windows.h>
#include <winsock.h>
#include "lookup.h"
#include "telnet.h"
#include "ssh/client.h"
#include "route.h"
#include "proxy.h"

#define TRANSPORT_SEND_LIMIT 2048

enum { TRANSPORT_CLOSED, TRANSPORT_DIALLING, TRANSPORT_RESOLVING,
	TRANSPORT_CONNECTING, TRANSPORT_PROXY, TRANSPORT_JUMP_LOGIN, TRANSPORT_JUMP_CHANNEL,
	TRANSPORT_SECURING, TRANSPORT_CONNECTED };

typedef struct Transport {
	SOCKET socket;
	HANDLE serial;
	HWND window;
	DWORD started, connect_started;
	unsigned short state, protocol, line_ending, port;
	unsigned short columns, rows;
	BOOL remote;
	Lookup *lookup;
	SshClient *ssh, *jump;
	Route route;
	Proxy proxy;
	ProfileChar host[PROFILE_HOST], dial[PROFILE_DIAL], user[PROFILE_USER];
	unsigned long addresses[LOOKUP_ADDRESS_LIMIT];
	int address_count, address_next;
	Telnet telnet;
	unsigned char outgoing[TRANSPORT_SEND_LIMIT];
	int sent, pending;
	WCHAR status[80];
} Transport;

BOOL transport_open(Transport *transport, HWND window, const Profile *profile, int columns, int rows);
void transport_close(Transport *transport, LPCWSTR status);
int transport_poll(Transport *transport, unsigned char *bytes, int capacity);
BOOL transport_send(Transport *transport, const unsigned char *bytes, int count);
void transport_resize(Transport *transport, int columns, int rows);

#endif
