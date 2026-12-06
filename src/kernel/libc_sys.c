// Fire Loom libc_sys.c
// Implementa: stdlib extra, string extra, signal, time, pthread stub,
//             POSIX process stub, mmap stub, locale, wchar, assert

#include <stdbool.h>
#include "libc/stdlib.h"
#include "libc/string.h"
#include "libc/signal.h"
#include "libc/time.h"
#include "libc/unistd.h"
#include "libc/pthread.h"
#include "libc/locale.h"
#include "libc/wchar.h"
#include "libc/errno.h"
#include "libc/stdio.h"
#include "malloc.h"
#include "string.h"
#include "scheduler.h"
#include "panic.h"
#include "print.h"

extern int errno;
// tick_count dal scheduler
extern volatile uint64_t tick_count;  // dichiarato in scheduler.c come static — usiamo un wrapper

// ══════════════════════════════════════════════════════════════════════════════
// STRING extra (non già in string.c)
// ══════════════════════════════════════════════════════════════════════════════

char *strdup(const char *s) {
    if (!s) return NULL;
    size_t l = strlen(s) + 1;
    char *p = (char*)malloc(l);
    if (p) memcpy(p, s, l);
    return p;
}

char *strndup(const char *s, size_t n) {
    if (!s) return NULL;
    size_t l = strnlen(s, n);
    char *p = (char*)malloc(l + 1);
    if (!p) return NULL;
    memcpy(p, s, l);
    p[l] = '\0';
    return p;
}

size_t strnlen(const char *s, size_t maxlen) {
    size_t i = 0;
    while (i < maxlen && s[i]) i++;
    return i;
}

char *strstr(const char *haystack, const char *needle) {
    if (!*needle) return (char*)haystack;
    size_t nlen = strlen(needle);
    while (*haystack) {
        if (*haystack == *needle && strncmp(haystack, needle, nlen) == 0)
            return (char*)haystack;
        haystack++;
    }
    return NULL;
}

char *strcasestr(const char *haystack, const char *needle) {
    if (!*needle) return (char*)haystack;
    size_t nlen = strlen(needle);
    while (*haystack) {
        size_t i = 0;
        while (i < nlen && haystack[i] &&
               (haystack[i]|32) == (needle[i]|32)) i++;
        if (i == nlen) return (char*)haystack;
        haystack++;
    }
    return NULL;
}

char *strrstr(const char *haystack, const char *needle) {
    char *last = NULL;
    char *p = strstr(haystack, needle);
    while (p) { last = p; p = strstr(p+1, needle); }
    return last;
}

char *strtok_r(char *str, const char *delim, char **saveptr) {
    if (str) *saveptr = str;
    if (!*saveptr) return NULL;
    // salta delimitatori iniziali
    while (**saveptr && strchr(delim, **saveptr)) (*saveptr)++;
    if (!**saveptr) return NULL;
    char *start = *saveptr;
    while (**saveptr && !strchr(delim, **saveptr)) (*saveptr)++;
    if (**saveptr) { **saveptr = '\0'; (*saveptr)++; }
    return start;
}

static char *_strtok_buf = NULL;
char *strtok(char *str, const char *delim) {
    return strtok_r(str, delim, &_strtok_buf);
}

char *strrchr(const char *s, int c) {
    const char *last = NULL;
    while (*s) { if (*s == (char)c) last = s; s++; }
    if (c == '\0') return (char*)s;
    return (char*)last;
}

char *strpbrk(const char *s, const char *accept) {
    while (*s) { if (strchr(accept, *s)) return (char*)s; s++; }
    return NULL;
}

size_t strspn(const char *s, const char *accept) {
    size_t n = 0;
    while (*s && strchr(accept, *s)) { n++; s++; }
    return n;
}

size_t strcspn(const char *s, const char *reject) {
    size_t n = 0;
    while (*s && !strchr(reject, *s)) { n++; s++; }
    return n;
}

void *memchr(const void *s, int c, size_t n) {
    const unsigned char *p = (const unsigned char*)s;
    while (n--) { if (*p == (unsigned char)c) return (void*)p; p++; }
    return NULL;
}

void *memrchr(const void *s, int c, size_t n) {
    const unsigned char *p = (const unsigned char*)s + n;
    while (n--) { --p; if (*p == (unsigned char)c) return (void*)p; }
    return NULL;
}

void *mempcpy(void *dest, const void *src, size_t n) {
    return (char*)memcpy(dest, src, n) + n;
}

int strcasecmp(const char *s1, const char *s2) {
    while (*s1 && *s2 && ((*s1|32) == (*s2|32))) { s1++; s2++; }
    return (unsigned char)(*s1|32) - (unsigned char)(*s2|32);
}

int strncasecmp(const char *s1, const char *s2, size_t n) {
    while (n && *s1 && *s2 && ((*s1|32)==(*s2|32))) { s1++;s2++;n--; }
    if (!n) return 0;
    return (unsigned char)(*s1|32) - (unsigned char)(*s2|32);
}

size_t strlcpy(char *dst, const char *src, size_t size) {
    size_t l = strlen(src);
    if (size > 0) {
        size_t copy = l < size-1 ? l : size-1;
        memcpy(dst, src, copy);
        dst[copy] = '\0';
    }
    return l;
}

size_t strlcat(char *dst, const char *src, size_t size) {
    size_t dl = strlen(dst);
    size_t sl = strlen(src);
    if (dl >= size) return size + sl;
    size_t avail = size - dl - 1;
    size_t copy = sl < avail ? sl : avail;
    memcpy(dst+dl, src, copy);
    dst[dl+copy] = '\0';
    return dl + sl;
}

char *strchrnul(const char *s, int c) {
    while (*s && *s != (char)c) s++;
    return (char*)s;
}

int ffs(int i) {
    if (!i) return 0;
    int n = 1;
    while (!(i & 1)) { i>>=1; n++; }
    return n;
}

