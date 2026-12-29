#include "transport.h"
#include "remote.h"
#include "ssh/dialog.h"

#define CONNECT_TIMEOUT 15000UL
/* For all of a host's addresses together. */
#define CONNECT_TOTAL 45000UL
#define LOOKUP_TIMEOUT 15000UL
#define DIAL_TIMEOUT 60000UL
#define TELNET_REPLY_LIMIT 16

static void set_status(Transport *transport, LPCWSTR status)
{
	int index;

	for (index = 0; index < sizeof transport->status / sizeof(WCHAR) - 1 && status[index]; ++index)
		transport->status[index] = status[index];
	transport->status[index] = 0;
}

void transport_close(Transport *transport, LPCWSTR status)
{
	if (transport->serial && transport->serial != INVALID_HANDLE_VALUE) {
		CloseHandle(transport->serial);
		transport->serial = NULL;
	}
	if (transport->socket != INVALID_SOCKET)
		closesocket(transport->socket);
	transport->socket = INVALID_SOCKET;
	if (transport->ssh) {
		ssh_stop(transport->ssh);
		transport->ssh = NULL;
	}
	if (transport->jump) {
		ssh_stop(transport->jump);
		transport->jump = NULL;
	}
	transport->state = TRANSPORT_CLOSED;
	if (transport->lookup) {
		lookup_cancel(transport->lookup);
		transport->lookup = NULL;
	}
	if (transport->remote) {
		remote_release();
		transport->remote = FALSE;
	}
	transport->sent = transport->pending = 0;
	if (status != transport->status)
		set_status(transport, status);
}

static void socket_error(Transport *transport, LPCWSTR action, int code)
{
	wsprintfW(transport->status, L"%s (%d)", action, code);
	transport_close(transport, transport->status);
}

static BOOL parse_address(LPCWSTR next, unsigned long *address)
{
	unsigned long ipv4 = 0;
	unsigned int octet, digits;
	int part;

	for (part = 0; part < 4; ++part) {
		octet = digits = 0;
		while (*next >= L'0' && *next <= L'9') {
			octet = octet * 10 + *next++ - L'0';
			if (++digits > 3 || octet > 255)
				return FALSE;
		}
		if (!digits || *next != (part == 3 ? L'\0' : L'.'))
			return FALSE;
		ipv4 = (ipv4 << 8) | octet;
		++next;
	}
	*address = htonl(ipv4);
	return TRUE;
}

static void enter_connection(Transport *transport)
{
	LPCWSTR status;
	if (transport->protocol == PROTO_SSH) {
		transport->ssh = ssh_start(transport->window, transport->socket, transport->host,
		                           transport->port, transport->user, &status);
		if (!transport->ssh) {
			transport_close(transport, status);
			return;
		}
		transport->state = TRANSPORT_SECURING;
	} else {
		transport->state = TRANSPORT_CONNECTED;
		status = L"Connected";
	}
	set_status(transport, status);
}

static void connected(Transport *transport)
{
	LPCWSTR status;

	if (transport->route.kind == ROUTE_SOCKS || transport->route.kind == ROUTE_HTTP) {
		if (!proxy_start(&transport->proxy, transport->route.kind, transport->host, transport->port)) {
			transport_close(transport, L"Invalid destination hostname for proxy");
			return;
		}
		transport->state = TRANSPORT_PROXY;
		transport->started = network_ticks();
		set_status(transport, L"Opening proxy tunnel");
	} else if (transport->route.kind == ROUTE_JUMP) {
		transport->jump = ssh_start_gateway(transport->window, transport->socket,
			transport->route.host, transport->route.port, transport->route.user, &status);
		if (!transport->jump) {
			transport_close(transport, status);
			return;
		}
		transport->state = TRANSPORT_JUMP_LOGIN;
		set_status(transport, L"Signing in to SSH jump host");
	} else
		enter_connection(transport);
}

static int proxy_ready(SOCKET socket, BOOL writing)
{
	fd_set set;
	struct timeval timeout;

	set.fd_count = 1;
	set.fd_array[0] = socket;
	timeout.tv_sec = timeout.tv_usec = 0;
	return select(0, writing ? NULL : &set, writing ? &set : NULL, NULL, &timeout);
}

