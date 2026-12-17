#ifndef PWHELK_SH3_SOCKET_ABI_H
#define PWHELK_SH3_SOCKET_ABI_H
#define WSAEWOULDBLOCK 10035
#define WSAENOTSOCK 10038
#define WSAEINTR 10004
#define INVALID_SOCKET ((SOCKET)~0U)
#define FIONBIO 0x8004667eUL
#define SOL_SOCKET 0xffff
#define SO_ERROR 0x1007
#define FD_SETSIZE 64

typedef unsigned int SOCKET;
typedef struct fd_set {
    unsigned int fd_count;
    SOCKET fd_array[FD_SETSIZE];
} fd_set;
struct timeval {
    long tv_sec;
    long tv_usec;
};
#define FD_ZERO(set) ((set)->fd_count = 0)
#define FD_SET(fd, set) do { if ((set)->fd_count < FD_SETSIZE) (set)->fd_array[(set)->fd_count++] = fd; } while (0)
#define FD_ISSET(fd, set) __WSAFDIsSet(fd, set)
int __WSAFDIsSet(SOCKET sock, fd_set *set);
int select(int nfds, fd_set *reads, fd_set *writes, fd_set *errors, const struct timeval *timeout);
int ioctlsocket(SOCKET sock, long command, unsigned long *value);
int getsockopt(SOCKET sock, int level, int option, char *value, int *size);
int recv(SOCKET sock, void *data, int count, int flags);
int send(SOCKET sock, const void *data, int count, int flags);
int closesocket(SOCKET sock);
unsigned long GetLastError(void);
#define WSAGetLastError() GetLastError()
int gettimeofday(struct timeval *time, void *zone);
#endif
