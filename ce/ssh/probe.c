#include <windows.h>
#include <winsock.h>
#include <ras.h>

typedef struct _LIBSSH2_SESSION LIBSSH2_SESSION;

int libssh2_init(int flags);
void libssh2_exit(void);
LIBSSH2_SESSION *libssh2_session_init_ex(
    void *(*allocate)(unsigned int, void **), void (*release)(void *, void **),
    void *(*resize)(void *, unsigned int, void **), void *context);
int libssh2_session_free(LIBSSH2_SESSION *session);
void libssh2_session_set_timeout(LIBSSH2_SESSION *session, long timeout);
int libssh2_session_method_pref(LIBSSH2_SESSION *session, int method, const char *names);
const char *libssh2_session_methods(LIBSSH2_SESSION *session, int method);
int libssh2_session_handshake(LIBSSH2_SESSION *session, SOCKET connection);
const char *libssh2_hostkey_hash(LIBSSH2_SESSION *session, int type);
int libssh2_session_last_error(LIBSSH2_SESSION *session, char **message, int *len, int copy);
int mbedtls_platform_set_calloc_free(void *(*allocate)(unsigned int, unsigned int), void (*release)(void *));
void *calloc(unsigned int count, unsigned int size);
void free(void *pointer);
int snprintf(char *buf, unsigned int size, const char *format, ...);

#define METHOD_KEX 0
#define METHOD_HOSTKEY 1
#define METHOD_CRYPT_CS 2
#define METHOD_CRYPT_SC 3
#define METHOD_MAC_CS 4
#define METHOD_MAC_SC 5
#define HASH_SHA256 3

static const WCHAR setup_path[] = L"\\Storage Card\\sshprobe.dat";
static const WCHAR log_path[] = L"\\Storage Card\\sshprobe.txt";
static unsigned char seed[64];
static unsigned int seed_offset;
static DWORD clock_start;
static HANDLE log_file;
static HRASCONN dial_connection;
static HWND dial_window;
static DWORD heap_bytes, heap_peak;

int ssh_ce_seeded;

static void erase(void *data, unsigned int size)
{
    volatile unsigned char *byte = data;
    while (size--)
        *byte++ = 0;
}

int ssh_ce_entropy(void *context, unsigned char *output, unsigned int size)
{
    unsigned int index;
    (void)context;
    if (size > sizeof seed - seed_offset)
        return -1;
    for (index = 0; index < size; ++index) {
        output[index] = seed[seed_offset];
        ((volatile unsigned char *)seed)[seed_offset++] = 0;
    }
    return 0;
}

long ssh_ce_time(long *now)
{
    long seconds = (GetTickCount() - clock_start) / 1000;
    if (now)
        *now = seconds;
    return seconds;
}

int gettimeofday(struct timeval *time, void *zone)
{
    DWORD elapsed = GetTickCount() - clock_start;
    (void)zone;
    if (time) {
        time->tv_sec = elapsed / 1000;
        time->tv_usec = elapsed % 1000 * 1000;
    }
    return 0;
}

static void account_allocation(void *pointer)
{
    if (pointer) {
        heap_bytes += LocalSize(pointer);
        if (heap_bytes > heap_peak)
            heap_peak = heap_bytes;
    }
}

static void *measure_calloc(unsigned int count, unsigned int size)
{
    void *pointer = calloc(count, size);
    account_allocation(pointer);
    return pointer;
}

static void measure_free(void *pointer)
{
    if (pointer) {
        heap_bytes -= LocalSize(pointer);
        free(pointer);
    }
}

static void *session_allocate(unsigned int size, void **context)
{
    (void)context;
    return measure_calloc(1, size);
}

static void session_release(void *pointer, void **context)
{
    (void)context;
    measure_free(pointer);
}

static void *session_resize(void *pointer, unsigned int size, void **context)
{
    unsigned int old_size, index;
    unsigned char *new_pointer;
    unsigned char *old_pointer = pointer;

    (void)context;
    if (!size) {
        measure_free(pointer);
        return NULL;
    }
    new_pointer = measure_calloc(1, size);
    if (new_pointer && pointer) {
        old_size = LocalSize(pointer);
        if (old_size > size)
            old_size = size;
        for (index = 0; index < old_size; ++index)
            new_pointer[index] = old_pointer[index];
        measure_free(pointer);
    }
    return new_pointer;
}

