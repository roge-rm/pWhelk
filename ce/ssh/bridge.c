#include "forward_internal.h"
#include "dialog.h"

extern void *memset(void *, int, unsigned int);

Forward *forward_start(int mode, unsigned short listen_port, const char *host,
                      unsigned short port)
{
	struct sockaddr_in address;
	Forward *forward = (Forward *)LocalAlloc(LPTR, sizeof *forward);
	int i;

	if (!forward)
		return NULL;
	forward->listener = forward->peer = INVALID_SOCKET;
	forward->mode = mode;
	forward->listen_port = listen_port;
	forward->port = port;
	for (i = 0; host && host[i] && i + 1 < sizeof forward->host; ++i)
		forward->host[i] = host[i];
	forward->state = F_LISTEN;
	forward->started = network_ticks();
	forward->status = L"Starting SSH listener";
	if (mode == FORWARD_REMOTE) {
		if (inet_addr(forward->host) == INADDR_NONE) {
			forward_destroy(forward);
			return NULL;
		}
		return forward;
	}
	memset(&address, 0, sizeof address);
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(0x7f000001UL);
	address.sin_port = htons(listen_port);
	forward->listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (forward->listener == INVALID_SOCKET || !forward_socket_mode(forward->listener) ||
	    bind(forward->listener, (struct sockaddr *)&address, sizeof address) ||
	    listen(forward->listener, 1)) {
		forward_destroy(forward);
		return NULL;
	}
	forward->state = F_WAIT;
	forward->status = L"Loopback listener ready";
	return forward;
}

void forward_stop(Forward *forward)
{
	if (forward) {
		forward->stopping = TRUE;
		if (forward->listener != INVALID_SOCKET) {
			closesocket(forward->listener);
			forward->listener = INVALID_SOCKET;
		}
	}
}

void forward_destroy(Forward *forward)
{
	if (forward) {
		forward_stop(forward);
		forward_close_peer(forward);
		LocalFree(forward);
	}
}

LPCWSTR forward_status(Forward *forward)
{
	return forward ? forward->status : L"No SSH forward";
}

BOOL forward_opening(Forward *forward)
{
	return forward && forward->state == F_OPEN;
}

int forward_blocked(LIBSSH2_SESSION *session, int result, BOOL *held)
{
	if (result != SSH_AGAIN)
		return 0;
	*held = (libssh2_session_block_directions(session) & SSH_BLOCK_OUTBOUND) != 0;
	return 1;
}

static void begin_peer(Forward *forward)
{
	forward->started = network_ticks();
	forward->up_count = forward->down_offset = forward->down_size = 0;
	forward->peer_eof = forward->server_eof = forward->eof_sent = forward->prefer_read = FALSE;
	forward->operation = OP_NONE;
	forward->socks_phase = S_GREETING;
	forward->socks_length = 0;
	forward->socks_expected = 2;
	forward->socks_reply_code = 0;
}

static void forward_connect_remote(Forward *forward)
{
	struct sockaddr_in address;
	unsigned long target = inet_addr(forward->host);
	int error;

	if (target == INADDR_NONE) {
		forward->status = L"Remote forward needs a local IPv4 address";
		forward->state = F_CLOSE;
		return;
	}
	memset(&address, 0, sizeof address);
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = target;
	address.sin_port = htons(forward->port);
	forward->peer = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (forward->peer == INVALID_SOCKET || !forward_socket_mode(forward->peer)) {
		forward->state = F_CLOSE;
		return;
	}
	if (!connect(forward->peer, (struct sockaddr *)&address, sizeof address)) {
		forward->state = F_RELAY;
		return;
	}
	error = WSAGetLastError();
	forward->state = error == WSAEWOULDBLOCK || error == WSAEINPROGRESS ? F_CONNECT : F_CLOSE;
}

