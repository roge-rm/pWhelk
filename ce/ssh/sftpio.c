#include <windows.h>
#include <winsock.h>
#include "ssh-api.h"
#include "files.h"
#include "dialog.h"

#define REMOTE_PATH 768
#define TRANSFER_BUFFER 4096
#define FILE_LIST_LIMIT 128
#define FILE_TIMEOUT 60000UL
#define SFTP_READ 1
#define SFTP_CREATE_EXCLUSIVE (2 | 8 | 32)

enum { FILE_INIT, FILE_OPEN, FILE_TRANSFER, FILE_CLOSE, FILE_UNLINK, FILE_FINISH, FILE_IDLE };

struct Files {
	LIBSSH2_SFTP *sftp;
	LIBSSH2_SFTP_HANDLE *handle;
	HANDLE local;
	HWND list;
	LPCWSTR status;
	int operation, stage, offset, length, listed, remote_size;
	DWORD activity;
	BOOL cancel, failed, opened, remove_local, remove_remote;
	WCHAR local_path[MAX_PATH];
	char remote_path[REMOTE_PATH];
	unsigned char buffer[TRANSFER_BUFFER];
};

static void close_local(Files *files)
{
	if (files->local != INVALID_HANDLE_VALUE) {
		CloseHandle(files->local);
		files->local = INVALID_HANDLE_VALUE;
	}
	if (files->remove_local) {
		files->remove_local = FALSE;
		DeleteFileW(files->local_path);
	}
}