void *ssh_ce_realloc(void *pointer, unsigned int size)
{
    return session_resize(pointer, size, NULL);
}

void *pm_mbedtls_no_calloc(unsigned int count, unsigned int size)
{
    (void)count;
    (void)size;
    return NULL;
}

void pm_mbedtls_no_free(void *pointer)
{
    (void)pointer;
}

static void log_line(const char *message)
{
    DWORD written;
    const char *end = message;

    while (*end)
        ++end;
    WriteFile(log_file, message, end - message, &written, NULL);
    WriteFile(log_file, "\r\n", 2, &written, NULL);
}

void ssh_ce_error_trace(int code, const char *error)
{
    char text[192];
    if (error && code != -37) {
        snprintf(text, sizeof text, "SSH error %d: %s", code, error);
        log_line(text);
    }
}

static int dial_frond(HINSTANCE instance)
{
    static RASENTRY entry;
    static RASDIALPARAMS options;
    static RASCONNSTATUS status;
    static WNDCLASSW window_class;
    WCHAR name[] = L"pWhelk probe";
    WCHAR device[] = L"Hayes Compatible on COM1:";
    WCHAR modem[] = L"modem";
    DWORD start, error;
    char detail[96];
    unsigned int index;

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
    error = RasSetEntryProperties(NULL, name, (LPBYTE)&entry, sizeof entry, NULL, 0);
    if (error)
        goto dial_error;

    window_class.hInstance = instance;
    window_class.lpfnWndProc = DefWindowProcW;
    window_class.lpszClassName = L"pWhelkProbe";
    RegisterClassW(&window_class);
    dial_window = CreateWindowExW(0, window_class.lpszClassName, L"", 0, 0, 0, 0, 0,
        NULL, NULL, instance, NULL);
    if (!dial_window) {
        log_line("Could not create the RAS message window.");
        return 0;
    }
    options.dwSize = sizeof options;
    for (index = 0; index < sizeof name / sizeof name[0]; ++index)
        options.szEntryName[index] = name[index];
    error = RasDial(NULL, NULL, &options, 0xffffffffUL, dial_window, &dial_connection);
    if (error)
        goto dial_error;

    start = GetTickCount();
    while (GetTickCount() - start < 30000) {
        MSG message;
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE))
            DispatchMessageW(&message);
        status.dwSize = sizeof status;
        error = RasGetConnectStatus(dial_connection, &status);
        if (error)
            goto dial_error;
        if (status.dwError) {
            error = status.dwError;
            goto dial_error;
        }
        if (status.rasconnstate == RASCS_Connected) {
            log_line("Frond modem connected.");
            return 1;
        }
        Sleep(25);
    }
    log_line("Frond modem timed out.");
    return 0;

dial_error:
    snprintf(detail, sizeof detail, "Frond modem error %lu.", error);
    log_line(detail);
    return 0;
}

