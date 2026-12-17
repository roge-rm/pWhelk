#ifndef PWHELK_FILES_H
#define PWHELK_FILES_H

#include "client.h"


typedef struct Files Files;
struct _LIBSSH2_SESSION;

Files *files_start(Files *files, int operation, LPCWSTR local, const char *remote, HWND list);
void files_cancel(Files *files);
void files_destroy(Files *files);
int files_pump(Files *files, struct _LIBSSH2_SESSION *session);
BOOL files_busy(Files *files);
LPCWSTR files_status(Files *files);
void files_window(HWND parent, HINSTANCE instance, SshClient **client);

#endif