static void poll_proxy(Transport *transport)
{
	Proxy *proxy = &transport->proxy;
	unsigned char byte;
	int result, budget, error;

	if (network_ticks() - transport->started >= CONNECT_TIMEOUT) {
		transport_close(transport, L"Proxy connection timed out");
		return;
	}
	for (budget = 64; budget; --budget) {
		if (proxy->pending > proxy->sent) {
			result = proxy_ready(transport->socket, TRUE);
			if (result <= 0)
				break;
			result = send(transport->socket, (const char *)proxy->request + proxy->sent,
			              proxy->pending - proxy->sent, 0);
			if (result <= 0)
				break;
			proxy->sent += result;
		} else {
			result = proxy_ready(transport->socket, FALSE);
			if (result <= 0)
				break;
			result = recv(transport->socket, (char *)&byte, 1, 0);
			if (result <= 0) {
				if (!result) {
					transport_close(transport, L"Proxy closed the connection");
					return;
				}
				break;
			}
			result = proxy_consume(proxy, byte);
			if (result == PROXY_READY) {
				enter_connection(transport);
				return;
			}
			if (result == PROXY_FAILED) {
				transport_close(transport, L"Proxy refused the connection");
				return;
			}
		}
	}
	if (budget && result == SOCKET_ERROR) {
		error = WSAGetLastError();
		if (error != WSAEWOULDBLOCK && error != WSAEINTR)
			socket_error(transport, L"Proxy I/O failed", error);
	}
}

static void poll_jump(Transport *transport)
{
	LPCWSTR status = NULL, failure;
	int result;

	if (transport->state == TRANSPORT_JUMP_LOGIN) {
		result = ssh_advance(transport->jump, 0, 0, &status);
		if (result > 0) {
			transport->state = TRANSPORT_JUMP_CHANNEL;
			transport->started = network_ticks();
		}
	} else {
		if (network_ticks() - transport->started >= CONNECT_TIMEOUT) {
			transport_close(transport, L"SSH jump channel timed out");
			return;
		}
		result = ssh_gateway_open(transport->jump, transport->host, transport->port, &status);
		if (result > 0) {
			transport->ssh = ssh_start_via(transport->jump, transport->host,
				transport->port, transport->user, &status);
			if (transport->ssh)
				transport->state = TRANSPORT_SECURING;
			else
				result = -1;
		}
	}
	failure = ssh_seed_failure();
	if (failure || result < 0)
		transport_close(transport, failure ? failure : status);
	else if (status)
		set_status(transport, status);
}

static void connect_next(Transport *transport, int error)
{
	struct sockaddr_in address;
	u_long nonblocking = 1;
	int index, nodelay = 1;

	if (transport->socket != INVALID_SOCKET) {
		closesocket(transport->socket);
		transport->socket = INVALID_SOCKET;
	}
	for (index = 0; index < sizeof address.sin_zero; ++index)
		address.sin_zero[index] = 0;
	address.sin_family = AF_INET;
	address.sin_port = htons(transport->route.kind ? transport->route.port : transport->port);
	while (transport->address_next < transport->address_count) {
		transport->started = network_ticks();
		if (transport->started - transport->connect_started >= CONNECT_TOTAL) {
			transport_close(transport, L"Connection timed out");
			return;
		}
		address.sin_addr.s_addr = transport->addresses[transport->address_next++];
		transport->socket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if (transport->socket == INVALID_SOCKET ||
		    ioctlsocket(transport->socket, FIONBIO, &nonblocking) == SOCKET_ERROR) {
			socket_error(transport, L"Could not open socket", WSAGetLastError());
			return;
		}
		setsockopt(transport->socket, IPPROTO_TCP, TCP_NODELAY, (const char *)&nodelay, sizeof nodelay);
		if (connect(transport->socket, (struct sockaddr *)&address, sizeof address) == 0) {
			connected(transport);
			return;
		}
		error = WSAGetLastError();
		if (error == WSAEWOULDBLOCK || error == WSAEINPROGRESS) {
			transport->state = TRANSPORT_CONNECTING;
			set_status(transport, L"Connecting");
			return;
		}
		closesocket(transport->socket);
		transport->socket = INVALID_SOCKET;
	}
	socket_error(transport, L"Could not connect", error);
}

static void start_connect(Transport *transport)
{
	transport->address_next = 0;
	transport->connect_started = network_ticks();
	connect_next(transport, 0);
}

static void start_lookup(Transport *transport)
{
	int error;
	LPCWSTR connection_host = transport->route.kind ? transport->route.host : transport->host;

	if (parse_address(connection_host, transport->addresses)) {
		transport->address_count = 1;
		start_connect(transport);
		return;
	}
	transport->lookup = lookup_start(connection_host, &error);
	if (transport->lookup) {
		transport->state = TRANSPORT_RESOLVING;
		transport->started = network_ticks();
		set_status(transport, L"Resolving host");
	} else {
		socket_error(transport, L"Could not start host lookup", error);
	}
}