// strerror
char *strerror(int errnum) {
    switch (errnum) {
    case 0:         return "Success";
    case EPERM:     return "Operation not permitted";
    case ENOENT:    return "No such file or directory";
    case ESRCH:     return "No such process";
    case EINTR:     return "Interrupted system call";
    case EIO:       return "I/O error";
    case EBADF:     return "Bad file descriptor";
    case ENOMEM:    return "Out of memory";
    case EACCES:    return "Permission denied";
    case EFAULT:    return "Bad address";
    case EBUSY:     return "Device or resource busy";
    case EEXIST:    return "File exists";
    case ENODEV:    return "No such device";
    case ENOTDIR:   return "Not a directory";
    case EISDIR:    return "Is a directory";
    case EINVAL:    return "Invalid argument";
    case ENFILE:    return "File table overflow";
    case EMFILE:    return "Too many open files";
    case EFBIG:     return "File too large";
    case ENOSPC:    return "No space left on device";
    case ESPIPE:    return "Illegal seek";
    case EROFS:     return "Read-only file system";
    case ERANGE:    return "Math result not representable";
    case ENOSYS:    return "Function not implemented";
    case ENOTEMPTY: return "Directory not empty";
    case EOVERFLOW: return "Value too large";
    default: {
        static char buf[32];
        sprintf(buf, "Unknown error %d", errnum);
        return buf;
    }
    }
}

char *strerror_r(int errnum, char *buf, size_t buflen) {
    char *s = strerror(errnum);
    strlcpy(buf, s, buflen);
    return buf;
}

// ══════════════════════════════════════════════════════════════════════════════
// STDLIB
// ══════════════════════════════════════════════════════════════════════════════

long strtol(const char *str, char **endptr, int base) {
    const char *s = str;
    while (*s==' '||*s=='\t') s++;
    int neg = 0;
    if (*s=='-'){neg=1;s++;} else if(*s=='+') s++;
    if (base==0) {
        if (*s=='0') { s++; if(*s=='x'||*s=='X'){base=16;s++;} else base=8; }
        else base=10;
    } else if (base==16 && *s=='0' && (*(s+1)=='x'||*(s+1)=='X')) s+=2;
    long v=0;
    while (*s) {
        int d;
        if (*s>='0'&&*s<='9') d=*s-'0';
        else if (*s>='a'&&*s<='f') d=*s-'a'+10;
        else if (*s>='A'&&*s<='F') d=*s-'A'+10;
        else break;
        if (d>=base) break;
        v=v*base+d; s++;
    }
    if (endptr) *endptr=(char*)s;
    return neg ? -v : v;
}

unsigned long strtoul(const char *str, char **endptr, int base) {
    return (unsigned long)strtol(str, endptr, base);
}

long long strtoll(const char *str, char **endptr, int base) {
    const char *s=str;
    while(*s==' '||*s=='\t') s++;
    int neg=0;
    if(*s=='-'){neg=1;s++;} else if(*s=='+') s++;
    if(base==0){if(*s=='0'){s++;if(*s=='x'||*s=='X'){base=16;s++;}else base=8;}else base=10;}
    else if(base==16&&*s=='0'&&(*(s+1)=='x'||*(s+1)=='X')) s+=2;
    long long v=0;
    while(*s){int d;
        if(*s>='0'&&*s<='9')d=*s-'0';
        else if(*s>='a'&&*s<='f')d=*s-'a'+10;
        else if(*s>='A'&&*s<='F')d=*s-'A'+10;
        else break;
        if(d>=base) break;
        v=v*base+d; s++;
    }
    if(endptr)*endptr=(char*)s;
    return neg?-v:v;
}

unsigned long long strtoull(const char *str, char **endptr, int base) {
    return (unsigned long long)strtoll(str, endptr, base);
}

double strtod(const char *str, char **endptr) {
    const char *s = str;
    while (*s==' '||*s=='\t') s++;
    int neg=0;
    if(*s=='-'){neg=1;s++;} else if(*s=='+') s++;

    // nan/inf
    if ((s[0]=='n'||s[0]=='N') && (s[1]=='a'||s[1]=='A') && (s[2]=='n'||s[2]=='N')) {
        if(endptr)*endptr=(char*)s+3;
        // return nan
        unsigned long long nan_bits = 0x7FF8000000000000ULL;
        double d; __builtin_memcpy(&d, &nan_bits, 8); return d;
    }
    if ((s[0]=='i'||s[0]=='I') && (s[1]=='n'||s[1]=='N') && (s[2]=='f'||s[2]=='F')) {
        if(endptr)*endptr=(char*)s+3;
        unsigned long long inf_bits = neg ? 0xFFF0000000000000ULL : 0x7FF0000000000000ULL;
        double d; __builtin_memcpy(&d, &inf_bits, 8); return d;
    }

    double v = 0.0;
    while (*s>='0'&&*s<='9') { v=v*10+(*s-'0'); s++; }
    if (*s=='.') {
        s++;
        double frac=0.1;
        while(*s>='0'&&*s<='9'){v+=(*s-'0')*frac;frac*=0.1;s++;}
    }
    // esponente
    if (*s=='e'||*s=='E') {
        s++;
        int eneg=0;
        if(*s=='-'){eneg=1;s++;} else if(*s=='+') s++;
        int exp=0;
        while(*s>='0'&&*s<='9'){exp=exp*10+(*s-'0');s++;}
        double mult=1.0;
        for(int i=0;i<exp;i++) mult*=10.0;
        if(eneg) v/=mult; else v*=mult;
    }
    if(endptr)*endptr=(char*)s;
    return neg?-v:v;
}

float strtof(const char *str, char **endptr) { return (float)strtod(str,endptr); }
long double strtold(const char *str, char **endptr) { return (long double)strtod(str,endptr); }

long  atol(const char *s)  { return strtol(s, NULL, 10); }
long long atoll(const char *s) { return strtoll(s, NULL, 10); }
double atof(const char *s) { return strtod(s, NULL); }

int abs(int x)            { return x < 0 ? -x : x; }
long labs(long x)         { return x < 0 ? -x : x; }
long long llabs(long long x) { return x < 0 ? -x : x; }

div_t div(int n, int d)       { div_t r;   r.quot=n/d; r.rem=n%d; return r; }
ldiv_t ldiv(long n, long d)   { ldiv_t r;  r.quot=n/d; r.rem=n%d; return r; }
lldiv_t lldiv(long long n, long long d) { lldiv_t r; r.quot=n/d; r.rem=n%d; return r; }