Files *files_start(Files *files, int operation, LPCWSTR local, const char *remote, HWND list)
{
	int i, path_length = 0;

	while (remote[path_length] && path_length < REMOTE_PATH)
		++path_length;
	if (!path_length || path_length >= REMOTE_PATH || files_busy(files))
		return NULL;
	if (!files) {
		files = (Files *)LocalAlloc(LPTR, sizeof *files);
		if (!files)
			return NULL;
	}
	files->operation = operation;
	files->stage = files->sftp ? FILE_OPEN : FILE_INIT;
	files->list = list;
	files->status = L"Opening file channel";
	files->activity = network_ticks();
	files->cancel = files->failed = files->opened = files->remove_local = files->remove_remote = FALSE;
	files->listed = files->offset = files->length = 0;
	files->local = INVALID_HANDLE_VALUE;
	files->remote_size = path_length;
	for (i = 0; i <= path_length; ++i)
		files->remote_path[i] = remote[i];
	for (i = 0; i + 1 < MAX_PATH && local && local[i]; ++i)
		files->local_path[i] = local[i];
	files->local_path[i] = 0;
	if (operation == SSH_FILES_DOWNLOAD)
		files->local = CreateFileW(local, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
	else if (operation == SSH_FILES_UPLOAD)
		files->local = CreateFileW(local, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if (operation != SSH_FILES_BROWSE && files->local == INVALID_HANDLE_VALUE) {
		files->stage = FILE_IDLE;
		files->status = operation == SSH_FILES_DOWNLOAD ? L"Could not create a new local file" : L"Could not open local file";
	} else if (operation == SSH_FILES_DOWNLOAD)
		files->remove_local = TRUE;
	return files;
}

void files_cancel(Files *files)
{
	if (files) {
		files->cancel = TRUE;
		files->list = NULL;
	}
}

void files_destroy(Files *files)
{
	if (files) {
		if (files->handle)
			libssh2_sftp_close_handle(files->handle);
		if (files->sftp)
			libssh2_sftp_shutdown(files->sftp);
		close_local(files);
		LocalFree(files);
	}
}

BOOL files_busy(Files *files)
{
	return files && files->stage != FILE_IDLE;
}

LPCWSTR files_status(Files *files)
{
	return files ? files->status : L"Ready";
}

static void failed(Files *files, LPCWSTR status)
{
	files->failed = TRUE;
	files->status = status;
	files->stage = files->handle ? FILE_CLOSE : FILE_FINISH;
}

BOOL files_wait(Files *files)
{
	if (files->stage != FILE_INIT)
		return FALSE;
	files->activity = network_ticks();
	if (files->cancel)
		failed(files, L"File operation cancelled");
	else
		files->status = L"Waiting for a forward to connect";
	return TRUE;
}

BOOL files_opened(Files *files)
{
	return files && files->opened;
}

static int decode_name(const unsigned char *bytes, int length, WCHAR *name)
{
	unsigned long value, minimum;
	int read = 0, written = 0, left;
	unsigned byte;

	while (read < length) {
		byte = bytes[read++];
		if (byte < 128) {
			name[written++] = (WCHAR)byte;
			continue;
		}
		if (byte >= 194 && byte <= 223) {
			value = byte & 31;
			minimum = 128;
			left = 1;
		} else if (byte >= 224 && byte <= 239) {
			value = byte & 15;
			minimum = 2048;
			left = 2;
		} else if (byte >= 240 && byte <= 244) {
			value = byte & 7;
			minimum = 65536;
			left = 3;
		} else
			return 0;
		if (length - read < left)
			return 0;
		for (; left; --left) {
			byte = bytes[read++];
			if ((byte & 192) != 128)
				return 0;
			value = (value << 6) | (byte & 63);
		}
		if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
			return 0;
		if (value >= 0x10000) {
			value -= 0x10000;
			name[written++] = (WCHAR)(0xd800 + (value >> 10));
			value = 0xdc00 + (value & 1023);
		}
		name[written++] = (WCHAR)value;
	}
	return written;
}

static void browse(Files *files, int length)
{
	WCHAR name[258];
	int index, count;
	const unsigned char *bytes = files->buffer;

	for (index = 0; index < length; ++index)
		if (bytes[index] < 32 || bytes[index] == '/' || bytes[index] == '\\' || bytes[index] == 127)
			return;
	if (!files->list || (length == 1 && bytes[0] == '.') ||
	    (length == 2 && bytes[0] == '.' && bytes[1] == '.'))
		return;
	count = decode_name(bytes, length, name);
	if (count > 0) {
		name[count] = 0;
		if (SendMessageW(files->list, LB_ADDSTRING, 0, (LPARAM)name) >= 0)
			++files->listed;
	}
}

int files_pump(Files *files, LIBSSH2_SESSION *session)
{
	int result;
	DWORD bytes;

	if (files->stage != FILE_IDLE && network_ticks() - files->activity > FILE_TIMEOUT)
		return -1;
	switch (files->stage) {
	case FILE_INIT:
		files->status = L"Opening file channel";
		files->sftp = libssh2_sftp_init(session);
		if (!files->sftp) {
			if (libssh2_session_last_errno(session) != SSH_AGAIN)
				failed(files, L"Server did not open SFTP");
			return 0;
		}
		files->activity = network_ticks();
		files->stage = FILE_OPEN;
		break;
	case FILE_OPEN:
		files->handle = libssh2_sftp_open_ex(files->sftp, files->remote_path,
			files->remote_size, files->operation == SSH_FILES_UPLOAD ? SFTP_CREATE_EXCLUSIVE : SFTP_READ,
			0600, files->operation == SSH_FILES_BROWSE);
		if (!files->handle) {
			if (libssh2_session_last_errno(session) != SSH_AGAIN)
				failed(files, L"Could not open remote path");
			return 0;
		}
		files->activity = network_ticks();
		files->remove_remote = files->operation == SSH_FILES_UPLOAD;
		files->status = files->operation == SSH_FILES_BROWSE ? L"Reading folder" : L"Transferring file";
		files->stage = FILE_TRANSFER;
		break;
	case FILE_TRANSFER:
		if (files->operation == SSH_FILES_BROWSE) {
			result = libssh2_sftp_readdir_ex(files->handle, (char *)files->buffer, 256, NULL, 0, NULL);
			/* The old listing stays until the new folder can be read. */
			if (result >= 0 && !files->opened) {
				files->opened = TRUE;
				if (files->list)
					SendMessageW(files->list, LB_RESETCONTENT, 0, 0);
			}
			if (result > 0) {
				browse(files, result);
				if (files->listed == FILE_LIST_LIMIT) {
					files->status = L"Showing first 128 entries";
					files->stage = FILE_CLOSE;
				}
			}
		} else if (files->operation == SSH_FILES_DOWNLOAD) {
			result = libssh2_sftp_read(files->handle, (char *)files->buffer, sizeof files->buffer);
			if (result > 0 && !files->cancel &&
			    (!WriteFile(files->local, files->buffer, result, &bytes, NULL) || bytes != (DWORD)result)) {
				failed(files, L"Could not write the local file");
				return 0;
			}
		} else {
			if (files->length == files->offset) {
				if (files->cancel) {
					failed(files, L"File operation cancelled");
					return 0;
				}
				if (!ReadFile(files->local, files->buffer, sizeof files->buffer, &bytes, NULL)) {
					failed(files, L"Could not read local file");
					return 0;
				}
				files->offset = 0;
				files->length = bytes;
			}
			result = files->length ? libssh2_sftp_write(files->handle,
				(const char *)files->buffer + files->offset, files->length - files->offset) : 0;
			if (result > 0)
				files->offset += result;
			else if (!result && files->length && !files->cancel)
				result = SSH_AGAIN;
		}
		if (result != SSH_AGAIN) {
			files->activity = network_ticks();
			if (files->cancel)
				failed(files, L"File operation cancelled");
			else if (result < 0)
				failed(files, L"SFTP transfer failed");
			else if (!result)
				files->stage = FILE_CLOSE;
		}
		break;
	case FILE_CLOSE:
		result = libssh2_sftp_close_handle(files->handle);
		if (result == SSH_AGAIN)
			return 0;
		files->activity = network_ticks();
		files->handle = NULL;
		if (result < 0) {
			files->failed = TRUE;
			files->status = L"SFTP close failed";
		}
		files->stage = files->failed && files->remove_remote ? FILE_UNLINK : FILE_FINISH;
		break;
	case FILE_UNLINK:
		result = libssh2_sftp_unlink_ex(files->sftp, files->remote_path, files->remote_size);
		if (result == SSH_AGAIN)
			return 0;
		if (result < 0)
			files->status = L"Could not remove the partial remote file";
		files->stage = FILE_FINISH;
		break;
	case FILE_FINISH:
		if (!files->failed && files->operation == SSH_FILES_DOWNLOAD &&
		    !FlushFileBuffers(files->local)) {
			files->failed = TRUE;
			files->status = L"Could not flush local file";
		}
		if (!files->failed) {
			files->remove_local = FALSE;
			if (files->operation != SSH_FILES_BROWSE || files->listed < FILE_LIST_LIMIT)
				files->status = files->operation == SSH_FILES_BROWSE ? L"Folder listed" : L"Transfer complete";
		}
		close_local(files);
		files->stage = FILE_IDLE;
		break;
	}
	return 0;
}
