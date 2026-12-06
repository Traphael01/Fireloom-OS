#pragma once
// Fire Loom stdio.h — per CPython vanilla
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

// ─── FILE ─────────────────────────────────────────────────────────────────────
#define FILE_BUF_SIZE   4096
#define MAX_OPEN_FILES  64

#define _FL_READ    (1<<0)
#define _FL_WRITE   (1<<1)
#define _FL_APPEND  (1<<2)
#define _FL_EOF     (1<<3)
#define _FL_ERROR   (1<<4)
#define _FL_STD     (1<<5)

typedef struct _FILE {
    int      fd;
    uint32_t flags;
    size_t   pos;         // posizione corrente
    size_t   size;        // dimensione totale
    char     name[256];
    uint8_t *data;        // contenuto caricato in RAM da exFAT
    int      unget_char;  // per ungetc (-1 = nessuno)
} FILE;

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define EOF      (-1)

// printf/scanf
int printf(const char *fmt, ...);
int fprintf(FILE *stream, const char *fmt, ...);
int sprintf(char *str, const char *fmt, ...);
int snprintf(char *str, size_t size, const char *fmt, ...);
int vprintf(const char *fmt, va_list ap);
int vfprintf(FILE *stream, const char *fmt, va_list ap);
int vsprintf(char *str, const char *fmt, va_list ap);
int vsnprintf(char *str, size_t size, const char *fmt, va_list ap);
int sscanf(const char *str, const char *fmt, ...);
int vsscanf(const char *str, const char *fmt, va_list ap);
int fscanf(FILE *stream, const char *fmt, ...);
int scanf(const char *fmt, ...);

// file I/O
FILE   *fopen(const char *path, const char *mode);
FILE   *fdopen(int fd, const char *mode);
FILE   *freopen(const char *path, const char *mode, FILE *stream);
int     fclose(FILE *stream);
size_t  fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
size_t  fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream);
int     fseek(FILE *stream, long offset, int whence);
int     fseeko(FILE *stream, long offset, int whence);
long    ftell(FILE *stream);
long    ftello(FILE *stream);
void    rewind(FILE *stream);
int     feof(FILE *stream);
int     ferror(FILE *stream);
void    clearerr(FILE *stream);
int     fflush(FILE *stream);
int     fgetc(FILE *stream);
int     fputc(int c, FILE *stream);
char   *fgets(char *s, int size, FILE *stream);
int     fputs(const char *s, FILE *stream);
int     ungetc(int c, FILE *stream);
int     getc(FILE *stream);
int     putc(int c, FILE *stream);
int     getchar(void);
int     putchar(int c);
int     puts(const char *s);
int     ftruncate(int fd, long length);

// file system
int     remove(const char *path);
int     rename(const char *oldpath, const char *newpath);
FILE   *tmpfile(void);
char   *tmpnam(char *s);

// fileno
int     fileno(FILE *stream);

// setvbuf
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
int     setvbuf(FILE *stream, char *buf, int mode, size_t size);
void    setbuf(FILE *stream, char *buf);

// perror
void    perror(const char *s);

// asprintf (estensione GNU usata da CPython)
int     asprintf(char **strp, const char *fmt, ...);
int     vasprintf(char **strp, const char *fmt, va_list ap);

// getline (POSIX, usato da CPython)
typedef long ssize_t;
ssize_t getline(char **lineptr, size_t *n, FILE *stream);
ssize_t getdelim(char **lineptr, size_t *n, int delim, FILE *stream);