// qsort — iterativo con stack per evitare stack overflow in ambienti kernel
void qsort(void *base, size_t nmemb, size_t size,
           int (*compar)(const void*, const void*)) {
    if (nmemb < 2 || size == 0) return;
    char *b = (char*)base;
    char *tmp = (char*)malloc(size);
    if (!tmp) return;

    // stack per simulare ricorsione
    typedef struct { long l; long r; } _Frame;
    _Frame stack[64]; int top = 0;
    stack[top++] = ((_Frame){0, (long)nmemb-1});

    while (top > 0) {
        _Frame f = stack[--top];
        long l = f.l, r = f.r;
        if (l >= r) continue;

        // pivot = elemento centrale
        long mid = l + (r-l)/2;
        char *pivot = b + mid*size;

        // swap pivot con r
        memcpy(tmp, pivot, size);
        memcpy(b+mid*size, b+r*size, size);
        memcpy(b+r*size, tmp, size);
        pivot = b+r*size;

        long i = l-1, j = r;
        for(;;) {
            while (++i < r && compar(b+i*size, pivot) < 0);
            while (--j > l && compar(b+j*size, pivot) > 0);
            if (i >= j) break;
            memcpy(tmp, b+i*size, size);
            memcpy(b+i*size, b+j*size, size);
            memcpy(b+j*size, tmp, size);
        }
        // swap i con pivot (r)
        memcpy(tmp, b+i*size, size);
        memcpy(b+i*size, b+r*size, size);
        memcpy(b+r*size, tmp, size);

        if (top < 62) {
            stack[top++] = ((_Frame){l, i-1});
            stack[top++] = ((_Frame){i+1, r});
        }
    }
    free(tmp);
}

void qsort_r(void *base, size_t nmemb, size_t size,
             int (*compar)(const void*, const void*, void*), void *arg) {
    // wrapper: ignora arg per ora (CPython non lo usa spesso)
    (void)arg;
    // arg è ignorato — implementazione inline senza callback globale
    (void)arg;
    if (nmemb < 2 || size == 0) return;
    char *b = (char*)base;
    char *tmp = (char*)malloc(size);
    if (!tmp) return;
    typedef struct { long l; long r; } _Frame;
    _Frame stack[64]; int top=0;
    stack[top++]=((_Frame){0,(long)nmemb-1});
    while(top>0){
        _Frame f=stack[--top]; long l=f.l,r=f.r;
        if(l>=r) continue;
        long mid=l+(r-l)/2;
        memcpy(tmp,b+mid*size,size); memcpy(b+mid*size,b+r*size,size); memcpy(b+r*size,tmp,size);
        long i=l-1,j=r;
        for(;;){
            while(++i<r && compar(b+i*size,b+r*size,arg)<0);
            while(--j>l && compar(b+j*size,b+r*size,arg)>0);
            if(i>=j) break;
            memcpy(tmp,b+i*size,size); memcpy(b+i*size,b+j*size,size); memcpy(b+j*size,tmp,size);
        }
        memcpy(tmp,b+i*size,size); memcpy(b+i*size,b+r*size,size); memcpy(b+r*size,tmp,size);
        if(top<62){stack[top++]=((_Frame){l,i-1});stack[top++]=((_Frame){i+1,r});}
    }
    free(tmp);
}

void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*compar)(const void*, const void*)) {
    const char *b = (const char*)base;
    long lo=0, hi=(long)nmemb-1;
    while (lo <= hi) {
        long mid = lo+(hi-lo)/2;
        int c = compar(key, b+mid*size);
        if      (c==0) return (void*)(b+mid*size);
        else if (c<0)  hi = mid-1;
        else           lo = mid+1;
    }
    return NULL;
}

// ── ambiente ──────────────────────────────────────────────────────────────────
#define MAX_ENV 64
static char *_env_keys[MAX_ENV];
static char *_env_vals[MAX_ENV];
static int   _env_count = 0;
static bool  _env_init  = false;

static void _env_setup(void) {
    if (_env_init) return;
    _env_init = true;
    // valori di default utili per CPython
    setenv("PATH", "/bin:/usr/bin", 0);
    setenv("HOME", "/", 0);
    setenv("PYTHONHOME", "/python", 0);
    setenv("PYTHONPATH", "/python/lib", 0);
    setenv("TERM", "vt100", 0);
    setenv("LANG", "C", 0);
    setenv("LC_ALL", "C", 0);
}

char *getenv(const char *name) {
    _env_setup();
    for (int i=0; i<_env_count; i++)
        if (_env_keys[i] && strcmp(_env_keys[i], name)==0)
            return _env_vals[i];
    return NULL;
}

int setenv(const char *name, const char *value, int overwrite) {
    _env_setup();
    for (int i=0; i<_env_count; i++) {
        if (_env_keys[i] && strcmp(_env_keys[i], name)==0) {
            if (!overwrite) return 0;
            free(_env_vals[i]);
            _env_vals[i] = strdup(value);
            return 0;
        }
    }
    if (_env_count >= MAX_ENV) { errno=ENOMEM; return -1; }
    _env_keys[_env_count] = strdup(name);
    _env_vals[_env_count] = strdup(value);
    _env_count++;
    return 0;
}

int unsetenv(const char *name) {
    for (int i=0; i<_env_count; i++) {
        if (_env_keys[i] && strcmp(_env_keys[i], name)==0) {
            free(_env_keys[i]); free(_env_vals[i]);
            _env_keys[i]=NULL; _env_vals[i]=NULL;
            // compatta
            for (int j=i; j<_env_count-1; j++) {
                _env_keys[j]=_env_keys[j+1];
                _env_vals[j]=_env_vals[j+1];
            }
            _env_count--;
            return 0;
        }
    }
    return 0;
}

int putenv(char *string) {
    char *eq = strchr(string, '=');
    if (!eq) return unsetenv(string);
    *eq = '\0';
    int r = setenv(string, eq+1, 1);
    *eq = '=';
    return r;
}

// ── exit / abort ──────────────────────────────────────────────────────────────
#define MAX_ATEXIT 32
static void (*_atexit_fns[MAX_ATEXIT])(void);
static int _atexit_count = 0;

int atexit(void (*func)(void)) {
    if (_atexit_count >= MAX_ATEXIT) return -1;
    _atexit_fns[_atexit_count++] = func;
    return 0;
}

int at_quick_exit(void (*func)(void)) { return atexit(func); }