static void check_dial(Transport *transport)
{
	DWORD error;
	int state;

	if (network_ticks() - transport->started >= DIAL_TIMEOUT) {
		transport_close(transport, L"Remote Networking timed out");
		return;
	}
	if (transport->remote)
		state = remote_check(&error);
	else {
		state = remote_acquire(transport->window, transport->dial, &error);
		if (state == REMOTE_DIALLING)
			transport->remote = TRUE;
	}
	if (state == REMOTE_UP)
		start_lookup(transport);
	else if (state == REMOTE_DOWN)
		socket_error(transport, L"Remote Networking failed", error);
}

static BOOL open_serial(Transport *transport)
{
	DCB settings;
	COMMTIMEOUTS timeouts;
	LPCWSTR name = transport->host;

	if (name[0] != 'C' || name[1] != 'O' || name[2] != 'M' ||
	    name[3] < '0' || name[3] > '9' || name[4] != ':' || name[5]) {
		transport_close(transport, L"Use a CE port name such as COM1:");
		return FALSE;
	}
	transport->serial = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
	if (transport->serial == INVALID_HANDLE_VALUE) {
		socket_error(transport, L"Could not open the COM port", GetLastError());
		return FALSE;
	}
	settings.DCBlength = sizeof settings;
	if (!GetCommState(transport->serial, &settings)) {
		socket_error(transport, L"Could not read COM settings", GetLastError());
		return FALSE;
	}
	settings.BaudRate = profile_baud(transport->port);
	settings.ByteSize = 8;
	settings.Parity = NOPARITY;
	settings.StopBits = ONESTOPBIT;
	settings.fBinary = TRUE;
	settings.fParity = FALSE;
	settings.fOutxCtsFlow = FALSE;
	settings.fOutxDsrFlow = FALSE;
	settings.fDtrControl = DTR_CONTROL_ENABLE;
	settings.fDsrSensitivity = FALSE;
	settings.fOutX = FALSE;
	settings.fInX = FALSE;
	settings.fErrorChar = FALSE;
	settings.fNull = FALSE;
	settings.fRtsControl = RTS_CONTROL_ENABLE;
	settings.fAbortOnError = FALSE;
	timeouts.ReadIntervalTimeout = ~(DWORD)0;
	timeouts.ReadTotalTimeoutMultiplier = timeouts.ReadTotalTimeoutConstant = 0;
	timeouts.WriteTotalTimeoutMultiplier = 0;
	timeouts.WriteTotalTimeoutConstant = 50;
	if (!SetCommState(transport->serial, &settings) || !SetCommTimeouts(transport->serial, &timeouts)) {
		socket_error(transport, L"Could not set COM speed or timeouts", GetLastError());
		return FALSE;
	}
	transport->state = TRANSPORT_CONNECTED;
	set_status(transport, L"Connected (Serial)");
	return TRUE;
}

BOOL transport_open(Transport *transport, HWND window, const Profile *profile, int columns, int rows)
{
	DWORD error;
	int state, index;

	transport->socket = INVALID_SOCKET;
	transport->serial = NULL;
	transport->window = window;
	transport->state = TRANSPORT_DIALLING;
	transport->sent = transport->pending = 0;
	transport->lookup = NULL;
	transport->ssh = NULL;
	transport->jump = NULL;
	transport->remote = FALSE;
	transport->protocol = profile->protocol;
	transport->line_ending = profile->line_ending;
	transport->port = profile->port;
	transport->columns = columns;
	transport->rows = rows;
	for (index = 0; index < PROFILE_HOST; ++index)
		transport->host[index] = profile->host[index];
	for (index = 0; index < PROFILE_USER; ++index)
		transport->user[index] = profile->user[index];
	for (index = 0; index < PROFILE_DIAL; ++index)
		transport->dial[index] = profile->dial[index];
	if (route_load(profile, &transport->route) < 0) {
		transport_close(transport, L"SSH route settings could not be read");
		return FALSE;
	}
	if (transport->protocol == PROTO_SERIAL)
		return open_serial(transport);
	telnet_reset(&transport->telnet);
	telnet_size(&transport->telnet, columns, rows, NULL, NULL);
	transport->started = network_ticks();
	state = remote_acquire(window, transport->dial, &error);
	if (state == REMOTE_DIALLING)
		transport->remote = TRUE;
	if (state == REMOTE_DOWN)
		socket_error(transport, L"Remote Networking failed", error);
	else if (state == REMOTE_IDLE && !transport->dial[0])
		start_lookup(transport);
	else
		set_status(transport, L"Remote Networking");
	return transport->state != TRANSPORT_CLOSED;
}

