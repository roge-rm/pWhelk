#include <windows.h>
#ifdef PW_MOBILE
#include "mobile.h"
#else
#include <ras.h>
#endif
#include "remote.h"
#include "transport.h"

static Transport first, second;
static Profile profile;
#ifndef PW_MOBILE
static WCHAR dial_name[] = L"pWhelk network test";
#endif
static HANDLE log_file;
static unsigned short tool_echo_port, tool_remote_port;
static Route route_plan;
static WCHAR tool_path[256], tool_download[256], tool_upload[256];

extern BOOL ssh_runtime_start(LPCWSTR *status);
extern int _libssh2_mbedtls_random(unsigned char *bytes, unsigned int size);

static void log_line(const char *text)
{
	DWORD written;
	const char *end = text;

	while (*end)
		++end;
	WriteFile(log_file, text, end - text, &written, NULL);
	WriteFile(log_file, "\r\n", 2, &written, NULL);
	FlushFileBuffers(log_file);
}

static void log_error(const char *text, const Transport *transport)
{
	char status[80];
	int index;

	log_line(text);
	for (index = 0; index < sizeof status - 1 && transport->status[index]; ++index)
		status[index] = (char)transport->status[index];
	status[index] = 0;
	log_line(status);
}

static void pump(void)
{
	MSG message;

	while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE))
		DispatchMessageW(&message);
	Sleep(10);
}

#ifndef PW_MOBILE
static BOOL create_entry(void)
{
	static RASENTRY entry;
	static const WCHAR device[] = L"Hayes Compatible on COM1:";
	static const WCHAR modem[] = L"modem";
	int index;

	entry.dwSize = sizeof entry;
	entry.dwfOptions = RASEO_RemoteDefaultGateway | RASEO_IpHeaderCompression | RASEO_SwCompression;
	entry.dwCountryID = 1;
	entry.dwCountryCode = 1;
	entry.dwfNetProtocols = RASNP_Ip;
	entry.dwFramingProtocol = RASFP_Ppp;
	entry.szLocalPhoneNumber[0] = L'1';
	for (index = 0; index < sizeof device / sizeof device[0]; ++index)
		entry.szDeviceName[index] = device[index];
	for (index = 0; index < sizeof modem / sizeof modem[0]; ++index)
		entry.szDeviceType[index] = modem[index];
	return RasSetEntryProperties(NULL, dial_name, (LPBYTE)&entry, sizeof entry, NULL, 0) == 0;
}

#endif
static BOOL exchange(Transport *transport, HWND window, const char *reply, Transport *other)
{
	unsigned char data[32], junk[32];
	DWORD start;
	int count, index = 0, matched = 0;
	static const unsigned char packet[] = "Pong\r\n";
	static const char greeting[] = "Ready";

	if (!transport_open(transport, window, &profile, 91, 16))
		return FALSE;
	start = GetTickCount();
	while (transport->state != TRANSPORT_CLOSED && GetTickCount() - start < 40000) {
		pump();
		count = transport_poll(transport, data, sizeof data);
		if (other)
			transport_poll(other, junk, sizeof junk);
		if (profile.protocol == PROTO_RAW && transport->state == TRANSPORT_CONNECTED)
			matched = sizeof greeting - 1;
		if (matched == sizeof greeting - 1)
			break;
		for (index = 0; index < count; ++index) {
			if (data[index] == greeting[matched] && ++matched == sizeof greeting - 1)
				break;
		}
		if (matched == sizeof greeting - 1)
			break;
	}
	if (matched != sizeof greeting - 1) {
		log_line("Peer greeting did not arrive.");
		return FALSE;
	}
	if (!transport_send(transport, packet, sizeof packet - 1)) {
		log_line("Could not queue the reply.");
		return FALSE;
	}
	for (matched = 0, start = GetTickCount(); transport->state != TRANSPORT_CLOSED &&
	    GetTickCount() - start < 10000; ) {
		pump();
		count = transport_poll(transport, data, sizeof data);
		for (index = 0; index < count; ++index) {
			if (data[index] == reply[matched] && !reply[++matched])
				return TRUE;
		}
	}
	if (transport->pending)
		log_line("Client write remained queued.");
	return FALSE;
}