void exit(int status) {
    // chiama atexit in ordine inverso
    for (int i = _atexit_count-1; i >= 0; i--)
        if (_atexit_fns[i]) _atexit_fns[i]();
    print_str("\n[FireLoom] Python exited with code ");
    char buf[16];
    // itoa manuale
    if (status == 0) { print_str("0"); }
    else {
        int s=status<0?-status:status; int i=0;
        do{buf[i++]='0'+(s%10);s/=10;}while(s);
        if(status<0)buf[i++]='-';
        for(int j=0;j<i/2;j++){char t=buf[j];buf[j]=buf[i-j-1];buf[i-j-1]=t;}
        buf[i]='\0'; print_str(buf);
    }
    print_str("\n");
    // hlt loop
    __asm__ volatile("cli; hlt");
    for(;;) __asm__ volatile("hlt");
}

void _exit(int status) { exit(status); }

void quick_exit(int status) { exit(status); }

// Ultimo motivo di abort: resta in memoria e finisce sullo schermo rosso
// del panic (leggibile anche via debugger/QEMU monitor). "abort() called"
// da solo non diceva quale assert/segnale ha ucciso il kernel.
char fl_abort_msg[256] = "abort() called";

void abort(void) {
    kernel_panic(fl_abort_msg, 0, 0);
}

// ── random ────────────────────────────────────────────────────────────────────
static unsigned int _rand_seed = 1;

void srand(unsigned int seed) { _rand_seed = seed; }

int rand(void) {
    // LCG standard
    _rand_seed = _rand_seed * 1103515245 + 12345;
    return (int)((_rand_seed >> 16) & 0x7FFF) |
           ((int)((_rand_seed * 1103515245 + 12345) >> 16) & 0x7FFF) << 15;
}

long random(void) { return (long)rand(); }
void srandom(unsigned int seed) { srand(seed); }

// ── mmap / munmap ─────────────────────────────────────────────────────────────
// extern per funzioni POSIX definite in libc_io.c
extern ssize_t read(int fd, void *buf, size_t count);
extern off_t   lseek(int fd, off_t offset, int whence);

void *mmap(void *addr, size_t length, int prot, int flags, int fd, long offset) {
    (void)addr; (void)prot;
    if (flags & MAP_ANONYMOUS) {
        void *p = malloc(length);
        if (!p) { errno=ENOMEM; return MMAP_FAILED; }
        memset(p, 0, length);
        return p;
    }
    // mmap su file: carica il file in memoria
    // _fget è definita in libc_io.c — usiamo read() POSIX che è già visibile
    if (fd < 0) { errno=EBADF; return MMAP_FAILED; }
    void *p = malloc(length);
    if (!p) { errno=ENOMEM; return MMAP_FAILED; }
    memset(p, 0, length);
    lseek(fd, (off_t)offset, 0); // SEEK_SET=0
    read(fd, p, length);
    return p;
}

int munmap(void *addr, size_t length) {
    (void)length;
    free(addr);
    return 0;
}

int mprotect(void *addr, size_t len, int prot) { (void)addr;(void)len;(void)prot; return 0; }

void *aligned_alloc(size_t alignment, size_t size) {
    // il nostro malloc è già allineato a 8 byte — se alignment <= 8 va bene
    (void)alignment;
    return malloc(size);
}

int posix_memalign(void **memptr, size_t alignment, size_t size) {
    *memptr = aligned_alloc(alignment, size);
    return *memptr ? 0 : ENOMEM;
}

// ── sbrk ─────────────────────────────────────────────────────────────────────
// CPython e alcune libc usano sbrk per l'allocatore
static char *_brk_ptr = NULL;
#define BRK_POOL_SIZE (16*1024*1024)  // 16MB pool per sbrk
static char _brk_pool[BRK_POOL_SIZE];

void *sbrk(intptr_t increment) {
    if (!_brk_ptr) _brk_ptr = _brk_pool;
    if (increment == 0) return _brk_ptr;
    if (_brk_ptr + increment > _brk_pool + BRK_POOL_SIZE) {
        errno = ENOMEM;
        return (void*)-1;
    }
    void *old = _brk_ptr;
    _brk_ptr += increment;
    return old;
}

// ══════════════════════════════════════════════════════════════════════════════
// TIME
// ══════════════════════════════════════════════════════════════════════════════
// tick_count è in scheduler.c come static — usiamo il PIT che batte a 100Hz
// Esportiamo un getter
static uint64_t _get_ticks(void) {
    extern int64_t syscall_dispatch(uint64_t, uint64_t, uint64_t, uint64_t);
    int64_t t = syscall_dispatch(5, 0, 0, 0); // SYS_GET_TICKS = 5
    return (uint64_t)t;
}

time_t time(time_t *t) {
    // ticks / 100 = secondi dal boot (approssimazione)
    time_t sec = (time_t)(_get_ticks() / 100);
    if (t) *t = sec;
    return sec;
}

clock_t clock(void) {
    return (clock_t)_get_ticks();
}

double difftime(time_t t1, time_t t0) { return (double)(t1 - t0); }

static struct tm _tm_buf;

struct tm *gmtime_r(const time_t *timep, struct tm *result) {
    time_t t = *timep;
    // epoch = boot time (non 1970, ma CPython accetta qualsiasi epoca)
    result->tm_sec   = (int)(t % 60);
    result->tm_min   = (int)((t / 60) % 60);
    result->tm_hour  = (int)((t / 3600) % 24);
    result->tm_mday  = (int)((t / 86400) % 31) + 1;
    result->tm_mon   = (int)((t / (86400*31)) % 12);
    result->tm_year  = 124; // 2024
    result->tm_wday  = (int)((t / 86400) % 7);
    result->tm_yday  = (int)((t / 86400) % 365);
    result->tm_isdst = 0;
    return result;
}

struct tm *gmtime(const time_t *timep) { return gmtime_r(timep, &_tm_buf); }

struct tm *localtime_r(const time_t *timep, struct tm *result) { return gmtime_r(timep, result); }
struct tm *localtime(const time_t *timep) { return gmtime(timep); }

time_t mktime(struct tm *tm) {
    time_t t = 0;
    t += tm->tm_sec;
    t += tm->tm_min  * 60;
    t += tm->tm_hour * 3600;
    t += (tm->tm_mday-1) * 86400;
    t += tm->tm_mon  * 86400*31;
    return t;
}

