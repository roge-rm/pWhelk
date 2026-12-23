#ifndef PWHELK_SSH_API_H
#define PWHELK_SSH_API_H

typedef struct _LIBSSH2_SESSION LIBSSH2_SESSION;
typedef struct _LIBSSH2_CHANNEL LIBSSH2_CHANNEL;
typedef struct _LIBSSH2_LISTENER LIBSSH2_LISTENER;
typedef struct _LIBSSH2_SFTP LIBSSH2_SFTP;
typedef struct _LIBSSH2_SFTP_HANDLE LIBSSH2_SFTP_HANDLE;
typedef struct {
	unsigned char *text;
	unsigned int length;
	unsigned char echo;
} SshPrompt;
typedef struct {
	char *text;
	unsigned int length;
} SshResponse;

enum { METHOD_KEX, METHOD_HOSTKEY, METHOD_CRYPT_CS, METHOD_CRYPT_SC,
       METHOD_MAC_CS, METHOD_MAC_SC };
#define HASH_SHA256 3
#define SSH_AGAIN (-37)
#define SSH_DATA_MERGE 2
#define SSH_BLOCK_OUTBOUND 2
#define SSH_CALLBACK_SEND 5
#define SSH_CALLBACK_RECV 6

LIBSSH2_SESSION *libssh2_session_init_ex(void *(*allocate)(unsigned int, void **),
	void (*release)(void *, void **), void *(*resize)(void *, unsigned int, void **), void *context);
typedef void SshCallback(void);
SshCallback *libssh2_session_callback_set2(LIBSSH2_SESSION *session, int type, SshCallback *callback);
void libssh2_session_set_blocking(LIBSSH2_SESSION *session, int blocking);
void libssh2_session_set_read_timeout(LIBSSH2_SESSION *session, long seconds);
int libssh2_session_method_pref(LIBSSH2_SESSION *session, int method, const char *names);
int libssh2_session_handshake(LIBSSH2_SESSION *session, SOCKET socket);
int libssh2_session_block_directions(LIBSSH2_SESSION *session);
int libssh2_session_last_errno(LIBSSH2_SESSION *session);
int libssh2_session_free(LIBSSH2_SESSION *session);
void ssh_ce_drop_pending(LIBSSH2_SESSION *session);
const char *libssh2_hostkey_hash(LIBSSH2_SESSION *session, int type);
char *libssh2_userauth_list(LIBSSH2_SESSION *session, const char *user, unsigned int length);
int libssh2_userauth_authenticated(LIBSSH2_SESSION *session);
int libssh2_userauth_password_ex(LIBSSH2_SESSION *session, const char *user, unsigned int user_length,
	const char *password, unsigned int length, void (*change)(LIBSSH2_SESSION *, char **, int *, void **));
int libssh2_userauth_keyboard_interactive_ex(LIBSSH2_SESSION *session, const char *user,
	unsigned int length, void (*prompt)(const char *, int, const char *, int, int,
	const SshPrompt *, SshResponse *, void **));
int libssh2_userauth_publickey_frommemory(LIBSSH2_SESSION *session, const char *user,
	unsigned int length, const char *public_key, unsigned int public_size,
	const char *private_key, unsigned int private_size, const char *passphrase);
int libssh2_base64_decode(LIBSSH2_SESSION *session, char **out, unsigned int *out_length,
	const char *input, unsigned int input_length);
LIBSSH2_CHANNEL *libssh2_channel_open_ex(LIBSSH2_SESSION *session, const char *type,
	unsigned int type_length, unsigned int window, unsigned int packet, const char *message,
	unsigned int message_length);
int libssh2_channel_request_pty_ex(LIBSSH2_CHANNEL *channel, const char *terminal,
	unsigned int terminal_length, const char *modes, unsigned int mode_length,
	int width, int height, int pixels_x, int pixels_y);
int libssh2_channel_handle_extended_data2(LIBSSH2_CHANNEL *channel, int mode);
int libssh2_channel_process_startup(LIBSSH2_CHANNEL *channel, const char *request,
	unsigned int request_length, const char *message, unsigned int message_length);
int libssh2_channel_request_pty_size_ex(LIBSSH2_CHANNEL *channel, int width, int height,
	int pixels_x, int pixels_y);
int libssh2_channel_read_ex(LIBSSH2_CHANNEL *channel, int stream, char *buffer, unsigned int count);
int libssh2_channel_write_ex(LIBSSH2_CHANNEL *channel, int stream, const char *buffer, unsigned int count);
int libssh2_channel_eof(LIBSSH2_CHANNEL *channel);
int libssh2_channel_free(LIBSSH2_CHANNEL *channel);
int libssh2_channel_send_eof(LIBSSH2_CHANNEL *channel);
LIBSSH2_CHANNEL *libssh2_channel_direct_tcpip_ex(LIBSSH2_SESSION *session,
	const char *host, int port, const char *source, int source_port);
LIBSSH2_LISTENER *libssh2_channel_forward_listen_ex(LIBSSH2_SESSION *session,
	const char *host, int port, int *bound_port, int queue);
LIBSSH2_CHANNEL *libssh2_channel_forward_accept(LIBSSH2_LISTENER *listener);
int libssh2_channel_forward_cancel(LIBSSH2_LISTENER *listener);

LIBSSH2_SFTP *libssh2_sftp_init(LIBSSH2_SESSION *session);
int libssh2_sftp_shutdown(LIBSSH2_SFTP *sftp);
LIBSSH2_SFTP_HANDLE *libssh2_sftp_open_ex(LIBSSH2_SFTP *sftp, const char *name,
	unsigned int length, unsigned long flags, long mode, int type);
int libssh2_sftp_readdir_ex(LIBSSH2_SFTP_HANDLE *handle, char *name, unsigned int max,
	char *longentry, unsigned int longmax, void *attributes);
int libssh2_sftp_read(LIBSSH2_SFTP_HANDLE *handle, char *buffer, unsigned int count);
int libssh2_sftp_write(LIBSSH2_SFTP_HANDLE *handle, const char *buffer, unsigned int count);
int libssh2_sftp_close_handle(LIBSSH2_SFTP_HANDLE *handle);
int libssh2_sftp_unlink_ex(LIBSSH2_SFTP *sftp, const char *name, unsigned int length);

#endif
