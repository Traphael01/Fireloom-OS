/* Fire Loom sys/stat.h - File status */
#ifndef _SYS_STAT_H
#define _SYS_STAT_H

#include <sys/types.h>

struct stat {
    dev_t st_dev;
    ino_t st_ino;
    nlink_t st_nlink;
    mode_t st_mode;
    uid_t st_uid;
    gid_t st_gid;
    int __st_pad0;
    dev_t st_rdev;
    off_t st_size;
    blksize_t st_blksize;
    blkcnt_t st_blocks;
    time_t st_atime;
    time_t st_mtime;
    time_t st_ctime;
    long __st_padding[3];
};

#define S_IFMT     0170000
#define S_IFDIR    0040000
#define S_IFCHR    0020000
#define S_IFBLK    0060000
#define S_IFREG    0100000
#define S_IFIFO    0010000
#define S_IFLNK    0120000
#define S_IFSOCK   0140000

#define S_ISDIR(m)  (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m)  (((m) & S_IFMT) == S_IFCHR)
#define S_ISBLK(m)  (((m) & S_IFMT) == S_IFBLK)
#define S_ISREG(m)  (((m) & S_IFMT) == S_IFREG)
#define S_ISFIFO(m) (((m) & S_IFMT) == S_IFIFO)
#define S_ISLNK(m)  (((m) & S_IFMT) == S_IFLNK)
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)

#define S_ISUID    04000
#define S_ISGID    02000
#define S_ISVTX    01000
#define S_IRWXU    00700
#define S_IRUSR    00400
#define S_IWUSR    00200
#define S_IXUSR    00100
#define S_IRWXG    00070
#define S_IRGRP    00040
#define S_IWGRP    00020
#define S_IXGRP    00010
#define S_IRWXO    00007
#define S_IROTH    00004
#define S_IWOTH    00002
#define S_IXOTH    00001

int stat(const char *path, struct stat *buf);
int fstat(int fd, struct stat *buf);
int lstat(const char *path, struct stat *buf);
int chmod(const char *path, mode_t mode);
int fchmod(int fd, mode_t mode);
int mkdir(const char *path, mode_t mode);
int mkfifo(const char *path, mode_t mode);
int mknod(const char *path, mode_t mode, dev_t dev);

struct statx {
    unsigned int stx_mask;
    unsigned int stx_blksize;
    unsigned long long stx_attributes;
    unsigned int stx_nlink;
    unsigned int stx_uid;
    unsigned int stx_gid;
    unsigned int stx_mode;
    unsigned long long stx_ino;
    unsigned long long stx_size;
    unsigned long long stx_blocks;
    unsigned long long stx_dev_major;
    unsigned long long stx_dev_minor;
    unsigned long long stx_rdev_major;
    unsigned long long stx_rdev_minor;
    unsigned long long stx_mnt_id;
    unsigned long long stx_atime_sec;
    unsigned long long stx_atime_nsec;
    unsigned long long stx_btime_sec;
    unsigned long long stx_btime_nsec;
    unsigned long long stx_ctime_sec;
    unsigned long long stx_ctime_nsec;
    unsigned long long stx_mtime_sec;
    unsigned long long stx_mtime_nsec;
    unsigned long long stx_chversion;
};

int statx(int dirfd, const char *pathname, int flags, unsigned int mask, struct statx *buf);

#endif