size_t strftime(char *s, size_t max, const char *fmt, const struct tm *tm) {
    // implementazione minimale — CPython usa questo per datetime
    char *p = s;
    size_t left = max;

    for (const char *f = fmt; *f && left > 1; f++) {
        if (*f != '%') { *p++=*f; left--; continue; }
        f++;
        char tmp[32];
        const char *insert = tmp;
        switch (*f) {
        case 'Y': snprintf(tmp,sizeof(tmp),"%04d", tm->tm_year+1900); break;
        case 'y': snprintf(tmp,sizeof(tmp),"%02d", tm->tm_year%100);  break;
        case 'm': snprintf(tmp,sizeof(tmp),"%02d", tm->tm_mon+1);     break;
        case 'd': snprintf(tmp,sizeof(tmp),"%02d", tm->tm_mday);      break;
        case 'H': snprintf(tmp,sizeof(tmp),"%02d", tm->tm_hour);      break;
        case 'M': snprintf(tmp,sizeof(tmp),"%02d", tm->tm_min);       break;
        case 'S': snprintf(tmp,sizeof(tmp),"%02d", tm->tm_sec);       break;
        case 'j': snprintf(tmp,sizeof(tmp),"%03d", tm->tm_yday+1);    break;
        case 'w': snprintf(tmp,sizeof(tmp),"%d",   tm->tm_wday);      break;
        case 'A': {
            const char *days[]={"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
            insert=days[tm->tm_wday%7]; break;
        }
        case 'a': {
            const char *days[]={"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
            insert=days[tm->tm_wday%7]; break;
        }
        case 'B': {
            const char *mon[]={"January","February","March","April","May","June",
                               "July","August","September","October","November","December"};
            insert=mon[tm->tm_mon%12]; break;
        }
        case 'b': case 'h': {
            const char *mon[]={"Jan","Feb","Mar","Apr","May","Jun",
                               "Jul","Aug","Sep","Oct","Nov","Dec"};
            insert=mon[tm->tm_mon%12]; break;
        }
        case 'X': snprintf(tmp,sizeof(tmp),"%02d:%02d:%02d",tm->tm_hour,tm->tm_min,tm->tm_sec); break;
        case 'x': snprintf(tmp,sizeof(tmp),"%04d-%02d-%02d",tm->tm_year+1900,tm->tm_mon+1,tm->tm_mday); break;
        case 'c': snprintf(tmp,sizeof(tmp),"%04d-%02d-%02d %02d:%02d:%02d",
                           tm->tm_year+1900,tm->tm_mon+1,tm->tm_mday,
                           tm->tm_hour,tm->tm_min,tm->tm_sec); break;
        case '%': tmp[0]='%'; tmp[1]='\0'; break;
        case 'n': tmp[0]='\n'; tmp[1]='\0'; break;
        case 't': tmp[0]='\t'; tmp[1]='\0'; break;
        case 'Z': insert="UTC"; break;
        case 'z': insert="+0000"; break;
        default:  tmp[0]='%'; tmp[1]=*f; tmp[2]='\0'; break;
        }
        size_t il = strlen(insert);
        if (il >= left) il = left-1;
        memcpy(p, insert, il); p+=il; left-=il;
    }
    *p = '\0';
    return (size_t)(p - s);
}

char *asctime(const struct tm *tm) {
    static char buf[32];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
             tm->tm_year+1900, tm->tm_mon+1, tm->tm_mday,
             tm->tm_hour, tm->tm_min, tm->tm_sec);
    return buf;
}

char *ctime(const time_t *timep) { return asctime(localtime(timep)); }

int gettimeofday(struct timeval *tv, void *tz) {
    (void)tz;
    if (tv) {
        uint64_t t = _get_ticks();
        tv->tv_sec  = (time_t)(t / 100);
        tv->tv_usec = (suseconds_t)((t % 100) * 10000);
    }
    return 0;
}

int clock_gettime(int clkid, struct timespec *tp) {
    (void)clkid;
    if (!tp) { errno=EINVAL; return -1; }
    uint64_t t = _get_ticks();
    tp->tv_sec  = (time_t)(t / 100);
    tp->tv_nsec = (long)((t % 100) * 10000000L);
    return 0;
}

int clock_settime(int clkid, const struct timespec *tp) { (void)clkid;(void)tp; return 0; }

int nanosleep(const struct timespec *req, struct timespec *rem) {
    (void)rem;
    // busy-wait approssimativo usando i tick
    if (!req) return 0;
    uint64_t target_ticks = (uint64_t)(req->tv_sec * 100 + req->tv_nsec / 10000000);
    uint64_t start = _get_ticks();
    while (_get_ticks() - start < target_ticks) {
        __asm__ volatile("pause");
    }
    return 0;
}

unsigned int sleep(unsigned int seconds) {
    struct timespec ts = {(time_t)seconds, 0};
    nanosleep(&ts, NULL);
    return 0;
}

int usleep(unsigned int usec) {
    struct timespec ts = {0, (long)usec * 1000};
    return nanosleep(&ts, NULL);
}

// ══════════════════════════════════════════════════════════════════════════════
// SIGNAL — stub (FireLoom non ha segnali Unix reali)
// CPython installa handler per SIGINT, SIGFPE, SIGSEGV — li accettiamo
// ma non li invochiamo mai (eccezioni gestite da setjmp/longjmp)
// ══════════════════════════════════════════════════════════════════════════════
static sighandler_t _sig_handlers[NSIG];

sighandler_t signal(int signum, sighandler_t handler) {
    if (signum < 0 || signum >= NSIG) { errno=EINVAL; return SIG_ERR; }
    sighandler_t old = _sig_handlers[signum];
    _sig_handlers[signum] = handler;
    return old ? old : SIG_DFL;
}

int sigaction(int signum, const struct sigaction *act, struct sigaction *oldact) {
    if (signum < 0 || signum >= NSIG) { errno=EINVAL; return -1; }
    if (oldact) {
        oldact->sa_handler = _sig_handlers[signum];
        oldact->sa_flags   = 0;
    }
    if (act) _sig_handlers[signum] = act->sa_handler;
    return 0;
}

int raise(int sig) {
    if (sig < 0 || sig >= NSIG) { errno=EINVAL; return -1; }
    sighandler_t h = _sig_handlers[sig];
    if (h && h != SIG_IGN && h != SIG_DFL) h(sig);
    else if (h == SIG_DFL && (sig==SIGABRT||sig==SIGFPE||sig==SIGSEGV||sig==SIGILL)) {
        snprintf(fl_abort_msg, sizeof(fl_abort_msg), "signal %d raised", sig);
        abort();
    }
    return 0;
}

int kill(int pid, int sig) { (void)pid; return raise(sig); }
int sigemptyset(sigset_t *s) { if(s)*s=0; return 0; }
int sigfillset(sigset_t *s)  { if(s)*s=~0UL; return 0; }
int sigaddset(sigset_t *s, int n)  { if(s&&n>0&&n<64)*s|=(1UL<<n); return 0; }
int sigdelset(sigset_t *s, int n)  { if(s&&n>0&&n<64)*s&=~(1UL<<n); return 0; }
int sigismember(const sigset_t *s, int n) { return (s&&n>0&&n<64&&(*s&(1UL<<n)))?1:0; }
int sigprocmask(int h, const sigset_t *s, sigset_t *o) { (void)h;(void)s;(void)o; return 0; }
int sigpending(sigset_t *s) { if(s)*s=0; return 0; }
int sigsuspend(const sigset_t *m) { (void)m; return 0; }

// ══════════════════════════════════════════════════════════════════════════════
// POSIX PROCESS STUBS
// CPython usa fork/exec per subprocess — su FireLoom non esistono
// Ritorniamo errori corretti così CPython gestisce il fallback
// ══════════════════════════════════════════════════════════════════════════════
pid_t getpid(void)  { return 1; }
pid_t getppid(void) { return 0; }
uid_t getuid(void)  { return 0; }
uid_t geteuid(void) { return 0; }
gid_t getgid(void)  { return 0; }
gid_t getegid(void) { return 0; }

pid_t fork(void) { errno=ENOSYS; return -1; }

int execv(const char *path, char *const argv[])   { (void)path;(void)argv; errno=ENOSYS; return -1; }
int execvp(const char *f, char *const argv[])     { (void)f;(void)argv; errno=ENOSYS; return -1; }
int execve(const char *p, char *const a[], char *const e[]) { (void)p;(void)a;(void)e; errno=ENOSYS; return -1; }

pid_t waitpid(pid_t pid, int *status, int options) {
    (void)pid;(void)options;
    if (status) *status = 0;
    errno=ECHILD; return -1;
}

int system(const char *command) { (void)command; return -1; }

int getpagesize(void) { return 4096; }

long sysconf(int name) {
    switch (name) {
    case 30:  return 4096;   // _SC_PAGESIZE
    case 2:   return 100;    // _SC_CLK_TCK
    case 84:  return 1;      // _SC_NPROCESSORS_ONLN
    case 4:   return MAX_OPEN_FILES;
    default:  return -1;
    }
}

char *getlogin(void)              { return "root"; }
int gethostname(char *n, size_t l){ if(n&&l>9){memcpy(n,"fireloom",9);n[8]='\0';} return 0; }
int chroot(const char *p)         { (void)p; errno=ENOSYS; return -1; }

char *realpath(const char *path, char *resolved_path); // implementata in libc_io.c
int symlink(const char *t, const char *l);
ssize_t readlink(const char *p, char *b, size_t n);
int link(const char *o, const char *n);

// ══════════════════════════════════════════════════════════════════════════════
// PTHREAD — stub no-op single-thread
// Il GIL di CPython acquisisce/rilascia questi lock continuamente
// Su FireLoom siamo single-thread quindi tutto è no-op
// ══════════════════════════════════════════════════════════════════════════════
int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) { (void)a; if(m)m->locked=0; return 0; }
int pthread_mutex_lock(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_trylock(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_unlock(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_destroy(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutexattr_init(pthread_mutexattr_t *a) { (void)a; return 0; }
int pthread_mutexattr_destroy(pthread_mutexattr_t *a) { (void)a; return 0; }
int pthread_mutexattr_settype(pthread_mutexattr_t *a, int t) { (void)a;(void)t; return 0; }
int pthread_mutexattr_gettype(const pthread_mutexattr_t *a, int *t) { (void)a; if(t)*t=0; return 0; }

int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) { (void)a; if(c)c->seq=0; return 0; }
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) { (void)c;(void)m; return 0; }
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const void *t) { (void)c;(void)m;(void)t; return 0; }
int pthread_cond_signal(pthread_cond_t *c) { (void)c; return 0; }
int pthread_cond_broadcast(pthread_cond_t *c) { (void)c; return 0; }
int pthread_cond_destroy(pthread_cond_t *c) { (void)c; return 0; }

int pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void*), void *arg) {
    // Esegue il thread inline (cooperativo)
    (void)a;
    if (t) *t = 1;
    fn(arg);
    return 0;
}
int pthread_join(pthread_t t, void **r)   { (void)t;if(r)*r=NULL; return 0; }
int pthread_detach(pthread_t t)           { (void)t; return 0; }
pthread_t pthread_self(void)              { return 1; }
int pthread_equal(pthread_t a, pthread_t b) { return a==b; }
int pthread_cancel(pthread_t t)           { (void)t; return 0; }
int pthread_setcancelstate(int s, int *o) { (void)s;if(o)*o=0; return 0; }
int pthread_setcanceltype(int t, int *o)  { (void)t;if(o)*o=0; return 0; }
void pthread_testcancel(void) {}
void pthread_exit(void *r) { (void)r; exit(0); }

