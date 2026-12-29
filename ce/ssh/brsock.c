#include "forward_internal.h"

BOOL forward_socket_mode(SOCKET socket)
{
	u_long nonblocking = 1;

	return ioctlsocket(socket, FIONBIO, &nonblocking) != SOCKET_ERROR;
}

int forward_ready(SOCKET socket, BOOL writing)
{
	fd_set set, errors;
	struct timeval timeout;
	int result;

	set.fd_count = errors.fd_count = 1;
	set.fd_array[0] = errors.fd_array[0] = socket;
	timeout.tv_sec = timeout.tv_usec = 0;
	result = select(0, writing ? NULL : &set, writing ? &set : NULL, &errors, &timeout);
	if (result <= 0)
		return result;
	if (errors.fd_count)
		return -1;
	return set.fd_count ? 1 : 0;
}

void forward_close_peer(Forward *forward)
{
	if (forward->peer != INVALID_SOCKET) {
		closesocket(forward->peer);
		forward->peer = INVALID_SOCKET;
	}
}

int forward_peer_read(Forward *forward, unsigned char *bytes, int capacity)
{
	int result = forward_ready(forward->peer, FALSE);

	if (result <= 0)
		return result ? -1 : SSH_AGAIN;
	result = recv(forward->peer, (char *)bytes, capacity, 0);
	if (result == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK)
		return SSH_AGAIN;
	return result;
}

int forward_peer_write(Forward *forward, const unsigned char *bytes, int count)
{
	int result = forward_ready(forward->peer, TRUE);

	if (result <= 0)
		return result ? -1 : SSH_AGAIN;
	result = send(forward->peer, (const char *)bytes, count, 0);
	if (result == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK)
		return SSH_AGAIN;
	return result;
}

void forward_relay(Forward *forward, LIBSSH2_SESSION *session, BOOL *held)
{
	int result;

	if (forward->down_size > forward->down_offset) {
		result = forward_peer_write(forward, forward->down + forward->down_offset,
			forward->down_size - forward->down_offset);
		if (result > 0)
			forward->down_offset += result;
		else if (result != SSH_AGAIN)
			forward->state = F_CLOSE;
		if (forward->down_offset == forward->down_size)
			forward->down_offset = forward->down_size = 0;
	}
	if (!forward->up_count && !forward->peer_eof && !forward->stopping) {
		result = forward_peer_read(forward, forward->up, sizeof forward->up);
		if (result > 0)
			forward->up_count = result;
		else if (!result)
			forward->peer_eof = TRUE;
		else if (result != SSH_AGAIN)
			forward->state = F_CLOSE;
	}
	if (forward->operation == OP_NONE) {
		if (forward->prefer_read && !forward->down_size && !forward->server_eof)
			forward->operation = OP_DOWNLOAD;
		else if (forward->up_count)
			forward->operation = OP_UPLOAD;
		else if (forward->peer_eof && !forward->eof_sent)
			forward->operation = OP_EOF;
		else if (!forward->down_size && !forward->server_eof)
			forward->operation = OP_DOWNLOAD;
	}
	switch (forward->operation) {
	case OP_UPLOAD:
		result = libssh2_channel_write_ex(forward->channel, 0, (const char *)forward->up, forward->up_count);
		if (result > 0) {
			int i;
			forward->up_count -= result;
			for (i = 0; i < forward->up_count; ++i)
				forward->up[i] = forward->up[i + result];
		}
		break;
	case OP_DOWNLOAD:
		result = libssh2_channel_read_ex(forward->channel, 0, (char *)forward->down, sizeof forward->down);
		if (result > 0)
			forward->down_size = result;
		else if (!result && libssh2_channel_eof(forward->channel)) {
			forward->server_eof = TRUE;
			shutdown(forward->peer, 1);
		}
		break;
	case OP_EOF:
		result = libssh2_channel_send_eof(forward->channel);
		if (!result)
			forward->eof_sent = TRUE;
		break;
	default:
		result = 0;
		break;
	}
	if (forward_blocked(session, result, held) && *held) {
		forward->state = F_RELAY;
		return;
	}
	forward->prefer_read = forward->operation == OP_UPLOAD;
	forward->operation = OP_NONE;
	if ((result < 0 && result != SSH_AGAIN) || forward->stopping ||
	    (forward->eof_sent && forward->server_eof && !forward->down_size))
		forward->state = F_CLOSE;
}

