/* Non-Windows port: stand-in for <winsock.h> on top of BSD sockets.
** Winsock is close to BSD sockets; this maps the Windows-only names. */
#pragma once
#include <windows.h>

#include <arpa/inet.h>
#include <errno.h>
#include <string.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

typedef int SOCKET;
typedef struct sockaddr SOCKADDR, *LPSOCKADDR;
typedef struct sockaddr_in SOCKADDR_IN, *LPSOCKADDR_IN;
typedef struct in_addr IN_ADDR, *LPIN_ADDR;
typedef struct hostent HOSTENT, *LPHOSTENT;
typedef struct linger LINGER;
typedef struct timeval TIMEVAL;

#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
/* Functions rather than macros: the engine calls them as ::closesocket(...). */
static inline int closesocket(SOCKET s) { return close(s); }
/* Winsock's u_long is 32 bits and the engine passes 32-bit (or zero-initialized u_long) values:
** only the first 4 bytes are read and written. FIONREAD/FIONBIO take an int here. */
static inline int ioctlsocket(SOCKET s, long cmd, void *arg) {
  int v;
  memcpy(&v, arg, sizeof(v));
  int r = ioctl(s, (unsigned long)cmd, &v);
  memcpy(arg, &v, sizeof(v));
  return r;
}
static inline int WSAGetLastError(void) { return errno; }
static inline void WSASetLastError(int e) { errno = e; }

#define WSAEWOULDBLOCK EWOULDBLOCK
#define WSAEINPROGRESS EINPROGRESS
#define WSAEALREADY EALREADY
#define WSAENOTSOCK ENOTSOCK
#define WSAEMSGSIZE EMSGSIZE
#define WSAEADDRINUSE EADDRINUSE
#define WSAEADDRNOTAVAIL EADDRNOTAVAIL
#define WSAENETDOWN ENETDOWN
#define WSAENETUNREACH ENETUNREACH
#define WSAENETRESET ENETRESET
#define WSAECONNABORTED ECONNABORTED
#define WSAECONNRESET ECONNRESET
#define WSAENOBUFS ENOBUFS
#define WSAEISCONN EISCONN
#define WSAENOTCONN ENOTCONN
#define WSAETIMEDOUT ETIMEDOUT
#define WSAECONNREFUSED ECONNREFUSED
#define WSAEHOSTUNREACH EHOSTUNREACH
#define WSAEINTR EINTR
#define WSAEINVAL EINVAL
#define WSAEACCES EACCES
#define WSAEFAULT EFAULT
#define WSAEMFILE EMFILE
#define WSAEAFNOSUPPORT EAFNOSUPPORT
#define WSAEOPNOTSUPP EOPNOTSUPP
#define WSAESHUTDOWN ESHUTDOWN
#define WSAEBADF EBADF
#define WSAEDESTADDRREQ EDESTADDRREQ
#define WSAEPROTOTYPE EPROTOTYPE
#define WSAENOPROTOOPT ENOPROTOOPT
#define WSAEPROTONOSUPPORT EPROTONOSUPPORT
#define WSAESOCKTNOSUPPORT ESOCKTNOSUPPORT
#define WSAEPFNOSUPPORT EPFNOSUPPORT
#define WSAETOOMANYREFS ETOOMANYREFS
#define WSAELOOP ELOOP
#define WSAENAMETOOLONG ENAMETOOLONG
#define WSAEHOSTDOWN EHOSTDOWN
#define WSAENOTEMPTY ENOTEMPTY
#define WSAEPROCLIM EPROCLIM
#define WSAEUSERS EUSERS
#define WSAEDQUOT EDQUOT
#define WSAESTALE ESTALE
#define WSAEREMOTE EREMOTE
#define WSAEDISCON 10101
#define WSAHOST_NOT_FOUND 11001
#define WSANO_DATA 11004
#define WSANOTINITIALISED 10093
#define WSASYSNOTREADY 10091
#define WSAVERNOTSUPPORTED 10092

#ifndef SD_RECEIVE
#define SD_RECEIVE SHUT_RD
#define SD_SEND SHUT_WR
#define SD_BOTH SHUT_RDWR
#endif


/* WSAStartup/WSACleanup are no-ops outside Windows. */
#define WSADESCRIPTION_LEN 256
#define WSASYS_STATUS_LEN 128
typedef struct WSAData {
  WORD wVersion;
  WORD wHighVersion;
  char szDescription[WSADESCRIPTION_LEN + 1];
  char szSystemStatus[WSASYS_STATUS_LEN + 1];
  unsigned short iMaxSockets;
  unsigned short iMaxUdpDg;
  char *lpVendorInfo;
} WSADATA, *LPWSADATA;

static inline int WSAStartup(WORD version, LPWSADATA data) {
  if (data) {
    memset(data, 0, sizeof(*data));
    data->wVersion = version;
    data->wHighVersion = version;
    data->iMaxSockets = 1024;
    data->iMaxUdpDg = 65507;
  }
  return 0;
}
static inline int WSACleanup(void) { return 0; }