int pthread_attr_init(pthread_attr_t *a) { (void)a; return 0; }
int pthread_attr_destroy(pthread_attr_t *a) { (void)a; return 0; }
int pthread_attr_setstacksize(pthread_attr_t *a, size_t s) { (void)a;(void)s; return 0; }
int pthread_attr_getstacksize(const pthread_attr_t *a, size_t *s) { (void)a;if(s)*s=65536; return 0; }
int pthread_attr_setdetachstate(pthread_attr_t *a, int s) { (void)a;(void)s; return 0; }
int pthread_attr_getdetachstate(const pthread_attr_t *a, int *s) { (void)a;if(s)*s=0; return 0; }

// thread-local storage — usiamo array statico (single-thread)
#define MAX_TLS_KEYS 64
static void (*_tls_destr[MAX_TLS_KEYS])(void*);
static void  *_tls_vals[MAX_TLS_KEYS];
static bool   _tls_used[MAX_TLS_KEYS];

int pthread_key_create(pthread_key_t *key, void (*destructor)(void*)) {
    for (pthread_key_t i=0; i<MAX_TLS_KEYS; i++) {
        if (!_tls_used[i]) {
            _tls_used[i]=true; _tls_destr[i]=destructor; _tls_vals[i]=NULL;
            *key=i; return 0;
        }
    }
    return EAGAIN;
}

