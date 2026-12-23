#ifndef PWHELK_SSH_CLIENT_H
#define PWHELK_SSH_CLIENT_H
#include <windows.h>
#include <winsock.h>

typedef struct SshClient SshClient;
enum { FORWARD_LOCAL, FORWARD_REMOTE, FORWARD_SOCKS };
enum { SSH_FILES_BROWSE, SSH_FILES_DOWNLOAD, SSH_FILES_UPLOAD };

SshClient *ssh_start(HWND window, SOCKET socket, LPCWSTR host, unsigned short port,
                     LPCWSTR user, LPCWSTR *error);
SshClient *ssh_start_gateway(HWND window, SOCKET socket, LPCWSTR host, unsigned short port,
                             LPCWSTR user, LPCWSTR *status);
int ssh_gateway_open(SshClient *gateway, LPCWSTR target, unsigned int port, LPCWSTR *status);
int ssh_gateway_pump(SshClient *gateway);
SshClient *ssh_start_via(SshClient *gateway, LPCWSTR host, unsigned short port,
                         LPCWSTR user, LPCWSTR *status);
void ssh_stop(SshClient *client);
void ssh_shutdown(void);
void ssh_set_instance(HINSTANCE instance);
LPCWSTR ssh_seed_failure(void);
int ssh_advance(SshClient *client, int columns, int rows, LPCWSTR *status);
int ssh_pump(SshClient *client, unsigned char *input, int capacity,
             const unsigned char *output, int queued, int columns, int rows,
             int *written, LPCWSTR *error);

BOOL ssh_start_forward(SshClient *client, int mode, unsigned short listen_port,
                       LPCWSTR host, unsigned short port);
void ssh_stop_forward(SshClient *client);
LPCWSTR ssh_forward_status(SshClient *client);

BOOL ssh_files_start(SshClient *client, int operation, LPCWSTR local, LPCWSTR remote, HWND list);
void ssh_files_cancel(SshClient *client);
BOOL ssh_files_busy(SshClient *client);
BOOL ssh_files_opened(SshClient *client);
LPCWSTR ssh_files_status(SshClient *client);

#endif