static int probe(HINSTANCE instance)
{
    unsigned char config[104];
    unsigned char expected[32];
    unsigned int index;
    DWORD length, start, elapsed;
    HANDLE input;
    struct sockaddr_in address;
    SOCKET connection;
    LIBSSH2_SESSION *session;
    const char *fingerprint;
    char *error;
    char detail[112];
    int result = 1;
    int use_frond_modem;

    input = CreateFileW(setup_path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (input == INVALID_HANDLE_VALUE) {
        log_line("Missing one-use probe configuration.");
        return 1;
    }
    if (!ReadFile(input, config, sizeof config, &length, NULL) || length != sizeof config - 1) {
        CloseHandle(input);
        erase(config, sizeof config);
        log_line("Invalid probe configuration length.");
        return 1;
    }
    CloseHandle(input);
    if (!DeleteFileW(setup_path)) {
        erase(config, sizeof config);
        log_line("Could not consume the one-use probe configuration.");
        return 1;
    }

    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl((unsigned long)config[0] << 24 | (unsigned long)config[1] << 16 |
        (unsigned long)config[2] << 8 | (unsigned long)config[3]);
    address.sin_port = htons((unsigned short)(config[4] << 8 | config[5]));
    for (index = 0; index < sizeof address.sin_zero; ++index)
        address.sin_zero[index] = 0;
    for (index = 0; index < sizeof expected; ++index)
        expected[index] = config[index + 6];
    for (index = 0; index < sizeof seed; ++index)
        seed[index] = config[index + 38];
    use_frond_modem = config[102] == 1;
    erase(config, sizeof config);

    if (mbedtls_platform_set_calloc_free(measure_calloc, measure_free) || libssh2_init(0) || !ssh_ce_seeded) {
        erase(seed, sizeof seed);
        log_line("Could not seed the SSH library.");
        return 1;
    }
    erase(seed, sizeof seed);
    if (use_frond_modem && !dial_frond(instance))
        goto exit_ssh;
    connection = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (connection == INVALID_SOCKET) {
        log_line("Could not open the probe socket.");
        goto exit_ssh;
    }
    log_line("Connecting.");
    if (connect(connection, (struct sockaddr *)&address, sizeof address) != 0) {
        snprintf(detail, sizeof detail, "TCP connection failed (%lu).", GetLastError());
        log_line(detail);
        goto close_socket;
    }

    session = libssh2_session_init_ex(session_allocate, session_release, session_resize, NULL);
    if (!session) {
        log_line("Could not allocate the SSH session.");
        goto close_socket;
    }
    libssh2_session_set_timeout(session, 45000);
    if (libssh2_session_method_pref(session, METHOD_KEX, "ecdh-sha2-nistp256") ||
        libssh2_session_method_pref(session, METHOD_HOSTKEY, "ecdsa-sha2-nistp256,rsa-sha2-256") ||
        libssh2_session_method_pref(session, METHOD_CRYPT_CS, "chacha20-poly1305@openssh.com") ||
        libssh2_session_method_pref(session, METHOD_CRYPT_SC, "chacha20-poly1305@openssh.com") ||
        libssh2_session_method_pref(session, METHOD_MAC_CS, "hmac-sha2-256") ||
        libssh2_session_method_pref(session, METHOD_MAC_SC, "hmac-sha2-256")) {
        log_line("Could not select probe algorithms.");
        goto free_session;
    }
    start = GetTickCount();
    result = libssh2_session_handshake(session, connection);
    elapsed = GetTickCount() - start;
    snprintf(detail, sizeof detail, "SSH handshake returned %d in %lu ms.", result, elapsed);
    log_line(detail);
    snprintf(detail, sizeof detail, "Peak SSH library and crypto heap: %lu bytes.", heap_peak);
    log_line(detail);
    if (result) {
        libssh2_session_last_error(session, &error, NULL, 0);
        if (error)
            log_line(error);
        goto free_session;
    }
    for (index = METHOD_KEX; index <= METHOD_MAC_SC; ++index) {
        const char *method = libssh2_session_methods(session, index);
        if (method)
            log_line(method);
    }
    fingerprint = libssh2_hostkey_hash(session, HASH_SHA256);
    if (fingerprint) {
        for (index = 0; index < sizeof expected; ++index) {
            if ((unsigned char)fingerprint[index] != expected[index])
                break;
        }
        if (index == sizeof expected) {
            log_line("Host key matched.");
            result = 0;
            goto free_session;
        }
    }
    log_line("Host key did not match.");
    result = 1;

free_session:
    libssh2_session_free(session);
close_socket:
    closesocket(connection);
exit_ssh:
    libssh2_exit();
    return result;
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPWSTR arguments, int show)
{
    int result;
    (void)previous;
    (void)arguments;
    (void)show;
    clock_start = GetTickCount();
    log_file = CreateFileW(log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    if (log_file == INVALID_HANDLE_VALUE)
        return 1;
    result = probe(instance);
    if (dial_connection)
        RasHangUp(dial_connection);
    CloseHandle(log_file);
    MessageBoxW(NULL, result ? L"See sshprobe.txt for the result." : L"Host key matched.",
        L"pWhelk SSH probe", MB_OK);
    return result;
}