int forward_pump(Forward *forward, LIBSSH2_SESSION *session, BOOL *held)
{
	int result, error, size;
	const char *host;

	*held = FALSE;
	switch (forward->state) {
	case F_LISTEN:
		if (!forward->remote)
			forward->remote = libssh2_channel_forward_listen_ex(session, "127.0.0.1",
				forward->listen_port, NULL, 1);
		if (!forward->remote) {
			if (forward_blocked(session, libssh2_session_last_errno(session), held)) {
				/* The request can't be withdrawn, so keep asking until it's answered. */
				if (forward->stopping)
					forward->status = L"Stopping when the server answers";
				else if (network_ticks() - forward->started >= OPEN_TIMEOUT)
					forward->status = L"Still waiting for the server to answer";
				return 0;
			}
			forward->status = L"Server refused the remote listener";
			return -1;
		}
		forward->status = L"Remote loopback listener ready";
		forward->state = F_WAIT;
		break;
	case F_WAIT:
		if (forward->stopping) {
			forward->state = F_CLOSE;
			break;
		}
		if (forward->remote) {
			forward->channel = libssh2_channel_forward_accept(forward->remote);
			if (!forward->channel) {
				if (forward_blocked(session, libssh2_session_last_errno(session), held))
					return 0;
				forward->status = L"Remote listener closed";
				return -1;
			}
			begin_peer(forward);
			forward_connect_remote(forward);
		} else if (forward_ready(forward->listener, FALSE) > 0) {
			forward->peer = accept(forward->listener, NULL, NULL);
			if (forward->peer == INVALID_SOCKET)
				return 0;
			if (!forward_socket_mode(forward->peer)) {
				forward_close_peer(forward);
				return 0;
			}
			begin_peer(forward);
			forward->state = forward->mode == FORWARD_SOCKS ? F_SOCKS : F_OPEN;
		}
		break;
	case F_SOCKS:
		if (forward->stopping || network_ticks() - forward->started >= OPEN_TIMEOUT)
			forward->state = F_CLOSE;
		else
			forward_socks_handshake(forward);
		break;
	case F_OPEN:
		host = forward->mode == FORWARD_SOCKS ? forward->target : forward->host;
		forward->channel = libssh2_channel_direct_tcpip_ex(session, host,
			forward->mode == FORWARD_SOCKS ? forward->target_port : forward->port,
			"127.0.0.1", forward->listen_port);
		if (!forward->channel && forward_blocked(session, libssh2_session_last_errno(session), held)) {
			/* The open can't be withdrawn. Close the peer and stay here with the
			 * same target until it's answered. */
			if (forward->stopping) {
				forward_close_peer(forward);
				forward->status = L"Stopping when the server answers";
			} else if (network_ticks() - forward->started >= OPEN_TIMEOUT) {
				forward_close_peer(forward);
				forward->status = L"Target timed out. Waiting for the server to answer";
			}
			return 0;
		}
		if (!forward->channel)
			forward->status = L"SSH server refused the target connection";
		else if (forward->peer == INVALID_SOCKET)
			forward->status = L"The target took too long to answer";
		if (forward->stopping || forward->peer == INVALID_SOCKET)
			forward->state = F_CLOSE;
		else if (forward->mode == FORWARD_SOCKS)
			forward_socks_reply(forward, forward->channel ? 0 : 5);
		else
			forward->state = forward->channel ? F_RELAY : F_CLOSE;
		break;
	case F_CONNECT:
		result = forward_ready(forward->peer, TRUE);
		if (forward->stopping || result < 0 || network_ticks() - forward->started >= OPEN_TIMEOUT)
			forward->state = F_CLOSE;
		else if (result) {
			size = sizeof error;
			forward->state = !getsockopt(forward->peer, SOL_SOCKET, SO_ERROR, (char *)&error, &size) && !error ?
				F_RELAY : F_CLOSE;
		}
		break;
	case F_RELAY:
		forward_relay(forward, session, held);
		break;
	case F_CLOSE:
		forward_close_peer(forward);
		if (forward->channel) {
			result = libssh2_channel_free(forward->channel);
			if (forward_blocked(session, result, held))
				return 0;
			forward->channel = NULL;
		}
		if (!forward->stopping) {
			forward->state = F_WAIT;
			break;
		}
		if (forward->remote) {
			result = libssh2_channel_forward_cancel(forward->remote);
			if (forward_blocked(session, result, held))
				return 0;
			forward->remote = NULL;
		}
		forward->status = L"SSH listener stopped";
		forward->state = F_DONE;
		break;
	case F_DONE:
		return 1;
	}
	return 0;
}
