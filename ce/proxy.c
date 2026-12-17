#include "proxy.h"
#include "route_kinds.h"

static void append(Proxy *proxy, const char *next)
{
	while (*next)
		proxy->request[proxy->pending++] = (unsigned char)*next++;
}

static void decimal(Proxy *proxy, unsigned port)
{
	unsigned place = 10000;
	int began = 0, digit;

	while (place) {
		digit = port / place;
		port -= digit * place;
		if (digit || began || place == 1) {
			proxy->request[proxy->pending++] = (unsigned char)('0' + digit);
			began = 1;
		}
		place /= 10;
	}
}

int proxy_start(Proxy *proxy, unsigned kind, const ProfileChar *host, unsigned int port)
{
	int length = 0;
	ProfileChar ch;

	while ((ch = host[length]) != 0 && length + 1 < PROFILE_HOST) {
		if ((ch < '0' || ch > '9') && (ch < 'a' || ch > 'z') &&
		    (ch < 'A' || ch > 'Z') && ch != '.' && ch != '-')
			return 0;
		proxy->host[length++] = (char)ch;
	}
	if (!length || host[length] || !port || port > 65535)
		return 0;
	proxy->host[length] = 0;
	proxy->kind = kind;
	proxy->port = port;
	proxy->sent = proxy->pending = proxy->received = proxy->step = proxy->end = 0;
	proxy->expected = 2;
	if (kind == ROUTE_SOCKS) {
		proxy->request[proxy->pending++] = 5;
		proxy->request[proxy->pending++] = 1;
		proxy->request[proxy->pending++] = 0;
	} else if (kind == ROUTE_HTTP) {
		append(proxy, "CONNECT ");
		append(proxy, proxy->host);
		append(proxy, ":");
		decimal(proxy, port);
		append(proxy, " HTTP/1.1\r\nHost: ");
		append(proxy, proxy->host);
		append(proxy, ":");
		decimal(proxy, port);
		append(proxy, "\r\n\r\n");
	} else
		return 0;
	return 1;
}

static int consume_http(Proxy *proxy, unsigned char byte)
{
	static const char prefix[] = "HTTP/1.";
	static const unsigned char end[] = {'\r','\n','\r','\n'};
	unsigned int index = proxy->received++;

	if (index < sizeof prefix - 1 && byte != (unsigned char)prefix[index])
		return PROXY_FAILED;
	if (index == 7 && byte != '0' && byte != '1')
		return PROXY_FAILED;
	if ((index == 8 && byte != ' ') || (index == 9 && byte != '2') ||
	    ((index == 10 || index == 11) && (byte < '0' || byte > '9')) ||
	    (index == 12 && byte != ' ' && byte != '\r'))
		return PROXY_FAILED;
	if (proxy->received >= PROXY_HTTP_LIMIT)
		return PROXY_FAILED;
	if (byte == end[proxy->end]) {
		if (++proxy->end == sizeof end)
			return index >= 14 ? PROXY_READY : PROXY_FAILED;
	} else
		proxy->end = byte == '\r' ? 1 : 0;
	return PROXY_WAITING;
}

int proxy_consume(Proxy *proxy, unsigned char byte)
{
	unsigned int count, i;

	if (proxy->kind == ROUTE_HTTP)
		return consume_http(proxy, byte);
	count = proxy->received++;
	if (count < sizeof proxy->response)
		proxy->response[count] = byte;
	if (proxy->received < proxy->expected)
		return PROXY_WAITING;
	if (proxy->response[0] != 5 || proxy->response[1] != 0)
		return PROXY_FAILED;
	if (!proxy->step) {
		proxy->request[0] = 5;
		proxy->request[1] = 1;
		proxy->request[2] = 0;
		proxy->request[3] = 3;
		for (i = 0; proxy->host[i]; ++i)
			proxy->request[i + 5] = (unsigned char)proxy->host[i];
		proxy->request[4] = (unsigned char)i;
		proxy->request[i + 5] = proxy->port >> 8;
		proxy->request[i + 6] = proxy->port & 255;
		proxy->pending = i + 7;
		proxy->sent = proxy->received = 0;
		proxy->step = 1;
		proxy->expected = 5;
		return PROXY_WAITING;
	}
	if (proxy->step == 1) {
		if (proxy->response[2])
			return PROXY_FAILED;
		switch (proxy->response[3]) {
		case 1: proxy->expected = 10; break;
		case 3:
			if (!proxy->response[4])
				return PROXY_FAILED;
			proxy->expected = 7 + proxy->response[4];
			break;
		case 4: proxy->expected = 22; break;
		default: return PROXY_FAILED;
		}
		proxy->step = 2;
		return PROXY_WAITING;
	}
	return PROXY_READY;
}