static void check_lookup(Transport *transport)
{
	int count, error;

	count = lookup_poll(transport->lookup, transport->addresses, &error);
	if (count >= 0) {
		transport->lookup = NULL;
		if (count) {
			transport->address_count = count;
			start_connect(transport);
		} else {
			socket_error(transport, L"Host lookup failed", error ? error : WSAHOST_NOT_FOUND);
		}
	} else if (network_ticks() - transport->started >= LOOKUP_TIMEOUT) {
		transport_close(transport, L"Host lookup timed out");
	}
}

static void check_connect(Transport *transport)
{
	fd_set writable, failed;
	struct timeval timeout;
	int result, error, length;

	writable.fd_count = failed.fd_count = 1;
	writable.fd_array[0] = failed.fd_array[0] = transport->socket;
	timeout.tv_sec = timeout.tv_usec = 0;
	result = select(0, NULL, &writable, &failed, &timeout);
	if (result == SOCKET_ERROR) {
		socket_error(transport, L"Could not check connection", WSAGetLastError());
	} else if (result > 0 && failed.fd_count) {
		error = 0;
		length = sizeof error;
		if (getsockopt(transport->socket, SOL_SOCKET, SO_ERROR, (char *)&error, &length) == SOCKET_ERROR)
			error = WSAGetLastError();
		connect_next(transport, error ? error : WSAECONNREFUSED);
	} else if (result > 0 && writable.fd_count) {
		/* Winsock signals success here. Some CE ROMs reject SO_ERROR on a working socket. */
		connected(transport);
	} else if (network_ticks() - transport->started >= CONNECT_TIMEOUT ||
	           network_ticks() - transport->connect_started >= CONNECT_TOTAL) {
		if (transport->address_next < transport->address_count)
			connect_next(transport, WSAETIMEDOUT);
		else
			transport_close(transport, L"Connection timed out");
	}
}

static void send_pending(Transport *transport)
{
	int count, code;

	count = send(transport->socket, (const char *)transport->outgoing + transport->sent,
		transport->pending - transport->sent, 0);
	if (count == SOCKET_ERROR) {
		code = WSAGetLastError();
		if (code != WSAEWOULDBLOCK)
			socket_error(transport, L"Could not send", code);
	} else if (!count) {
		transport_close(transport, L"Connection closed while sending");
	} else {
		transport->sent += count;
		if (transport->sent == transport->pending)
			transport->sent = transport->pending = 0;
	}
}

static int queue_output(void *context, const unsigned char *bytes, int count)
{
	Transport *transport = (Transport *)context;
	int index;

	if (count > TRANSPORT_SEND_LIMIT - (transport->pending - transport->sent))
		return 0;
	if (count > TRANSPORT_SEND_LIMIT - transport->pending) {
		transport->pending -= transport->sent;
		for (index = 0; index < transport->pending; ++index)
			transport->outgoing[index] = transport->outgoing[index + transport->sent];
		transport->sent = 0;
	}
	for (index = 0; index < count; ++index)
		transport->outgoing[transport->pending++] = bytes[index];
	return 1;
}

BOOL transport_send(Transport *transport, const unsigned char *bytes, int count)
{
	unsigned char wire[TRANSPORT_SEND_LIMIT];

	if (transport->state != TRANSPORT_CONNECTED)
		return FALSE;
	if (transport->protocol == PROTO_TELNET) {
		count = telnet_encode(wire, sizeof wire, bytes, count);
		if (count < 0 || transport->pending - transport->sent + count > TRANSPORT_SEND_LIMIT / 2)
			return FALSE;
		bytes = wire;
	}
	return queue_output(transport, bytes, count);
}

void transport_resize(Transport *transport, int columns, int rows)
{
	transport->columns = columns;
	transport->rows = rows;
}

