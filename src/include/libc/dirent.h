/* Fire Loom dirent.h - directory entries */
#ifndef _DIRENT_H
#define _DIRENT_H

#include <sys/types.h>

#define MAXNAMLEN 255

#define DT_UNKNOWN 0
#define DT_REG    1
#define DT_DIR    4

struct dirent {
    ino_t d_ino;
    off_t d_off;
    unsigned short d_reclen;
    unsigned char d_type;
    char d_name[MAXNAMLEN + 1];
};

#define DIR_ENTRIES_MAX 128

typedef struct {
    int dd_fd;
    int dd_seek;
    int dd_rewind;
    char *dd_buf;
    int dd_len;
    int dd_loc;
    unsigned int cluster;
    unsigned int idx;
    unsigned int count;
    unsigned int path_len;
    char path[256];
    struct dirent entries[DIR_ENTRIES_MAX];
} DIR;

DIR *opendir(const char *name);
struct dirent *readdir(DIR *dirp);
int closedir(DIR *dirp);
void rewinddir(DIR *dirp);
void seekdir(DIR *dirp, long loc);
long telldir(DIR *dirp);

#endif