int pthread_key_delete(pthread_key_t key) {
    if (key>=MAX_TLS_KEYS) return EINVAL;
    _tls_used[key]=false; _tls_vals[key]=NULL; return 0;
}

void *pthread_getspecific(pthread_key_t key) {
    return key<MAX_TLS_KEYS ? _tls_vals[key] : NULL;
}

int pthread_setspecific(pthread_key_t key, const void *val) {
    if (key>=MAX_TLS_KEYS) return EINVAL;
    _tls_vals[key]=(void*)val; return 0;
}

int pthread_once(pthread_once_t *once, void (*fn)(void)) {
    if (!once->done) { once->done=1; fn(); }
    return 0;
}

int pthread_rwlock_init(pthread_rwlock_t *r, const pthread_rwlockattr_t *a) { (void)r;(void)a; return 0; }
int pthread_rwlock_rdlock(pthread_rwlock_t *r) { (void)r; return 0; }
int pthread_rwlock_wrlock(pthread_rwlock_t *r) { (void)r; return 0; }
int pthread_rwlock_tryrdlock(pthread_rwlock_t *r) { (void)r; return 0; }
int pthread_rwlock_trywrlock(pthread_rwlock_t *r) { (void)r; return 0; }
int pthread_rwlock_unlock(pthread_rwlock_t *r) { (void)r; return 0; }
int pthread_rwlock_destroy(pthread_rwlock_t *r) { (void)r; return 0; }

// ══════════════════════════════════════════════════════════════════════════════
// LOCALE
// ══════════════════════════════════════════════════════════════════════════════
static struct lconv _lconv = {
    .decimal_point = ".",
    .thousands_sep = "",
    .grouping      = "",
    .int_curr_symbol   = "",
    .currency_symbol   = "",
    .mon_decimal_point = ".",
    .mon_thousands_sep = "",
    .mon_grouping      = "",
    .positive_sign     = "",
    .negative_sign     = "-",
};

char *setlocale(int category, const char *locale) {
    (void)category; (void)locale;
    return "C";
}

struct lconv *localeconv(void) { return &_lconv; }

// ══════════════════════════════════════════════════════════════════════════════
// WCHAR — implementazione base per CPython unicode
// ══════════════════════════════════════════════════════════════════════════════
size_t wcslen(const wchar_t *s) {
    size_t n=0; while(*s++) n++; return n;
}

wchar_t *wcscpy(wchar_t *d, const wchar_t *s) {
    wchar_t *r=d; while((*d++=*s++)); return r;
}

wchar_t *wcsncpy(wchar_t *d, const wchar_t *s, size_t n) {
    wchar_t *r=d;
    while(n&&*s){*d++=*s++;n--;}
    while(n--)*d++=L'\0';
    return r;
}

int wcscmp(const wchar_t *s1, const wchar_t *s2) {
    while(*s1&&*s1==*s2){s1++;s2++;}
    return (int)*s1-(int)*s2;
}

int wcsncmp(const wchar_t *s1, const wchar_t *s2, size_t n) {
    while(n&&*s1&&*s1==*s2){s1++;s2++;n--;}
    return n?((int)*s1-(int)*s2):0;
}

wchar_t *wcscat(wchar_t *d, const wchar_t *s) {
    wchar_t *r=d; while(*d)d++; while((*d++=*s++)); return r;
}

wchar_t *wcsncat(wchar_t *d, const wchar_t *s, size_t n) {
    wchar_t *r=d; while(*d)d++;
    while(n&&*s){*d++=*s++;n--;} *d=L'\0';
    return r;
}

wchar_t *wcschr(const wchar_t *s, wchar_t c) {
    while(*s&&*s!=c) s++;
    return (*s==c)?(wchar_t*)s:NULL;
}

wchar_t *wcsrchr(const wchar_t *s, wchar_t c) {
    const wchar_t *l=NULL; while(*s){if(*s==c)l=s;s++;} return (wchar_t*)l;
}

size_t wcstombs(char *dest, const wchar_t *src, size_t n) {
    size_t i=0;
    while(*src && i<n-1) {
        wchar_t wc=*src++;
        if(wc<0x80){ if(dest)dest[i]=wc; i++; }
        else if(wc<0x800){ if(dest){dest[i]=0xC0|(wc>>6);dest[i+1]=0x80|(wc&0x3F);} i+=2; }
        else { if(dest){dest[i]=0xE0|(wc>>12);dest[i+1]=0x80|((wc>>6)&0x3F);dest[i+2]=0x80|(wc&0x3F);} i+=3; }
    }
    if(dest&&i<n) dest[i]='\0';
    return i;
}

size_t mbstowcs(wchar_t *dest, const char *src, size_t n) {
    size_t i=0;
    const unsigned char *s=(const unsigned char*)src;
    while(*s && i<n-1) {
        wchar_t wc;
        if(*s<0x80){wc=*s++;}
        else if((*s&0xE0)==0xC0){wc=((*s&0x1F)<<6)|(*(s+1)&0x3F);s+=2;}
        else if((*s&0xF0)==0xE0){wc=((*s&0x0F)<<12)|((*(s+1)&0x3F)<<6)|(*(s+2)&0x3F);s+=3;}
        else{wc='?';s++;}
        if(dest) dest[i]=wc;
        i++;
    }
    if(dest&&i<n)dest[i]=L'\0';
    return i;
}

int wctomb(char *s, wchar_t wc) {
    if(!s) return 0;
    if(wc<0x80){s[0]=(char)wc;return 1;}
    if(wc<0x800){s[0]=0xC0|(wc>>6);s[1]=0x80|(wc&0x3F);return 2;}
    s[0]=0xE0|(wc>>12);s[1]=0x80|((wc>>6)&0x3F);s[2]=0x80|(wc&0x3F);return 3;
}

