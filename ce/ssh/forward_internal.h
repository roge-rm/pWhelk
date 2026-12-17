#ifndef PWHELK_FORWARD_INTERNAL_H
#define PWHELK_FORWARD_INTERNAL_H

#include <windows.h>
#include <winsock.h>
#include "ssh-api.h"
#include "forward.h"

#define BRIDGE_BUFFER 1024
#define OPEN_TIMEOUT 15000UL

enum { F_LISTEN, F_WAIT, F_SOCKS, F_OPEN, F_CONNECT, F_RELAY, F_CLOSE, F_DONE };
enum { OP_NONE, OP_UPLOAD, OP_DOWNLOAD, OP_EOF };
enum { S_GREETING, S_METHODS, S_METHOD_REPLY, S_REQUEST, S_TARGET, S_REPLY };

struct Forward {
	SOCKET listener, peer;
	LIBSSH2_LISTENER *remote;
	LIBSSH2_CHANNEL *channel;
	DWORD started;
	unsigned short mode, port, listen_port, target_port;
	char host[256], target[256];
	unsigned char up[BRIDGE_BUFFER], down[BRIDGE_BUFFER];
	int up_count, down_size, down_offset, state, operation, socks_phase;
	int socks_length, socks_expected, socks_reply_code;
	BOOL peer_eof, server_eof, eof_sent, stopping, prefer_read;
	LPCWSTR status;
};


BOOL forward_socket_mode(SOCKET socket);
int forward_ready(SOCKET socket, BOOL writing);
void forward_close_peer(Forward *forward);
int forward_blocked(LIBSSH2_SESSION *session, int result, BOOL *held);
int forward_peer_read(Forward *forward, unsigned char *bytes, int capacity);
int forward_peer_write(Forward *forward, const unsigned char *bytes, int count);
void forward_socks_reply(Forward *forward, int code);
void forward_socks_handshake(Forward *forward);
void forward_relay(Forward *forward, LIBSSH2_SESSION *session, BOOL *held);

#endif
