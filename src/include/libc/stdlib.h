#pragma once
// Fire Loom stdlib.h
#include <sys/types.h>
#include <stddef.h>
#include <stdint.h>

// malloc/free già in malloc.h — li riesportiamo
void *malloc(size_t size);
void  free(void *ptr);
void *realloc(void *ptr, size_t size);
void *calloc(size_t num, size_t size);
void *aligned_alloc(size_t alignment, size_t size);

// conversioni stringa->numero
long           strtol(const char *str, char **endptr, int base);
unsigned long  strtoul(const char *str, char **endptr, int base);
long long      strtoll(const char *str, char **endptr, int base);
unsigned long long strtoull(const char *str, char **endptr, int base);
double         strtod(const char *str, char **endptr);
float          strtof(const char *str, char **endptr);
long double    strtold(const char *str, char **endptr);
int            atoi(const char *str);
long           atol(const char *str);
long long      atoll(const char *str);
double         atof(const char *str);

// aritmetica
int       abs(int x);
long      labs(long x);
long long llabs(long long x);
typedef struct { int quot; int rem; }             div_t;
typedef struct { long quot; long rem; }           ldiv_t;
typedef struct { long long quot; long long rem; } lldiv_t;
div_t   div(int numer, int denom);
ldiv_t  ldiv(long numer, long denom);
lldiv_t lldiv(long long numer, long long denom);

// sort/search
void  qsort(void *base, size_t nmemb, size_t size,
            int (*compar)(const void *, const void *));
void  qsort_r(void *base, size_t nmemb, size_t size,
              int (*compar)(const void *, const void *, void *), void *arg);
void *bsearch(const void *key, const void *base, size_t nmemb,
              size_t size, int (*compar)(const void *, const void *));

// ambiente
char *getenv(const char *name);
int   setenv(const char *name, const char *value, int overwrite);
int   unsetenv(const char *name);
int   putenv(char *string);

// processo
void  exit(int status);
void  _exit(int status);
void  abort(void);
int   atexit(void (*func)(void));
int   at_quick_exit(void (*func)(void));
void  quick_exit(int status);

// random
int          rand(void);
void         srand(unsigned int seed);
long         random(void);
void         srandom(unsigned int seed);
#define RAND_MAX 0x7FFFFFFF

// misc
void *mmap(void *addr, size_t length, int prot, int flags, int fd, long offset);
int   munmap(void *addr, size_t length);
int   mprotect(void *addr, size_t len, int prot);
int   posix_memalign(void **memptr, size_t alignment, size_t size);

#define MMAP_FAILED ((void *)-1)
#define MAP_FAILED  MMAP_FAILED
#define PROT_READ   1
#define PROT_WRITE  2
#define PROT_EXEC   4
#define PROT_NONE   0
#define MAP_PRIVATE    0x02
#define MAP_ANONYMOUS  0x20
#define MAP_ANON       MAP_ANONYMOUS
#define MAP_SHARED     0x01
#define MAP_FIXED      0x10

// system
int system(const char *command);

// realpath
char *realpath(const char *path, char *resolved_path);

// mbstowcs e amici — dichiarate qui senza ridefinire wchar_t
// (wchar_t è già definito da stddef.h di GCC)
size_t mbstowcs(wchar_t *dest, const char *src, size_t n);
size_t wcstombs(char *dest, const wchar_t *src, size_t n);
int    mbtowc(wchar_t *pwc, const char *s, size_t n);
int    wctomb(char *s, wchar_t wc);
int    mblen(const char *s, size_t n);
