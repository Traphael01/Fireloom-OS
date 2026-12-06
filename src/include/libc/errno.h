#pragma once
// Fire Loom errno

extern int errno;

#define EPERM        1
#define ENOENT       2
#define ESRCH        3
#define EINTR        4
#define EIO          5
#define EBADF        9
#define ENOMEM      12
#define EACCES      13
#define EFAULT      14
#define EBUSY       16
#define EEXIST      17
#define ENODEV      19
#define ENOTDIR     20
#define EISDIR      21
#define EINVAL      22
#define ENFILE      23
#define EMFILE      24
#define EFBIG       27
#define ENOSPC      28
#define ESPIPE      29
#define EROFS       30
#define ERANGE      34
#define ENOSYS      38
#define ENOTEMPTY   39
#define EOVERFLOW   75
#define ENOEXEC     8
#define ECHILD      10
#define EAGAIN      11
#define ENOTBLK     15
#define EXDEV       18
#define ENOTTY      25
#define ENAMETOOLONG 36
#define EDEADLK     35
#define ENOLCK      37
#define ELOOP       40
#define EWOULDBLOCK EAGAIN