static int poll_ssh(Transport *transport, unsigned char *bytes, int capacity)
{
	LPCWSTR status = NULL;
	LPCWSTR seed_error = ssh_seed_failure();
	int result, written;

	if (seed_error) {
		transport_close(transport, seed_error);
		return 0;
	}
	if (transport->state == TRANSPORT_SECURING) {
		result = ssh_advance(transport->ssh, transport->columns, transport->rows, &status);
		seed_error = ssh_seed_failure();
		if (seed_error || result < 0)
			transport_close(transport, seed_error ? seed_error : status);
		else {
			if (result)
				transport->state = TRANSPORT_CONNECTED;
			if (status)
				set_status(transport, status);
		}
		return 0;
	}
	result = ssh_pump(transport->ssh, bytes, capacity, transport->outgoing + transport->sent,
	                  transport->pending - transport->sent, transport->columns, transport->rows,
	                  &written, &status);
	seed_error = ssh_seed_failure();
	if (seed_error || result < 0) {
		transport_close(transport, seed_error ? seed_error : status);
		return 0;
	}
	transport->sent += written;
	if (transport->sent == transport->pending)
		transport->sent = transport->pending = 0;
	return result;
}

static int poll_serial(Transport *transport, unsigned char *bytes, int capacity)
{
	DWORD transferred;
	int pending = transport->pending - transport->sent;

	if (pending) {
		if (pending > 128)
			pending = 128;
		if (!WriteFile(transport->serial, transport->outgoing + transport->sent, pending, &transferred, NULL)) {
			socket_error(transport, L"COM write failed", GetLastError());
			return 0;
		}
		transport->sent += transferred;
		if (transport->sent == transport->pending)
			transport->sent = transport->pending = 0;
	}
	if (!ReadFile(transport->serial, bytes, capacity, &transferred, NULL)) {
		socket_error(transport, L"COM read failed", GetLastError());
		return 0;
	}
	return transferred;
}

int transport_poll(Transport *transport, unsigned char *bytes, int capacity)
{
	fd_set readable;
	struct timeval timeout;
	int count, code, ready, read_limit = capacity;

	switch (transport->state) {
	case TRANSPORT_CLOSED: return 0;
	case TRANSPORT_DIALLING: check_dial(transport); return 0;
	case TRANSPORT_RESOLVING: check_lookup(transport); return 0;
	case TRANSPORT_CONNECTING: check_connect(transport); return 0;
	case TRANSPORT_PROXY: poll_proxy(transport); return 0;
	case TRANSPORT_JUMP_LOGIN: case TRANSPORT_JUMP_CHANNEL: poll_jump(transport); return 0;
	}
	if (transport->serial && transport->serial != INVALID_HANDLE_VALUE)
		return poll_serial(transport, bytes, capacity);
	if (transport->jump && ssh_gateway_pump(transport->jump) < 0) {
		transport_close(transport, L"SSH jump channel closed");
		return 0;
	}
	if (transport->ssh)
		return poll_ssh(transport, bytes, capacity);
	if (transport->pending)
		send_pending(transport);
	if (transport->socket == INVALID_SOCKET)
		return 0;
	if (transport->protocol == PROTO_TELNET) {
		int reply_space;
		telnet_size(&transport->telnet, transport->columns, transport->rows, queue_output, transport);
		reply_space = TRANSPORT_SEND_LIMIT - (transport->pending - transport->sent) - TELNET_REPLY_LIMIT;
		/* A short DO NAWS command can queue WILL and a full size response. */
		if (reply_space < 8)
			return 0;
		if ((reply_space >> 3) < read_limit)
			read_limit = reply_space >> 3;
	}
	if (read_limit <= 0)
		return 0;
	/* CE Winsock can wait in recv when there are no bytes to read. */
	readable.fd_count = 1;
	readable.fd_array[0] = transport->socket;
	timeout.tv_sec = timeout.tv_usec = 0;
	ready = select(0, &readable, NULL, NULL, &timeout);
	if (!ready)
		return 0;
	if (ready == SOCKET_ERROR) {
		code = WSAGetLastError();
		if (code != WSAEINTR)
			socket_error(transport, L"Could not check for incoming data", code);
		return 0;
	}
	count = recv(transport->socket, (char *)bytes, read_limit, 0);
	if (count > 0) {
		if (transport->protocol == PROTO_TELNET)
			count = telnet_receive(&transport->telnet, bytes, count, queue_output, transport);
		if (count >= 0)
			return count;
		transport_close(transport, L"Could not queue Telnet reply");
	} else if (!count) {
		transport_close(transport, L"Remote closed the connection");
	} else {
		code = WSAGetLastError();
		if (code != WSAEWOULDBLOCK && code != WSAEINTR)
			socket_error(transport, L"Could not receive", code);
	}
	return 0;
}
