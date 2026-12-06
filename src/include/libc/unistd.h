/* Fire Loom unistd.h - POSIX interface */
#ifndef _UNISTD_H
#define _UNISTD_H

#include <sys/types.h>
#include <stddef.h>

#define STDIN_FILENO   0
#define STDOUT_FILENO  1
#define STDERR_FILENO  2

#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

int     open(const char *path, int flags, ...);
int     close(int fd);
ssize_t read(int fd, void *buf, size_t count);
ssize_t write(int fd, const void *buf, size_t count);
off_t   lseek(int fd, off_t offset, int whence);
int     dup(int fd);
int     dup2(int oldfd, int newfd);
int     pipe(int pipefd[2]);
int     isatty(int fd);
int     unlink(const char *path);
int     rmdir(const char *path);
int     mkdir(const char *path, mode_t mode);
int     access(const char *path, int mode);
int     truncate(const char *path, off_t length);
int     ftruncate(int fd, off_t length);
int     fsync(int fd);
int     fdatasync(int fd);
ssize_t readlink(const char *path, char *buf, size_t bufsiz);

pid_t   getpid(void);
pid_t   getppid(void);
uid_t   getuid(void);
uid_t   geteuid(void);
gid_t   getgid(void);
gid_t   getegid(void);
char   *getcwd(char *buf, size_t size);
int     chdir(const char *path);
int     gethostname(char *name, size_t len);

int      getpagesize(void);
long     sysconf(int name);
unsigned sleep(unsigned seconds);
int      usleep(unsigned usec);

#define _SC_PAGESIZE 30
#define _SC_PAGE_SIZE 30

#endif