#ifndef PW_MOBILE
static HRASCONN connected_link(void)
{
	RASCONN active[4];
	DWORD bytes = sizeof active, count;

	active[0].dwSize = sizeof active[0];
	if (!RasEnumConnections(active, &bytes, &count) && count)
		return active[0].hrasconn;
	return NULL;
}

static BOOL still_connected(HRASCONN link)
{
	RASCONNSTATUS status;

	status.dwSize = sizeof status;
	return link && !RasGetConnectStatus(link, &status) && status.rasconnstate == RASCS_Connected;
}

static BOOL wait_down(HRASCONN link)
{
	DWORD start = GetTickCount();
	RASCONNSTATUS status;

	while (GetTickCount() - start < 20000) {
		status.dwSize = sizeof status;
		if (RasGetConnectStatus(link, &status) || status.rasconnstate == RASCS_Disconnected)
			return TRUE;
		pump();
	}
	return FALSE;
}

static BOOL borrowed_check(HWND window)
{
	static RASDIALPARAMS parameters;
	HRASCONN external = NULL;
	DWORD start;
	BOOL result = FALSE;
	unsigned int index;

	parameters.dwSize = sizeof parameters;
	for (index = 0; index < sizeof dial_name / sizeof dial_name[0]; ++index)
		parameters.szEntryName[index] = dial_name[index];
	if (RasDial(NULL, NULL, &parameters, (DWORD)-1, window, &external))
		goto done;
	for (start = GetTickCount(); !still_connected(external) && GetTickCount() - start < 40000; )
		pump();
	if (!still_connected(external) || !exchange(&first, window, "Done", NULL))
		goto done;
	transport_close(&first, L"Done");
	result = still_connected(external);
done:
	if (external)
		RasHangUp(external);
	return result;
}

