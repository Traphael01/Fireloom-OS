/* Fire Loom sys/select.h - POSIX select() */
#ifndef _SYS_SELECT_H
#define _SYS_SELECT_H

#include <sys/types.h>
#include <sys/time.h>

#define FD_SETSIZE 1024
#define NFDBITS (8 * sizeof(unsigned long))

typedef struct {
    unsigned long fds_bits[FD_SETSIZE / NFDBITS];
} fd_set;

#define FD_ZERO(set) do { int i; for(i=0;i<(FD_SETSIZE/NFDBITS);i++) ((fd_set*)(set))->fds_bits[i]=0; } while(0)
#define FD_SET(fd, set) do { ((fd_set*)(set))->fds_bits[(fd)/NFDBITS] |= (1UL << ((fd) % NFDBITS)); } while(0)
#define FD_CLR(fd, set) do { ((fd_set*)(set))->fds_bits[(fd)/NFDBITS] &= ~(1UL << ((fd) % NFDBITS)); } while(0)
#define FD_ISSET(fd, set) ((((fd_set*)(set))->fds_bits[(fd)/NFDBITS] & (1UL << ((fd) % NFDBITS))) != 0)

int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds, struct timeval *timeout);

#endif