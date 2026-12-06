/* Fire Loom sys/types.h - system types */
#ifndef _SYS_TYPES_H
#define _SYS_TYPES_H

typedef unsigned char u_char;
typedef unsigned short u_short;
typedef unsigned int u_int;
typedef unsigned long u_long;
typedef unsigned short ushort;
typedef unsigned int uint;
typedef unsigned long ulong;

typedef unsigned long dev_t;
typedef unsigned long ino_t;
typedef unsigned int mode_t;
typedef unsigned int nlink_t;
typedef unsigned int uid_t;
typedef unsigned int gid_t;
typedef long off_t;
typedef long blksize_t;
typedef long blkcnt_t;
typedef long clock_t;
typedef unsigned long time_t;
typedef unsigned long useconds_t;
typedef long suseconds_t;

typedef int pid_t;
typedef unsigned int id_t;
typedef int key_t;

typedef unsigned short sa_family_t;
typedef unsigned int socklen_t;

typedef unsigned int in_port_t;
typedef unsigned int in_addr_t;

typedef unsigned int nfds_t;
typedef long fd_mask;

typedef long fsblkcnt_t;
typedef long fsfilcnt_t;
typedef unsigned int clockid_t;

typedef long ssize_t;

#define UID_MAX 65536
#define GID_MAX 65536
#define LINK_MAX 32000
#define NAME_MAX 255
#define PATH_MAX 4096
#define PIPE_BUF 4096

#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_GETLK 5
#define F_SETLK 6
#define F_SETLKW 7

#endif