#endif
static BOOL copy_test_file(LPCWSTR from, LPCWSTR to)
{
	HANDLE input, output;
	unsigned char bytes[160];
	DWORD count, written;
	BOOL result = FALSE;

	input = CreateFileW(from, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if (input == INVALID_HANDLE_VALUE)
		return FALSE;
	if (ReadFile(input, bytes, sizeof bytes, &count, NULL) && count < sizeof bytes) {
		output = CreateFileW(to, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
		if (output != INVALID_HANDLE_VALUE) {
			result = WriteFile(output, bytes, count, &written, NULL) && count == written;
			CloseHandle(output);
		}
	}
	CloseHandle(input);
	return result;
}

static BOOL wait_socket(SOCKET connection, BOOL write)
{
	fd_set ready;
	struct timeval timeout;

	ready.fd_count = 1;
	ready.fd_array[0] = connection;
	timeout.tv_sec = timeout.tv_usec = 0;
	return select(0, write ? NULL : &ready, write ? &ready : NULL, NULL, &timeout) > 0;
}

static BOOL relay_exchange(HWND window, int mode, unsigned short listen_port)
{
	struct sockaddr_in address;
	unsigned long nonblocking = 1;
	unsigned char received[32], scratch[256];
	unsigned char socks[] = {5, 1, 0, 5, 1, 0, 1, 127, 0, 0, 1, 0, 0};
	static const unsigned char ping[] = "private forward test";
	const unsigned char *output = mode == FORWARD_SOCKS ? socks : ping;
	SOCKET connection = INVALID_SOCKET;
	DWORD started;
	int expected = mode == FORWARD_SOCKS ? 2 : sizeof ping - 1;
	int pending = mode == FORWARD_SOCKS ? 3 : sizeof ping - 1;
	int written = 0, used = 0, count, index;
	BOOL result = FALSE;

	(void)window;
	if (!ssh_start_forward(first.ssh, mode, listen_port, L"127.0.0.1", tool_echo_port))
		return FALSE;
	socks[11] = tool_echo_port >> 8;
	socks[12] = tool_echo_port & 255;
	for (index = 0; index < sizeof address.sin_zero; ++index)
		address.sin_zero[index] = 0;
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(0x7f000001UL);
	address.sin_port = htons(listen_port);
	connection = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (connection == INVALID_SOCKET || ioctlsocket(connection, FIONBIO, &nonblocking))
		goto done;
	if (connect(connection, (struct sockaddr *)&address, sizeof address) && WSAGetLastError() != WSAEWOULDBLOCK)
		goto done;
	for (started = GetTickCount(); first.state == TRANSPORT_CONNECTED && GetTickCount() - started < 20000; ) {
		pump();
		transport_poll(&first, scratch, sizeof scratch);
		if (written < pending && wait_socket(connection, TRUE)) {
			count = send(connection, (const char *)output + written, pending - written, 0);
			if (count > 0)
				written += count;
		}
		if (wait_socket(connection, FALSE)) {
			count = recv(connection, (char *)received + used, expected - used, 0);
			if (count <= 0)
				break;
			used += count;
		}
		if (used != expected)
			continue;
		if (output == ping) {
			for (index = 0; index < expected && received[index] == ping[index]; ++index)
				;
			result = index == expected;
			break;
		}
		if (received[0] != 5 || received[1])
			break;
		used = written = 0;
		if (expected == 2) {
			pending = sizeof socks - 3;
			output = socks + 3;
			expected = 10;
		} else {
			pending = expected = sizeof ping - 1;
			output = ping;
		}
	}
done:
	if (connection != INVALID_SOCKET)
		closesocket(connection);
	if (first.ssh)
		ssh_stop_forward(first.ssh);
	for (started = GetTickCount(); first.state == TRANSPORT_CONNECTED && GetTickCount() - started < 1000; ) {
		pump();
		transport_poll(&first, scratch, sizeof scratch);
	}
	return result;
}

static BOOL remote_relay_test(void)
{
	static const unsigned char expected[] = "remote loopback payload";
	struct sockaddr_in address;
	unsigned long nonblocking = 1;
	unsigned char scratch[256], bytes[sizeof expected];
	SOCKET listener, peer = INVALID_SOCKET;
	DWORD started;
	int count, used = 0, written = 0, index;
	BOOL good = FALSE;

	listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (listener == INVALID_SOCKET)
		return FALSE;
	for (index = 0; index < sizeof address.sin_zero; ++index)
		address.sin_zero[index] = 0;
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = htonl(0x7f000001UL);
	address.sin_port = htons(3393);
	if (ioctlsocket(listener, FIONBIO, &nonblocking) ||
	    bind(listener, (struct sockaddr *)&address, sizeof address) || listen(listener, 1) ||
	    !ssh_start_forward(first.ssh, FORWARD_REMOTE, tool_remote_port, L"127.0.0.1", 3393))
		goto done;
	for (started = GetTickCount(); first.state == TRANSPORT_CONNECTED && GetTickCount() - started < 30000; ) {
		pump();
		transport_poll(&first, scratch, sizeof scratch);
		if (peer == INVALID_SOCKET && wait_socket(listener, FALSE)) {
			peer = accept(listener, NULL, NULL);
			if (peer != INVALID_SOCKET && ioctlsocket(peer, FIONBIO, &nonblocking))
				break;
		}
		if (peer == INVALID_SOCKET)
			continue;
		if (used < sizeof expected - 1 && wait_socket(peer, FALSE)) {
			count = recv(peer, (char *)bytes + used, sizeof expected - 1 - used, 0);
			if (count <= 0)
				break;
			used += count;
		}
		if (used == sizeof expected - 1 && wait_socket(peer, TRUE)) {
			for (index = 0; index < used && bytes[index] == expected[index]; ++index)
				;
			if (index != used)
				break;
			count = send(peer, (const char *)bytes + written, used - written, 0);
			if (count <= 0)
				break;
			written += count;
			if (written == used) {
				good = TRUE;
				break;
			}
		}
	}
done:
	if (peer != INVALID_SOCKET)
		closesocket(peer);
	closesocket(listener);
	for (started = GetTickCount(); first.state == TRANSPORT_CONNECTED && GetTickCount() - started < 1000; ) {
		pump();
		transport_poll(&first, scratch, sizeof scratch);
	}
	if (first.ssh)
		ssh_stop_forward(first.ssh);
	return good;
}

static BOOL wait_files(void)
{
	unsigned char scratch[256];
	DWORD started;

	for (started = GetTickCount(); first.state == TRANSPORT_CONNECTED && ssh_files_busy(first.ssh) &&
	     GetTickCount() - started < 35000; ) {
		pump();
		transport_poll(&first, scratch, sizeof scratch);
	}
	return first.state == TRANSPORT_CONNECTED && !ssh_files_busy(first.ssh);
}

static BOOL files_test(HWND window)
{
	static const WCHAR local[] = L"\\Storage Card\\download.bin";
	static const WCHAR sample[] = L"\\Storage Card\\sample.bin";
	static const WCHAR missing[] = L"\\Storage Card\\partial.bin";
	static const unsigned char expected[] = "pWhelk private SFTP fixture\r\n";
	unsigned char data[sizeof expected];
	DWORD read;
	HANDLE file;
	int i, length;
	WCHAR absent[256];
	HWND list = CreateWindowExW(0, L"LISTBOX", L"", WS_CHILD, 1, 1, 100, 100, window, NULL, NULL, NULL);

	if (!list || !ssh_files_start(first.ssh, SSH_FILES_BROWSE, NULL, tool_path, list) ||
	    !wait_files() || SendMessageW(list, LB_GETCOUNT, 0, 0) <= 0)
		return FALSE;
	log_line("SFTP listed a remote directory.");
	if (!ssh_files_start(first.ssh, SSH_FILES_DOWNLOAD, local, tool_download, list) || !wait_files())
		return FALSE;
	file = CreateFileW(local, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return FALSE;
	i = ReadFile(file, data, sizeof data, &read, NULL) && read == sizeof expected - 1;
	CloseHandle(file);
	if (!i)
		return FALSE;
	for (i = 0; i < sizeof expected - 1; ++i)
		if (data[i] != expected[i])
			return FALSE;
	log_line("SFTP download matched the fixture.");
	if (!ssh_files_start(first.ssh, SSH_FILES_UPLOAD, sample, tool_upload, list) || !wait_files())
		return FALSE;
	log_line("SFTP upload finished.");
	if (!ssh_files_start(first.ssh, SSH_FILES_DOWNLOAD, local, tool_download, list) ||
	    ssh_files_busy(first.ssh))
		return FALSE;
	for (length = 0; tool_path[length] && length + 20 < sizeof absent / sizeof *absent; ++length)
		absent[length] = tool_path[length];
	if (tool_path[length])
		return FALSE;
	wsprintfW(absent + length, L"/no-such-fixture");
	if (!ssh_files_start(first.ssh, SSH_FILES_DOWNLOAD, missing, absent, list) || !wait_files())
		return FALSE;
	file = CreateFileW(missing, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file != INVALID_HANDLE_VALUE) {
		CloseHandle(file);
		return FALSE;
	}
	log_line("SFTP refused overwrite and removed the failed download.");
	file = CreateFileW(missing, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return FALSE;
	CloseHandle(file);
	transport_close(&first, L"Done");
	file = CreateFileW(missing, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return FALSE;
	CloseHandle(file);
	DeleteFileW(missing);
	log_line("Closing SSH kept the replacement file.");
	return TRUE;
}

static BOOL ssh_check(HWND window, BOOL changed, BOOL tools)
{
	static const unsigned char packet[] = "whe-loop\n";
	static const char ready[] = "WHELK-READY";
	static const char size[] = "17 93";
	static const char done[] = "WHELK-PTY-OK";
	unsigned char data[256];
	WCHAR user[PROFILE_USER], pin[80];
	HANDLE file;
	DWORD start, read, written;
	int count, index, ready_match = 0, size_match = 0, done_match = 0, state = -1;
	BOOL sent = FALSE, drained = FALSE, poll_traced = FALSE;
	char status[80];
	LPCWSTR seed_error;

	CreateDirectoryW(L"\\pWhelk", NULL);
	if (!copy_test_file(L"\\Storage Card\\seed.bin", L"\\pWhelk\\ssh-seed.bin"))
		return FALSE;
	if (!changed) {
		if (!ssh_runtime_start(&seed_error))
			return FALSE;
		for (index = 0; index < 10001; ++index)
			if (_libssh2_mbedtls_random(data, 16))
				return FALSE;
		log_line("SSH generator passed 10,001 requests from a single seed.");
	}
	file = CreateFileW(L"\\Storage Card\\user.bin", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return FALSE;
	if (!ReadFile(file, user, sizeof user, &read, NULL) || read != sizeof user || user[PROFILE_USER - 1]) {
		CloseHandle(file);
		return FALSE;
	}
	CloseHandle(file);
	for (index = 0; index < PROFILE_USER; ++index)
		profile.user[index] = user[index];
	if (changed) {
		file = CreateFileW(L"\\Storage Card\\pin-path.bin", GENERIC_READ, FILE_SHARE_READ,
		                  NULL, OPEN_EXISTING, 0, NULL);
		if (file == INVALID_HANDLE_VALUE)
			return FALSE;
		if (!ReadFile(file, pin, sizeof pin, &read, NULL) || read != sizeof pin || pin[79]) {
			CloseHandle(file);
			return FALSE;
		}
		CloseHandle(file);
		if (!copy_test_file(L"\\Storage Card\\pin.bin", pin))
			return FALSE;
	}
	profile.protocol = PROTO_SSH;
	if (route_plan.kind) {
		for (index = 0; index < PROFILE_USER; ++index)
			route_plan.user[index] = profile.user[index];
		if (!route_save(&profile, &route_plan)) {
			log_line("Could not save the test SSH route.");
			return FALSE;
		}
	}
	if (!transport_open(&first, window, &profile, 91, 16))
		return FALSE;
	for (start = GetTickCount(); first.state != TRANSPORT_CLOSED && GetTickCount() - start < 120000; ) {
		pump();
		if (first.state == TRANSPORT_CONNECTED && !poll_traced) {
			log_line("First SSH shell poll entered.");
		}
		count = transport_poll(&first, data, sizeof data);
		if (state == TRANSPORT_CONNECTED && !poll_traced) {
			log_line("First SSH shell poll returned.");
			poll_traced = TRUE;
		}
		if (state != first.state) {
			state = first.state;
			for (index = 0; index < sizeof status - 1 && first.status[index]; ++index)
				status[index] = (char)first.status[index];
			status[index] = 0;
			log_line(status);
		}
		if (first.state == TRANSPORT_CONNECTED && changed)
			return FALSE;
		if (first.state == TRANSPORT_CONNECTED && tools) {
			if (!relay_exchange(window, FORWARD_LOCAL, 3391)) {
				log_line("Local SSH forward failed.");
				return FALSE;
			}
			log_line("Local SSH forward echoed its payload.");
			if (!relay_exchange(window, FORWARD_SOCKS, 3392)) {
				log_line("SOCKS5 forwarding failed.");
				return FALSE;
			}
			log_line("SOCKS5 SSH forward echoed its payload.");
			if (tool_remote_port && !remote_relay_test()) {
				log_line("Remote SSH forward failed.");
				return FALSE;
			}
			if (tool_remote_port)
				log_line("Remote SSH forward echoed its payload.");
			return files_test(window);
		}
		if (first.state == TRANSPORT_CONNECTED && ready_match == sizeof ready - 1 && !sent) {
			transport_resize(&first, 93, 17);
			if (!transport_send(&first, packet, sizeof packet - 1))
				return FALSE;
			sent = TRUE;
			log_line("SSH shell command was queued.");
		}
		if (sent && !drained && !first.pending) {
			drained = TRUE;
			log_line("SSH client queue drained.");
		}
		if (count) {
			WriteFile(log_file, data, count, &written, NULL);
			FlushFileBuffers(log_file);
		}
		for (index = 0; index < count; ++index) {
			if (ready_match != sizeof ready - 1) {
				if (data[index] == ready[ready_match])
					++ready_match;
				else
					ready_match = data[index] == ready[0] ? 1 : 0;
			}
			if (size_match != sizeof size - 1) {
				if (data[index] == size[size_match])
					++size_match;
				else
					size_match = data[index] == size[0] ? 1 : 0;
			}
			if (done_match != sizeof done - 1) {
				if (data[index] == done[done_match])
					++done_match;
				else
					done_match = data[index] == done[0] ? 1 : 0;
			}
		}
		if (size_match == sizeof size - 1 && done_match == sizeof done - 1) {
			log_line("SSH login, shell I/O and PTY resize passed.");
			return TRUE;
		}
	}
	if (changed) {
		static const WCHAR rejected[] = L"SSH host key changed";
		for (index = 0; rejected[index] && first.status[index] == rejected[index]; ++index)
			;
		if (!rejected[index] && !first.status[index]) {
			log_line("Changed host key rejected before SSH login.");
			return TRUE;
		}
	}
	if (!changed) {
		if (!sent)
			log_line("SSH shell greeting was not received.");
		else if (!drained)
			log_line("SSH client bytes remain queued.");
	}
	log_error("SSH exchange failed", &first);
	return FALSE;
}

static BOOL serial_check(HWND window)
{
	static const WCHAR device[] = L"COM1:";
	static const unsigned char command[] = "AT\r";
	static const char expected[] = "OK";
	unsigned char buffer[32];
	DWORD started;
	int count, index, matched = 0;

	profile.protocol = PROTO_SERIAL;
	profile.port = 9600;
	for (index = 0; index < sizeof device / sizeof device[0]; ++index)
		profile.host[index] = device[index];
	if (!transport_open(&first, window, &profile, 80, 16) ||
	    !transport_send(&first, command, sizeof command - 1)) {
		log_error("COM1 open or write failed.", &first);
		return FALSE;
	}
	for (started = GetTickCount(); first.state == TRANSPORT_CONNECTED && GetTickCount() - started < 10000; ) {
		pump();
		count = transport_poll(&first, buffer, sizeof buffer);
		for (index = 0; index < count; ++index) {
			if (buffer[index] == expected[matched]) {
				if (++matched == sizeof expected - 1) {
					log_line("Serial COM1 sent AT and received OK.");
					return TRUE;
				}
			} else
				matched = buffer[index] == expected[0] ? 1 : 0;
		}
	}
	log_error("COM1 modem did not answer.", &first);
	return FALSE;
}

static BOOL run(HWND window)
{
	HANDLE file;
	unsigned char port[5];
	DWORD count;
	int index;
	static const WCHAR address[] = L"10.0.2.2";
	static const WCHAR dns_name[] = L"cancelled.invalid";
	DWORD error;
#ifdef PW_MOBILE
	DWORD start;
#else
	HRASCONN own;
#endif

	file = CreateFileW(L"\\Storage Card\\network.cfg", GENERIC_READ, FILE_SHARE_READ,
		NULL, OPEN_EXISTING, 0, NULL);
	if (file == INVALID_HANDLE_VALUE)
		return FALSE;
	if (!ReadFile(file, port, sizeof port, &count, NULL) || count != sizeof port) {
		CloseHandle(file);
		return FALSE;
	}
	CloseHandle(file);
	profile.port = ((unsigned short)port[0] << 8) | port[1];
	for (index = 0; index < sizeof address / sizeof address[0]; ++index)
		profile.host[index] = address[index];
	if (port[4] == 9)
		return serial_check(window);
#ifndef PW_MOBILE
	for (index = 0; index < sizeof dial_name / sizeof dial_name[0]; ++index)
		profile.dial[index] = dial_name[index];
	if (!create_entry())
		return FALSE;

#endif
	if (port[4] == 5) {
		tool_echo_port = ((unsigned short)port[2] << 8) | port[3];
		file = CreateFileW(L"\\Storage Card\\tools.bin", GENERIC_READ, FILE_SHARE_READ, NULL,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
		if (file == INVALID_HANDLE_VALUE)
			return FALSE;
		if (!ReadFile(file, tool_path, sizeof tool_path, &count, NULL) || count != sizeof tool_path ||
		    !ReadFile(file, tool_download, sizeof tool_download, &count, NULL) || count != sizeof tool_download ||
		    !ReadFile(file, tool_upload, sizeof tool_upload, &count, NULL) || count != sizeof tool_upload ||
		    !ReadFile(file, &tool_remote_port, sizeof tool_remote_port, &count, NULL) || count != sizeof tool_remote_port) {
			CloseHandle(file);
			return FALSE;
		}
		CloseHandle(file);
	}
	if (port[4] >= 3 && port[4] <= 8) {
		if (port[4] >= 6) {
			static const WCHAR target[] = L"127.0.0.1";
			Route route;

			for (index = 0; index < sizeof target / sizeof target[0]; ++index)
				profile.host[index] = target[index];
			route_load(&profile, &route);
			route.kind = port[4] == 6 ? ROUTE_HTTP : port[4] == 7 ? ROUTE_SOCKS : ROUTE_JUMP;
			route.port = ((unsigned short)port[2] << 8) | port[3];
			for (index = 0; index < sizeof address / sizeof address[0]; ++index)
				route.host[index] = address[index];
			/* Save after ssh_check reads its test username. */
			route_plan = route;
		}
		ShowWindow(window, SW_SHOW);
		return ssh_check(window, port[4] == 4, port[4] == 5);
	}

	if (port[4] == 1) {
		profile.protocol = PROTO_TELNET;
#ifdef PW_MOBILE
		if (!exchange(&first, window, "Done", NULL))
			return FALSE;
		transport_close(&first, L"Done");
#else
		if (!borrowed_check(window))
			return FALSE;
		log_line("Borrowed link stayed connected after the session closed.");
#endif
		log_line("Telnet and NAWS exchange passed.");
		return TRUE;
	}

	profile.protocol = PROTO_RAW;
	if (!exchange(&first, window, "Done", NULL)) {
		log_error("Raw exchange failed", &first);
		return FALSE;
	}
	log_line("Raw exchange passed.");
#ifndef PW_MOBILE
	own = connected_link();
	log_line(still_connected(own) ? "Owned link is up." : "Could not identify the owned link.");
#endif
	if (port[4] == 0) {
		if (remote_acquire(window, profile.dial, &error) != REMOTE_DIALLING)
			return FALSE;
		transport_close(&first, L"Done");
#ifndef PW_MOBILE
		if (!still_connected(own))
			return FALSE;
#endif
		remote_release();
#ifndef PW_MOBILE
		if (!wait_down(own))
			return FALSE;
		log_line("Shared owned link stayed up for the second reference and closed afterward.");
#endif
	} else {
		profile.protocol = PROTO_TELNET;
		profile.port = ((unsigned short)port[2] << 8) | port[3];
		if (!exchange(&second, window, "Done", &first)) {
			log_error("Telnet exchange failed", &second);
			return FALSE;
		}
		log_line("Telnet and NAWS exchange passed.");
		transport_close(&first, L"Done");
#ifndef PW_MOBILE
		if (!still_connected(own))
			return FALSE;
		log_line("Shared owned link stayed up for the second session.");
#endif
		transport_close(&second, L"Done");
#ifndef PW_MOBILE
		if (!wait_down(own))
			return FALSE;
		log_line("Owned link closed after the last session.");
#endif
	}

	profile.dial[0] = 0;
	for (index = 0; index < sizeof dns_name / sizeof dns_name[0]; ++index)
		profile.host[index] = dns_name[index];
	if (!transport_open(&first, window, &profile, 91, 16))
		return FALSE;
#ifdef PW_MOBILE
	start = GetTickCount();
	while (first.state == TRANSPORT_DIALLING && GetTickCount() - start < 40000) {
		pump();
		transport_poll(&first, port, sizeof port);
	}
#endif
	if (first.state != TRANSPORT_RESOLVING)
		return FALSE;
	transport_close(&first, L"Cancelled");
	if (first.state != TRANSPORT_CLOSED || transport_poll(&first, port, sizeof port) != 0)
		return FALSE;
	log_line("Pending DNS lookup cancelled.");
	return TRUE;
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPWSTR arguments, int show)
{
	static WNDCLASSW type;
	HWND window;
	BOOL passed;

	(void)previous;
	(void)arguments;
	(void)show;
	type.lpfnWndProc = DefWindowProcW;
	type.hInstance = instance;
	type.lpszClassName = L"pWhelkNetTest";
	RegisterClassW(&type);
	window = CreateWindowExW(0, type.lpszClassName, L"pWhelk SSH test", WS_CAPTION | WS_SYSMENU,
		0, 0, 150, 32, NULL, NULL, instance, NULL);
	if (!window)
		return 1;
	log_file = CreateFileW(L"\\Storage Card\\netcheck.txt", GENERIC_WRITE, FILE_SHARE_READ, NULL,
		CREATE_ALWAYS, 0, NULL);
	if (log_file == INVALID_HANDLE_VALUE)
		return 1;
#ifdef PW_MOBILE
	wm_init(instance);
#endif
	ssh_set_instance(instance);
	passed = run(window);
	if (first.state != TRANSPORT_CLOSED)
		transport_close(&first, L"Done");
	if (second.state != TRANSPORT_CLOSED)
		transport_close(&second, L"Done");
	ssh_shutdown();
	log_line(passed ? "Network test passed." : "Network test failed.");
	CloseHandle(log_file);
	MessageBoxW(NULL, passed ? L"Network test passed." : L"See netcheck.txt.", L"pWhelk Network", MB_OK);
	return passed ? 0 : 1;
}
