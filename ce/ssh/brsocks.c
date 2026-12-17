#include "forward_internal.h"

void forward_socks_reply(Forward *forward, int code)
{
	int i;

	forward->socks_reply_code = code;
	forward->down[0] = 5;
	forward->down[1] = (unsigned char)code;
	forward->down[2] = 0;
	forward->down[3] = 1;
	for (i = 4; i < 10; ++i)
		forward->down[i] = 0;
	forward->down_size = 10;
	forward->down_offset = 0;
	forward->socks_phase = S_REPLY;
	forward->state = F_SOCKS;
}

void forward_socks_handshake(Forward *forward)
{
	unsigned char *data = forward->up;
	WCHAR address[16];
	int i, result, size, offset;

	if (forward->down_size) {
		result = forward_peer_write(forward, forward->down + forward->down_offset,
			forward->down_size - forward->down_offset);
		if (result == SSH_AGAIN)
			return;
		if (result <= 0) {
			forward->state = F_CLOSE;
			return;
		}
		forward->down_offset += result;
		if (forward->down_offset != forward->down_size)
			return;
		forward->down_size = forward->down_offset = 0;
		if (forward->socks_phase == S_REPLY) {
			forward->state = forward->socks_reply_code ? F_CLOSE : F_RELAY;
			return;
		}
		if (forward->socks_reply_code) {
			forward->state = F_CLOSE;
			return;
		}
		forward->socks_phase = S_REQUEST;
		forward->socks_expected = 5;
		forward->socks_length = 0;
		return;
	}

	result = forward_peer_read(forward, data + forward->socks_length, forward->socks_expected - forward->socks_length);
	if (result == SSH_AGAIN)
		return;
	if (result <= 0) {
		forward->state = F_CLOSE;
		return;
	}
	forward->socks_length += result;
	if (forward->socks_length != forward->socks_expected)
		return;
	switch (forward->socks_phase) {
	case S_GREETING:
		if (data[0] != 5 || !data[1]) {
			forward->state = F_CLOSE;
			return;
		}
		forward->socks_expected = 2 + data[1];
		forward->socks_phase = S_METHODS;
		break;
	case S_METHODS:
		for (i = 2; i < forward->socks_length && data[i] != 0; ++i)
			;
		forward->socks_reply_code = i == forward->socks_length ? 255 : 0;
		forward->down[0] = 5;
		forward->down[1] = (unsigned char)forward->socks_reply_code;
		forward->down_size = 2;
		forward->socks_phase = S_METHOD_REPLY;
		break;
	case S_REQUEST:
		if (data[0] != 5 || data[1] != 1 || data[2]) {
			forward_socks_reply(forward, 7);
			return;
		}
		if (data[3] == 1)
			forward->socks_expected = 10;
		else if (data[3] == 3 && data[4])
			forward->socks_expected = 7 + data[4];
		else {
			forward_socks_reply(forward, 8);
			return;
		}
		forward->socks_phase = S_TARGET;
		break;
	case S_TARGET:
		if (data[3] == 1) {
			wsprintfW(address, L"%u.%u.%u.%u", data[4], data[5], data[6], data[7]);
			for (i = 0; address[i]; ++i)
				forward->target[i] = (char)address[i];
			forward->target[i] = 0;
			offset = 8;
		} else {
			size = data[4];
			for (i = 0; i < size; ++i) {
				if (data[i + 5] <= 32 || data[i + 5] >= 127) {
					forward_socks_reply(forward, 4);
					return;
				}
				forward->target[i] = (char)data[i + 5];
			}
			forward->target[size] = 0;
			offset = 5 + size;
		}
		forward->target_port = (data[offset] << 8) | data[offset + 1];
		if (!forward->target_port) {
			forward_socks_reply(forward, 4);
			return;
		}
		forward->state = F_OPEN;
		break;
	}
}