int mbtowc(wchar_t *pwc, const char *s, size_t n) {
    if(!s||!n) return 0;
    const unsigned char *u=(const unsigned char*)s;
    wchar_t wc;
    int len;
    if(*u<0x80){wc=*u;len=1;}
    else if((*u&0xE0)==0xC0&&n>=2){wc=((*u&0x1F)<<6)|(u[1]&0x3F);len=2;}
    else if((*u&0xF0)==0xE0&&n>=3){wc=((*u&0x0F)<<12)|((u[1]&0x3F)<<6)|(u[2]&0x3F);len=3;}
    else{wc='?';len=1;}
    if(pwc)*pwc=wc;
    return wc?len:0;
}

int mblen(const char *s, size_t n) { return mbtowc(NULL, s, n); }

size_t mbrtowc(wchar_t *pwc, const char *s, size_t n, void *ps) {
    (void)ps;
    if(!s) return 0;
    int r=mbtowc(pwc, s, n);
    return r<0?(size_t)-1:(size_t)r;
}

size_t wcrtomb(char *s, wchar_t wc, void *ps) {
    (void)ps; return wctomb(s,wc);
}

wchar_t *wmemset(wchar_t *s, wchar_t c, size_t n) {
    for(size_t i=0;i<n;i++) s[i]=c;
    return s;
}
wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n) {
    for(size_t i=0;i<n;i++) d[i]=s[i];
    return d;
}
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n) {
    for(size_t i=0;i<n;i++){if(a[i]!=b[i])return(int)a[i]-(int)b[i];} return 0;
}
wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n) {
    if(d<s){for(size_t i=0;i<n;i++)d[i]=s[i];}
    else{for(size_t i=n;i>0;i--)d[i-1]=s[i-1];}
    return d;
}
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n) {
    for(size_t i=0;i<n;i++) if(s[i]==c) return (wchar_t*)&s[i];
    return NULL;
}

long wcstol(const wchar_t *s, wchar_t **endptr, int base) {
    // converti in char e usa strtol
    char buf[64]; int i=0;
    while(s[i]&&i<63){buf[i]=(char)s[i];i++;} buf[i]='\0';
    char *end;
    long r=strtol(buf,&end,base);
    if(endptr)*endptr=(wchar_t*)(s+(end-buf));
    return r;
}

double wcstod(const wchar_t *s, wchar_t **endptr) {
    char buf[64]; int i=0;
    while(s[i]&&i<63){buf[i]=(char)s[i];i++;} buf[i]='\0';
    char *end;
    double r=strtod(buf,&end);
    if(endptr)*endptr=(wchar_t*)(s+(end-buf));
    return r;
}

wchar_t *wcsstr(const wchar_t *h, const wchar_t *n) {
    if(!*n) return (wchar_t*)h;
    size_t nl=wcslen(n);
    while(*h){if(*h==*n&&wcsncmp(h,n,nl)==0)return(wchar_t*)h;h++;}
    return NULL;
}

wchar_t *wcstok(wchar_t *str, const wchar_t *delim, wchar_t **saveptr) {
    if(str)*saveptr=str;
    if(!*saveptr) return NULL;
    while(**saveptr&&wcschr(delim,**saveptr))(*saveptr)++;
    if(!**saveptr) return NULL;
    wchar_t *start=*saveptr;
    while(**saveptr&&!wcschr(delim,**saveptr))(*saveptr)++;
    if(**saveptr){**saveptr=L'\0';(*saveptr)++;}
    return start;
}

size_t wcsrtombs(char *d, const wchar_t **s, size_t n, void *ps) {
    (void)ps; size_t r=wcstombs(d,*s,n); if(d)(*s)+=wcslen(*s); return r;
}
size_t mbsrtowcs(wchar_t *d, const char **s, size_t n, void *ps) {
    (void)ps; size_t r=mbstowcs(d,*s,n); if(d)(*s)+=strlen(*s); return r;
}

int wcscasecmp(const wchar_t *a, const wchar_t *b) {
    while(*a&&*b){
        wchar_t ca=*a<128?(*a>='A'&&*a<='Z'?*a+32:*a):*a;
        wchar_t cb=*b<128?(*b>='A'&&*b<='Z'?*b+32:*b):*b;
        if(ca!=cb)return(int)ca-(int)cb;
        a++;b++;
    }
    return (int)*a-(int)*b;
}

int wprintf(const wchar_t *fmt, ...) {
    // converti fmt a char e usa printf
    char buf[4096]; int i=0;
    while(fmt[i]&&i<4095){buf[i]=(char)fmt[i];i++;} buf[i]='\0';
    va_list ap; va_start(ap,fmt);
    int n=vprintf(buf,ap);
    va_end(ap); return n;
}

int swprintf(wchar_t *s, size_t n, const wchar_t *fmt, ...) {
    char cfmt[4096]; int i=0;
    while(fmt[i]&&i<4095){cfmt[i]=(char)fmt[i];i++;} cfmt[i]='\0';
    char cbuf[4096];
    va_list ap; va_start(ap,fmt);
    int r=vsnprintf(cbuf,(size_t)(n<4096?n:4096),cfmt,ap);
    va_end(ap);
    for(int j=0;cbuf[j]&&(size_t)j<n-1;j++) s[j]=(wchar_t)cbuf[j];
    s[r<(int)n?r:(int)n-1]=L'\0';
    return r;
}

// ══════════════════════════════════════════════════════════════════════════════
// ASSERT
// ══════════════════════════════════════════════════════════════════════════════
void fl_assert_fail(const char *expr, const char *file, int line, const char *func) {
    fprintf(stderr, "Assertion failed: %s\n  at %s:%d in %s\n", expr, file, line, func);
    // Compatto e con file:linea DAVANTI: su schermi piccoli (VBox) la coda
    // del messaggio esce dai bordi, la testa resta sempre leggibile.
    const char *base = file;
    if (base) { for (const char *p = base; *p; p++) if (*p == '/') base = p + 1; }
    else base = "?";
    if (!expr) expr = "?";
    snprintf(fl_abort_msg, sizeof(fl_abort_msg), "ASSERT %s:%d %.180s", base, line, expr);
    kernel_panic(fl_abort_msg, (uint32_t)line, 0);
}

// ══════════════════════════════════════════════════════════════════════════════
// MISC che CPython può chiamare
// ══════════════════════════════════════════════════════════════════════════════
