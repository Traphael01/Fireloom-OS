#pragma once
// Fire Loom sys/socket.h — stub per CPython socket module

#include "../unistd.h"

typedef unsigned int  socklen_t;
typedef unsigned short sa_family_t;

#define AF_UNSPEC   0
#define AF_UNIX     1
#define AF_INET     2
#define AF_INET6    10

#define SOCK_STREAM  1
#define SOCK_DGRAM   2
#define SOCK_RAW     3

#define SOL_SOCKET   1
#define SO_REUSEADDR 2
#define SO_KEEPALIVE 9
#define SO_ERROR     4
#define SO_TYPE      3
#define TCP_NODELAY  1
#define IPPROTO_TCP  6
#define IPPROTO_UDP  17

struct sockaddr { sa_family_t sa_family; char sa_data[14]; };
struct sockaddr_in {
    sa_family_t    sin_family;
    unsigned short sin_port;
    struct { unsigned int s_addr; } sin_addr;
    char           sin_zero[8];
};

#define INADDR_ANY       0x00000000U
#define INADDR_LOOPBACK  0x7F000001U
#define INADDR_BROADCAST 0xFFFFFFFFU

int     socket(int domain, int type, int protocol);
int     connect(int sockfd, const void *addr, socklen_t addrlen);
int     bind(int sockfd, const void *addr, socklen_t addrlen);
int     listen(int sockfd, int backlog);
int     accept(int sockfd, void *addr, socklen_t *addrlen);
ssize_t send(int sockfd, const void *buf, size_t len, int flags);
ssize_t recv(int sockfd, void *buf, size_t len, int flags);
int     setsockopt(int sockfd, int level, int optname, const void *optval, socklen_t optlen);
int     getsockopt(int sockfd, int level, int optname, void *optval, socklen_t *optlen);
int     getsockname(int sockfd, void *addr, socklen_t *addrlen);
int     getpeername(int sockfd, void *addr, socklen_t *addrlen);
int     shutdown(int sockfd, int how);

static inline unsigned short htons(unsigned short x) { return (unsigned short)((x>>8)|(x<<8)); }
static inline unsigned short ntohs(unsigned short x) { return (unsigned short)((x>>8)|(x<<8)); }
static inline unsigned int   htonl(unsigned int x)   { return ((x>>24)&0xFF)|((x>>8)&0xFF00)|((x&0xFF00)<<8)|((x&0xFF)<<24); }
static inline unsigned int   ntohl(unsigned int x)   { return htonl(x); }

#define MSG_PEEK    2
#define MSG_WAITALL 256
#define SHUT_RD     0
#define SHUT_WR     1
#define SHUT_RDWR   2
