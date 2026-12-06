// Fire Loom libc_io.c
// Implementa: errno, FILE*, stdin/stdout/stderr, vsnprintf, printf family,
//             fopen/fclose/fread/fwrite/fseek/ftell, open/read/write/close POSIX
// Usa: exfat, malloc, print_char, keyboard_getchar (già nel kernel)

#include "libc/stdio.h"
#include "libc/errno.h"
#include "libc/string.h"
#include "libc/stdlib.h"
#include "libc/fcntl.h"
#include "libc/unistd.h"
#include "libc/dirent.h"
#include "libc/sys/stat.h"
#include "print.h"
#include "keyboard.h"
#include "malloc.h"
#include "exfat.h"
#include "string.h"

extern exfat_mount_t global_exfat;
extern bool          exfat_available;
extern uint32_t      current_dir_cluster;
extern char          current_path[256];

// ─── errno ────────────────────────────────────────────────────────────────────
int errno = 0;

// ─── FILE table ───────────────────────────────────────────────────────────────
static FILE _stdin_f  = {0, _FL_READ  | _FL_STD, 0, 0, "<stdin>",  NULL, -1};
static FILE _stdout_f = {1, _FL_WRITE | _FL_STD, 0, 0, "<stdout>", NULL, -1};
static FILE _stderr_f = {2, _FL_WRITE | _FL_STD, 0, 0, "<stderr>", NULL, -1};

FILE *stdin  = &_stdin_f;
FILE *stdout = &_stdout_f;
FILE *stderr = &_stderr_f;

static FILE  _ftable[MAX_OPEN_FILES];
static bool  _fused[MAX_OPEN_FILES];

static FILE *_falloc(void) {
    for (int i = 3; i < MAX_OPEN_FILES; i++) {
        if (!_fused[i]) {
            _fused[i] = true;
            FILE *f = &_ftable[i];
            memset(f, 0, sizeof(FILE));
            f->fd = i;
            f->unget_char = -1;
            return f;
        }
    }
    errno = EMFILE;
    return NULL;
}

static FILE *_fget(int fd) {
    if (fd == 0) return stdin;
    if (fd == 1) return stdout;
    if (fd == 2) return stderr;
    if (fd < 3 || fd >= MAX_OPEN_FILES || !_fused[fd]) { errno = EBADF; return NULL; }
    return &_ftable[fd];
}

// ══════════════════════════════════════════════════════════════════════════════
// vsnprintf — cuore di tutto il sistema printf
// ══════════════════════════════════════════════════════════════════════════════
typedef struct { char *p; size_t pos; size_t max; } _Buf;

static void _bc(_Buf *b, char c) {
    if (b->pos + 1 < b->max) b->p[b->pos] = c;
    b->pos++;
}

static void _bs(_Buf *b, const char *s, int width, bool left, char pad) {
    int len = 0;
    const char *t = s;
    while (*t++) len++;
    if (!left) for (int i = len; i < width; i++) _bc(b, pad);
    for (int i = 0; i < len; i++) _bc(b, s[i]);
    if (left)  for (int i = len; i < width; i++) _bc(b, ' ');
}

static void _u2s(uint64_t n, char *buf, int base, bool up) {
    const char *lo = "0123456789abcdef";
    const char *hi = "0123456789ABCDEF";
    const char *d  = up ? hi : lo;
    if (n == 0) { buf[0]='0'; buf[1]='\0'; return; }
    char tmp[66]; int i = 0;
    while (n) { tmp[i++] = d[n % base]; n /= base; }
    for (int j = 0; j < i; j++) buf[j] = tmp[i-j-1];
    buf[i] = '\0';
}

static int _isnan(double x)  { return x != x; }
static int _isinf(double x)  { return !_isnan(x) && (x - x != 0.0); }

int vsnprintf(char *str, size_t size, const char *fmt, va_list ap) {
    _Buf b = {str, 0, size ? size : 1};

    for (const char *p = fmt; *p; p++) {
        if (*p != '%') { _bc(&b, *p); continue; }
        p++;

        bool left=0, plus=0, space=0, alt=0, zero=0;
        for (;;) {
            if      (*p=='-') { left=1;  p++; }
            else if (*p=='+') { plus=1;  p++; }
            else if (*p==' ') { space=1; p++; }
            else if (*p=='#') { alt=1;   p++; }
            else if (*p=='0') { zero=1;  p++; }
            else break;
        }

        int width = 0;
        if (*p == '*') { width = va_arg(ap, int); if (width<0){left=1;width=-width;} p++; }
        else while (*p>='0' && *p<='9') width = width*10 + (*p++ - '0');

        int prec = -1;
        if (*p == '.') {
            p++; prec = 0;
            if (*p == '*') { prec = va_arg(ap, int); if (prec<0) prec=-1; p++; }
            else while (*p>='0' && *p<='9') prec = prec*10 + (*p++ - '0');
        }

        int lm = 0;
        if      (*p=='l' && *(p+1)=='l') { lm=2; p+=2; }
        else if (*p=='l')                { lm=1; p++;   }
        else if (*p=='h' && *(p+1)=='h') { lm=3; p+=2; }
        else if (*p=='h')                { lm=3; p++;   }
        else if (*p=='z')                { lm=4; p++;   }
        else if (*p=='j')                { lm=2; p++;   }
        else if (*p=='t')                { lm=5; p++;   }
        else if (*p=='L')                { lm=2; p++;   }

        char tmp[128], out[256];
        char pad = (zero && !left) ? '0' : ' ';

        switch (*p) {
        case 'd': case 'i': {
            int64_t v;
            if (lm==2)      v = va_arg(ap, long long);
            else if (lm==1) v = va_arg(ap, long);
            else if (lm==4) v = (int64_t)va_arg(ap, size_t);
            else if (lm==5) v = (int64_t)va_arg(ap, long);
            else            v = va_arg(ap, int);
            bool neg = v < 0;
            uint64_t uv = neg ? (uint64_t)(-v) : (uint64_t)v;
            _u2s(uv, tmp, 10, 0);
            int nlen = 0; while(tmp[nlen]) nlen++;
            int oi = 0;
            if (neg)        out[oi++] = '-';
            else if (plus)  out[oi++] = '+';
            else if (space) out[oi++] = ' ';
            for (int i = nlen; i < prec; i++) out[oi++] = '0';
            for (int i = 0; tmp[i]; i++) out[oi++] = tmp[i];
            out[oi] = '\0';
            _bs(&b, out, width, left, pad);
            break;
        }
        case 'u': {
            uint64_t v;
            if (lm==2)      v = va_arg(ap, unsigned long long);
            else if (lm==1) v = va_arg(ap, unsigned long);
            else if (lm==4) v = (uint64_t)va_arg(ap, size_t);
            else            v = (uint64_t)va_arg(ap, unsigned int);
            _u2s(v, tmp, 10, 0);
            int oi=0, nlen=0; while(tmp[nlen]) nlen++;
            for (int i=nlen; i<prec; i++) out[oi++]='0';
            for (int i=0; tmp[i]; i++) out[oi++]=tmp[i];
            out[oi]='\0';
            _bs(&b, out, width, left, pad);
            break;
        }
        case 'x': case 'X': {
            uint64_t v;
            if (lm==2)      v = va_arg(ap, unsigned long long);
            else if (lm==1) v = va_arg(ap, unsigned long);
            else if (lm==4) v = (uint64_t)va_arg(ap, size_t);
            else            v = (uint64_t)va_arg(ap, unsigned int);
            bool up = (*p == 'X');
            _u2s(v, tmp, 16, up);
            int oi = 0;
            if (alt && v != 0) { out[oi++]='0'; out[oi++]=up?'X':'x'; }
            int nlen=0; while(tmp[nlen]) nlen++;
            for (int i=nlen; i<prec; i++) out[oi++]='0';
            for (int i=0; tmp[i]; i++) out[oi++]=tmp[i];
            out[oi]='\0';
            _bs(&b, out, width, left, pad);
            break;
        }
        case 'o': {
            uint64_t v;
            if (lm==2)      v = va_arg(ap, unsigned long long);
            else if (lm==1) v = va_arg(ap, unsigned long);
            else            v = (uint64_t)va_arg(ap, unsigned int);
            _u2s(v, tmp, 8, 0);
            int oi=0;
            if (alt && v!=0) out[oi++]='0';
            for (int i=0; tmp[i]; i++) out[oi++]=tmp[i];
            out[oi]='\0';
            _bs(&b, out, width, left, pad);
            break;
        }
        case 'p': {
            uint64_t v = (uint64_t)(uintptr_t)va_arg(ap, void *);
            _u2s(v, tmp, 16, 0);
            out[0]='0'; out[1]='x';
            int oi=2, nlen=0; while(tmp[nlen]) nlen++;
            for (int i=nlen; i<16; i++) out[oi++]='0';
            for (int i=0; tmp[i]; i++) out[oi++]=tmp[i];
            out[oi]='\0';
            _bs(&b, out, width, left, ' ');
            break;
        }
        case 'c': {
            char c = (char)va_arg(ap, int);
            out[0]=c; out[1]='\0';
            _bs(&b, out, width, left, ' ');
            break;
        }
        case 's': {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            if (prec >= 0) {
                int l=0; while(s[l] && l<prec) l++;
                char stmp[4096]; if(l>4095)l=4095;
                for(int i=0;i<l;i++) stmp[i]=s[i];
                stmp[l]='\0';
                _bs(&b, stmp, width, left, ' ');
            } else {
                _bs(&b, s, width, left, ' ');
            }
            break;
        }
        case 'f': case 'F': {
            double v = va_arg(ap, double);
            if (prec < 0) prec = 6;
            int oi = 0;
            if (_isnan(v)) { const char *n=(*p=='f')?"nan":"NAN"; while(*n) out[oi++]=*n++; }
            else if (_isinf(v)) {
                if (v<0) out[oi++]='-'; else if(plus) out[oi++]='+';
                const char *n=(*p=='f')?"inf":"INF"; while(*n) out[oi++]=*n++;
            } else {
                if (v<0) { out[oi++]='-'; v=-v; } else if(plus) out[oi++]='+'; else if(space) out[oi++]=' ';
                uint64_t ip = (uint64_t)v;
                double   fp = v - (double)ip;
                _u2s(ip, tmp, 10, 0);
                for(int i=0;tmp[i];i++) out[oi++]=tmp[i];
                if (prec > 0) {
                    out[oi++]='.';
                    for (int i=0;i<prec;i++) { fp*=10; int d=(int)fp; out[oi++]='0'+d; fp-=d; }
                } else if (alt) out[oi++]='.';
            }
            out[oi]='\0';
            _bs(&b, out, width, left, pad);
            break;
        }
        case 'e': case 'E': {
            double v = va_arg(ap, double);
            if (prec < 0) prec = 6;
            int oi=0;
            if (_isnan(v)) { const char *n="nan"; while(*n) out[oi++]=*n++; }
            else if (_isinf(v)) {
                if(v<0) out[oi++]='-';
                const char *n="inf"; while(*n) out[oi++]=*n++;
            } else {
                if(v<0){out[oi++]='-';v=-v;}else if(plus)out[oi++]='+';
                int exp=0;
                if(v!=0.0){while(v>=10.0){v/=10.0;exp++;}while(v>0.0&&v<1.0){v*=10.0;exp--;}}
                int d=(int)v; out[oi++]='0'+d;
                double fp=v-d;
                if(prec>0){out[oi++]='.';for(int i=0;i<prec;i++){fp*=10;int dd=(int)fp;out[oi++]='0'+dd;fp-=dd;}}
                out[oi++]=(*p=='e')?'e':'E';
                out[oi++]=exp>=0?'+':'-'; if(exp<0)exp=-exp;
                if(exp<10)out[oi++]='0';
                _u2s((uint64_t)exp, tmp, 10, 0);
                for(int i=0;tmp[i];i++) out[oi++]=tmp[i];
            }
            out[oi]='\0';
            _bs(&b, out, width, left, pad);
            break;
        }
        case 'g': case 'G': {
            double v = va_arg(ap, double);
            if (prec < 0) prec = 6;
            if (prec == 0) prec = 1;
            int exp=0; double av=v<0?-v:v;
            if(av!=0.0){double t=av;while(t>=10.0){t/=10.0;exp++;}while(t>0.0&&t<1.0){t*=10.0;exp--;}}
            if(exp>=-4 && exp<prec){
                int dp=prec-1-exp; if(dp<0)dp=0;
                int oi=0;
                if(v<0){out[oi++]='-';v=-v;}else if(plus)out[oi++]='+';
                uint64_t ip=(uint64_t)v; double fp=v-(double)ip;
                _u2s(ip,tmp,10,0); for(int i=0;tmp[i];i++) out[oi++]=tmp[i];
                if(dp>0){out[oi++]='.';for(int i=0;i<dp;i++){fp*=10;int d=(int)fp;out[oi++]='0'+d;fp-=d;}}
                out[oi]='\0';
            } else {
                int dp=prec-1; if(dp<0)dp=0;
                int oi=0;
                if(v<0){out[oi++]='-';v=-v;}else if(plus)out[oi++]='+';
                if(v!=0.0){while(v>=10.0){v/=10.0;exp++;}while(v>0.0&&v<1.0){v*=10.0;exp--;}}
                int d2=(int)v; out[oi++]='0'+d2; double fp=v-d2;
                if(dp>0){out[oi++]='.';for(int i=0;i<dp;i++){fp*=10;int dd=(int)fp;out[oi++]='0'+dd;fp-=dd;}}
                out[oi++]=(*p=='g')?'e':'E';
                out[oi++]=exp>=0?'+':'-'; if(exp<0)exp=-exp;
                if(exp<10)out[oi++]='0';
                _u2s((uint64_t)exp,tmp,10,0); for(int i=0;tmp[i];i++) out[oi++]=tmp[i];
                out[oi]='\0';
            }
            _bs(&b, out, width, left, pad);
            break;
        }
        case 'a': case 'A': {
            double v = va_arg(ap, double);
            int oi=0;
            if(v<0){out[oi++]='-';v=-v;}
            out[oi++]='0'; out[oi++]=(*p=='a')?'x':'X';
            _u2s((uint64_t)v, tmp, 16, *p=='A');
            for(int i=0;tmp[i];i++) out[oi++]=tmp[i];
            out[oi]='\0';
            _bs(&b, out, width, left, pad);
            break;
        }
        case 'n': {
            int *np = va_arg(ap, int *);
            if (np) *np = (int)b.pos;
            break;
        }
        case '%': _bc(&b, '%'); break;
        default:  _bc(&b, '%'); _bc(&b, *p); break;
        }
    }
    if (size > 0) b.p[b.pos < size ? b.pos : size-1] = '\0';
    return (int)b.pos;
}

int vsprintf(char *str, const char *fmt, va_list ap) {
    return vsnprintf(str, (size_t)0x7FFFFFFF, fmt, ap);
}

int vprintf(const char *fmt, va_list ap) {
    return vfprintf(stdout, fmt, ap);
}

int vfprintf(FILE *stream, const char *fmt, va_list ap) {
    char buf[4096];
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    fwrite(buf, 1, (size_t)(n < (int)sizeof(buf)-1 ? n : (int)sizeof(buf)-1), stream);
    return n;
}

int printf(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = vprintf(fmt, ap);
    va_end(ap); return n;
}

int fprintf(FILE *stream, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = vfprintf(stream, fmt, ap);
    va_end(ap); return n;
}

int sprintf(char *str, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = vsprintf(str, fmt, ap);
    va_end(ap); return n;
}

int snprintf(char *str, size_t size, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(str, size, fmt, ap);
    va_end(ap); return n;
}

int asprintf(char **strp, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    va_list ap2; __builtin_va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap2);
    va_end(ap2);
    *strp = (char*)malloc(n+1);
    if (!*strp) { va_end(ap); return -1; }
    vsprintf(*strp, fmt, ap);
    va_end(ap); return n;
}

int vasprintf(char **strp, const char *fmt, va_list ap) {
    va_list ap2; __builtin_va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap2);
    va_end(ap2);
    *strp = (char*)malloc(n+1);
    if (!*strp) return -1;
    vsprintf(*strp, fmt, ap);
    return n;
}

// ══════════════════════════════════════════════════════════════════════════════
// sscanf / vsscanf
// ══════════════════════════════════════════════════════════════════════════════
int vsscanf(const char *str, const char *fmt, va_list ap) {
    int matched = 0;
    const char *s = str;

    for (const char *f = fmt; *f && *s; f++) {
        if (*f == '%') {
            f++;
            int width = 0;
            while (*f>='0' && *f<='9') width=width*10+(*f++)-'0';
            int lm=0;
            if(*f=='l'&&*(f+1)=='l'){lm=2;f+=2;}
            else if(*f=='l'){lm=1;f++;}
            else if(*f=='h'){lm=3;f++;}
            else if(*f=='z'){lm=4;f++;}

            switch (*f) {
            case 'd': case 'i': {
                while (*s==' '||*s=='\t') s++;
                long long v=0; int neg=0;
                if(*s=='-'){neg=1;s++;} else if(*s=='+') s++;
                if(*f=='i' && *s=='0') {
                    s++;
                    if(*s=='x'||*s=='X'){s++;while((*s>='0'&&*s<='9')||(*s>='a'&&*s<='f')||(*s>='A'&&*s<='F')){int d=(*s>='a')?*s-'a'+10:(*s>='A')?*s-'A'+10:*s-'0';v=v*16+d;s++;}}
                    else {while(*s>='0'&&*s<='7'){v=v*8+(*s-'0');s++;}}
                } else { while(*s>='0'&&*s<='9'){v=v*10+(*s-'0');s++;} }
                if(neg) v=-v;
                if(lm==2) *va_arg(ap,long long*)=v;
                else if(lm==1) *va_arg(ap,long*)=(long)v;
                else *va_arg(ap,int*)=(int)v;
                matched++;
                break;
            }
            case 'u': {
                while(*s==' '||*s=='\t') s++;
                unsigned long long v=0;
                while(*s>='0'&&*s<='9'){v=v*10+(*s-'0');s++;}
                if(lm==2)*va_arg(ap,unsigned long long*)=v;
                else if(lm==1)*va_arg(ap,unsigned long*)=(unsigned long)v;
                else *va_arg(ap,unsigned int*)=(unsigned int)v;
                matched++;
                break;
            }
            case 'x': case 'X': {
                while(*s==' '||*s=='\t') s++;
                unsigned long long v=0;
                if(*s=='0'&&(*(s+1)=='x'||*(s+1)=='X')) s+=2;
                while((*s>='0'&&*s<='9')||(*s>='a'&&*s<='f')||(*s>='A'&&*s<='F')){
                    int d=(*s>='a')?*s-'a'+10:(*s>='A')?*s-'A'+10:*s-'0';
                    v=v*16+d; s++;
                }
                if(lm==2)*va_arg(ap,unsigned long long*)=v;
                else if(lm==1)*va_arg(ap,unsigned long*)=(unsigned long)v;
                else *va_arg(ap,unsigned int*)=(unsigned int)v;
                matched++;
                break;
            }
            case 'f': case 'e': case 'g': {
                while(*s==' '||*s=='\t') s++;
                char *end;
                extern double strtod(const char*, char**);
                double v = strtod(s, &end);
                s = end;
                if(lm==2) *va_arg(ap,double*)=v;
                else *va_arg(ap,float*)=(float)v;
                matched++;
                break;
            }
            case 's': {
                while(*s==' '||*s=='\t') s++;
                char *dst = va_arg(ap, char*);
                int n = 0;
                while(*s && *s!=' ' && *s!='\t' && *s!='\n' && (!width||n<width)) {
                    *dst++ = *s++; n++;
                }
                *dst = '\0';
                matched++;
                break;
            }
            case 'c': {
                char *dst = va_arg(ap, char*);
                int n = width ? width : 1;
                for(int i=0;i<n&&*s;i++) *dst++=*s++;
                matched++;
                break;
            }
            case '[': {
                f++;
                bool negate = (*f=='^'); if(negate) f++;
                char accept[256]={0};
                while(*f && *f!=']'){ accept[(unsigned char)*f]=1; f++; }
                char *dst = va_arg(ap, char*);
                int n=0;
                while(*s && accept[(unsigned char)*s]!=negate && (!width||n<width)){*dst++=*s++;n++;}
                *dst='\0';
                if(n>0) matched++;
                break;
            }
            case 'n': {
                *va_arg(ap,int*) = (int)(s-str);
                break;
            }
            case '%': if(*s=='%') s++; break;
            default: break;
            }
        } else if (*f == ' ') {
            while (*s==' '||*s=='\t'||*s=='\n'||*s=='\r') s++;
        } else {
            if (*s == *f) s++;
            else break;
        }
    }
    return matched;
}

int sscanf(const char *str, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = vsscanf(str, fmt, ap);
    va_end(ap); return n;
}

int fscanf(FILE *stream, const char *fmt, ...) {
    char buf[4096]; int i=0;
    int c;
    while (i < (int)sizeof(buf)-1 && (c=fgetc(stream)) != EOF && c != '\n')
        buf[i++] = (char)c;
    buf[i] = '\0';
    va_list ap; va_start(ap, fmt);
    int n = vsscanf(buf, fmt, ap);
    va_end(ap); return n;
}

int scanf(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    // leggi riga da stdin poi sscanf
    char buf[4096]; int i=0; int c;
    while (i<(int)sizeof(buf)-1 && (c=fgetc(stdin))!=EOF && c!='\n')
        buf[i++]=(char)c;
    buf[i]='\0';
    int n = vsscanf(buf, fmt, ap);
    va_end(ap); return n;
}

// ══════════════════════════════════════════════════════════════════════════════
// fopen / fclose / fread / fwrite / fseek / ftell
// ══════════════════════════════════════════════════════════════════════════════
static bool _resolve(const char *path, uint32_t *dir_cl, char *fname) {
    if (!exfat_available) { errno = ENODEV; return false; }
    bool absolute = path[0] == '/';
    const char *p = absolute ? path + 1 : path;
    uint32_t start_cluster = absolute
        ? global_exfat.boot.root_dir_cluster
        : current_dir_cluster;
    return exfat_resolve_path(&global_exfat, start_cluster, p, dir_cl, fname, 256);
}

FILE *fopen(const char *path, const char *mode) {
    if (!path || !mode) { errno = EINVAL; return NULL; }

    uint32_t flags = 0;
    bool trunc_file = false;
    bool create_new = false;

    char m = mode[0];
    bool plus = (mode[1]=='+' || mode[2]=='+');
    if      (m=='r') { flags = plus ? _FL_READ|_FL_WRITE : _FL_READ; }
    else if (m=='w') { flags = plus ? _FL_READ|_FL_WRITE : _FL_WRITE; trunc_file=true; create_new=true; }
    else if (m=='a') { flags = plus ? _FL_READ|_FL_WRITE|_FL_APPEND : _FL_WRITE|_FL_APPEND; create_new=true; }
    else { errno = EINVAL; return NULL; }

    uint32_t dir_cl; char fname[256];
    if (!_resolve(path, &dir_cl, fname)) { errno = ENOENT; return NULL; }

    exfat_file_info_t info;
    bool exists = exfat_find_in(&global_exfat, dir_cl, fname, &info);

    if (!exists && !create_new) { errno = ENOENT; return NULL; }

    FILE *f = _falloc();
    if (!f) return NULL;

    memset(f->name, 0, sizeof(f->name));
    int pi=0; while(path[pi] && pi<255){f->name[pi]=path[pi];pi++;} f->name[pi]='\0';
    f->flags = flags;
    f->unget_char = -1;

    if (exists && !trunc_file) {
        f->size = (size_t)info.size;
        if (f->size > 0) {
            f->data = (uint8_t*)malloc(f->size + 1);
            if (!f->data) { _fused[f->fd]=false; errno=ENOMEM; return NULL; }
            int rd = exfat_read_file(&global_exfat, &info, f->data, (uint32_t)f->size);
            if (rd < 0) { free(f->data); _fused[f->fd]=false; errno=EIO; return NULL; }
            f->data[f->size] = '\0';
        }
        f->pos = (flags & _FL_APPEND) ? f->size : 0;
    } else {
        f->data = NULL;
        f->size = 0;
        f->pos  = 0;
        if (exists && trunc_file)
            exfat_delete_file_in(&global_exfat, dir_cl, fname);
    }

    return f;
}

FILE *fdopen(int fd, const char *mode) { (void)mode; return _fget(fd); }

FILE *freopen(const char *path, const char *mode, FILE *stream) {
    fclose(stream);
    return fopen(path, mode);
}

int fclose(FILE *stream) {
    if (!stream) { errno=EBADF; return EOF; }
    if (stream == stdin || stream == stdout || stream == stderr) return 0;

    if ((stream->flags & _FL_WRITE) && stream->data && stream->size > 0) {
        uint32_t dir_cl; char fname[256];
        if (_resolve(stream->name, &dir_cl, fname)) {
            if (!exfat_write_file_in(&global_exfat, dir_cl, fname,
                                     stream->data, (uint32_t)stream->size)) {
                // Prima ritornava sempre 0 ("successo") anche a disco pieno
                // o I/O fallito: i dati erano persi in silenzio.
                errno = EIO;
                if (stream->data) { free(stream->data); stream->data = NULL; }
                _fused[stream->fd] = false;
                return EOF;
            }
        }
    }
    if (stream->data) { free(stream->data); stream->data = NULL; }
    _fused[stream->fd] = false;
    return 0;
}

int fflush(FILE *stream) {
    if (!stream) return 0;
    if (!(stream->flags & _FL_WRITE)) return 0;
    if (stream == stdout || stream == stderr) return 0;
    if (stream->data && stream->size > 0) {
        uint32_t dir_cl; char fname[256];
        if (_resolve(stream->name, &dir_cl, fname)) {
            if (!exfat_write_file_in(&global_exfat, dir_cl, fname,
                                     stream->data, (uint32_t)stream->size)) {
                errno = EIO;
                return EOF;
            }
        }
    }
    return 0;
}

size_t fread(void *ptr, size_t sz, size_t nmemb, FILE *stream) {
    if (!stream || !ptr || sz==0 || nmemb==0) return 0;
    if (stream == stdin) {
        char *dst = (char*)ptr;
        size_t total = sz * nmemb;
        size_t i = 0;
        while (i < total) {
            char c = keyboard_getchar();
            print_char(c);
            dst[i++] = c;
            if (c == '\n') break;
        }
        return i / sz;
    }
    if (stream->flags & _FL_STD) return 0;
    if (!stream->data) { stream->flags |= _FL_EOF; return 0; }
    size_t total = sz * nmemb;
    size_t avail = stream->size - stream->pos;
    if (avail == 0) { stream->flags |= _FL_EOF; return 0; }
    if (total > avail) total = avail;
    memcpy(ptr, stream->data + stream->pos, total);
    stream->pos += total;
    if (stream->pos >= stream->size) stream->flags |= _FL_EOF;
    return total / sz;
}

size_t fwrite(const void *ptr, size_t sz, size_t nmemb, FILE *stream) {
    if (!stream || !ptr || sz==0 || nmemb==0) return 0;
    size_t total = sz * nmemb;

    if (stream == stdout || stream == stderr) {
        const char *s = (const char*)ptr;
        for (size_t i = 0; i < total; i++) print_char(s[i]);
        return nmemb;
    }
    if (!(stream->flags & _FL_WRITE)) { errno=EBADF; return 0; }

    size_t new_pos = stream->pos + total;
    if (new_pos > stream->size) {
        uint8_t *nb = (uint8_t*)realloc(stream->data, new_pos + 1);
        if (!nb) { stream->flags |= _FL_ERROR; errno=ENOMEM; return 0; }
        stream->data = nb;
        stream->size = new_pos;
        stream->data[stream->size] = '\0';
    }
    memcpy(stream->data + stream->pos, ptr, total);
    stream->pos = new_pos;
    if (stream->pos > stream->size) stream->size = stream->pos;
    return nmemb;
}

int fseek(FILE *stream, long offset, int whence) {
    if (!stream) { errno=EBADF; return -1; }
    if (stream->flags & _FL_STD) return -1;
    long new_pos;
    if      (whence==SEEK_SET) new_pos = offset;
    else if (whence==SEEK_CUR) new_pos = (long)stream->pos + offset;
    else if (whence==SEEK_END) new_pos = (long)stream->size + offset;
    else { errno=EINVAL; return -1; }
    if (new_pos < 0) { errno=EINVAL; return -1; }
    stream->pos = (size_t)new_pos;
    stream->flags &= ~_FL_EOF;
    return 0;
}

int fseeko(FILE *stream, long offset, int whence) { return fseek(stream,offset,whence); }
long ftell(FILE *stream) { if (!stream) { errno=EBADF; return -1; } return (long)stream->pos; }
long ftello(FILE *stream) { return ftell(stream); }
void rewind(FILE *stream) { if(stream){ stream->pos=0; stream->flags&=~(_FL_EOF|_FL_ERROR); } }
int feof(FILE *stream)   { return stream ? (stream->flags & _FL_EOF)   ? 1 : 0 : 1; }
int ferror(FILE *stream) { return stream ? (stream->flags & _FL_ERROR) ? 1 : 0 : 0; }
void clearerr(FILE *stream) { if(stream) stream->flags &= ~(_FL_EOF|_FL_ERROR); }

int fgetc(FILE *stream) {
    if (!stream) return EOF;
    if (stream->unget_char >= 0) {
        int c = stream->unget_char;
        stream->unget_char = -1;
        return c;
    }
    if (stream == stdin) {
        char c = keyboard_getchar();
        print_char(c);
        return (unsigned char)c;
    }
    if (!stream->data || stream->pos >= stream->size) {
        stream->flags |= _FL_EOF;
        return EOF;
    }
    return (unsigned char)stream->data[stream->pos++];
}

int getc(FILE *stream)  { return fgetc(stream); }
int getchar(void)       { return fgetc(stdin); }

int fputc(int c, FILE *stream) {
    if (!stream) return EOF;
    char ch = (char)c;
    if (fwrite(&ch, 1, 1, stream) == 1) return (unsigned char)c;
    return EOF;
}

int putc(int c, FILE *stream) { return fputc(c, stream); }
int putchar(int c) { return fputc(c, stdout); }

int puts(const char *s) {
    if (fputs(s, stdout) == EOF) return EOF;
    return fputc('\n', stdout);
}

char *fgets(char *s, int size, FILE *stream) {
    if (!s || size <= 0 || !stream) return NULL;
    int i = 0;
    while (i < size-1) {
        int c = fgetc(stream);
        if (c == EOF) { if(i==0) return NULL; break; }
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    s[i] = '\0';
    return (i > 0) ? s : NULL;
}

int fputs(const char *s, FILE *stream) {
    if (!s || !stream) return EOF;
    size_t l = strlen(s);
    if (fwrite(s, 1, l, stream) != l) return EOF;
    return 0;
}

int ungetc(int c, FILE *stream) {
    if (!stream || c == EOF) return EOF;
    stream->unget_char = c;
    if (stream->pos > 0) stream->pos--;
    stream->flags &= ~_FL_EOF;
    return c;
}

int fileno(FILE *stream) { if (!stream) { errno=EBADF; return -1; } return stream->fd; }
int setvbuf(FILE *s, char *b, int m, size_t sz) { (void)s;(void)b;(void)m;(void)sz; return 0; }
void setbuf(FILE *s, char *b) { (void)s;(void)b; }

void perror(const char *s) {
    extern char *strerror(int);
    if (s && *s) { fputs(s, stderr); fputs(": ", stderr); }
    fputs(strerror(errno), stderr);
    fputc('\n', stderr);
}

ssize_t getline(char **lineptr, size_t *n, FILE *stream) {
    return getdelim(lineptr, n, '\n', stream);
}

ssize_t getdelim(char **lineptr, size_t *n, int delim, FILE *stream) {
    if (!lineptr || !n || !stream) { errno=EINVAL; return -1; }
    if (!*lineptr || *n == 0) {
        *n = 128;
        *lineptr = (char*)malloc(*n);
        if (!*lineptr) { errno=ENOMEM; return -1; }
    }
    size_t pos = 0;
    int c;
    while ((c = fgetc(stream)) != EOF) {
        if (pos + 2 > *n) {
            size_t new_n = *n * 2;
            char *nb = (char*)realloc(*lineptr, new_n);
            if (!nb) { errno=ENOMEM; return -1; }
            *lineptr = nb; *n = new_n;
        }
        (*lineptr)[pos++] = (char)c;
        if (c == delim) break;
    }
    if (pos == 0) return -1;
    (*lineptr)[pos] = '\0';
    return (ssize_t)pos;
}

int remove(const char *path) {
    uint32_t dir_cl; char fname[256];
    if (!_resolve(path, &dir_cl, fname)) { errno=ENOENT; return -1; }
    if (exfat_delete_file_in(&global_exfat, dir_cl, fname)) return 0;
    errno = ENOENT; return -1;
}

int rename(const char *oldpath, const char *newpath) {
    uint32_t dir_cl; char oldfname[256];
    if (!_resolve(oldpath, &dir_cl, oldfname)) { errno=ENOENT; return -1; }
    const char *newname = newpath;
    const char *s = newpath;
    while(*s){if(*s=='/')newname=s+1;s++;}
    if (exfat_rename(&global_exfat, dir_cl, oldfname, newname)) return 0;
    errno=ENOENT; return -1;
}

FILE *tmpfile(void) { return NULL; }
char *tmpnam(char *s) { if(s){s[0]='t';s[1]='m';s[2]='p';s[3]='\0';return s;} return "tmp"; }

// ══════════════════════════════════════════════════════════════════════════════
// POSIX open/close/read/write/lseek
// ══════════════════════════════════════════════════════════════════════════════
int open(const char *path, int flags, ...) {
    const char *mode;
    if      ((flags & O_RDWR) && (flags & O_CREAT)) mode = "w+";
    else if  (flags & O_WRONLY)  mode = (flags & O_APPEND) ? "a" : "w";
    else if  (flags & O_RDWR)    mode = "r+";
    else                         mode = "r";
    FILE *f = fopen(path, mode);
    if (!f) return -1;
    return f->fd;
}

int close(int fd) {
    FILE *f = _fget(fd);
    if (!f) return -1;
    return fclose(f);
}

ssize_t read(int fd, void *buf, size_t count) {
    FILE *f = _fget(fd);
    if (!f) return -1;
    size_t n = fread(buf, 1, count, f);
    if (n == 0 && feof(f)) return 0;
    return (ssize_t)n;
}

ssize_t write(int fd, const void *buf, size_t count) {
    FILE *f = _fget(fd);
    if (!f) return -1;
    return (ssize_t)fwrite(buf, 1, count, f);
}

off_t lseek(int fd, off_t offset, int whence) {
    FILE *f = _fget(fd);
    if (!f) return -1;
    if (fseek(f, (long)offset, whence) != 0) return -1;
    return (off_t)ftell(f);
}

int dup(int fd) {
    FILE *orig = _fget(fd);
    if (!orig) return -1;
    FILE *nf = _falloc();
    if (!nf) return -1;
    int saved_fd = nf->fd;
    *nf = *orig;
    nf->fd = saved_fd;
    return nf->fd;
}

int dup2(int oldfd, int newfd) {
    if (newfd >= MAX_OPEN_FILES || newfd < 0) { errno=EBADF; return -1; }
    if (_fused[newfd]) close(newfd);
    FILE *orig = _fget(oldfd);
    if (!orig) return -1;
    _fused[newfd] = true;
    _ftable[newfd] = *orig;
    _ftable[newfd].fd = newfd;
    return newfd;
}

int isatty(int fd)  { return (fd==0||fd==1||fd==2) ? 1 : 0; }
int pipe(int pfd[2]) { (void)pfd; errno=ENOSYS; return -1; }
int fcntl(int fd, int cmd, ...) { (void)fd;(void)cmd; return 0; }
int creat(const char *path, int mode) { (void)mode; return open(path, O_WRONLY|O_CREAT|O_TRUNC); }

// ── stat ──────────────────────────────────────────────────────────────────────
int stat(const char *path, struct stat *buf) {
    if (!buf) { errno=EINVAL; return -1; }
    uint32_t dir_cl; char fname[256];
    if (!_resolve(path, &dir_cl, fname)) { errno=ENOENT; return -1; }
    exfat_file_info_t info;
    if (!exfat_find_in(&global_exfat, dir_cl, fname, &info)) { errno=ENOENT; return -1; }
    memset(buf, 0, sizeof(*buf));
    buf->st_size   = (off_t)info.size;
    buf->st_mode   = info.is_directory ? (S_IFDIR|0755) : (S_IFREG|0644);
    buf->st_nlink  = 1;
    buf->st_blksize= 512;
    buf->st_blocks = (blkcnt_t)((info.size+511)/512);
    return 0;
}

int lstat(const char *path, struct stat *buf) { return stat(path, buf); }

int fstat(int fd, struct stat *buf) {
    FILE *f = _fget(fd);
    if (!f || !buf) { errno=EBADF; return -1; }
    memset(buf, 0, sizeof(*buf));
    buf->st_size  = (off_t)f->size;
    buf->st_mode  = S_IFREG|0644;
    buf->st_nlink = 1;
    return 0;
}

int chmod(const char *path, mode_t mode)  { (void)path;(void)mode; return 0; }
int fchmod(int fd, mode_t mode)           { (void)fd;(void)mode; return 0; }
mode_t umask(mode_t mask)                 { (void)mask; return 0022; }

int mkdir(const char *path, mode_t mode) {
    (void)mode;
    uint32_t dir_cl; char fname[256];
    if (!_resolve(path, &dir_cl, fname)) { errno=ENOENT; return -1; }
    if (exfat_create_dir_in(&global_exfat, dir_cl, fname)) return 0;
    errno=EEXIST; return -1;
}

int rmdir(const char *path)  { return remove(path); }
int unlink(const char *path) { return remove(path); }

int access(const char *path, int mode) {
    struct stat st;
    if (stat(path, &st) != 0) return -1;
    (void)mode; return 0;
}

int truncate(const char *path, off_t length) {
    FILE *f = fopen(path, "r+");
    if (!f) return -1;
    int r = ftruncate(f->fd, length);
    fclose(f); return r;
}

int ftruncate(int fd, off_t length) {
    FILE *f = _fget(fd);
    if (!f) return -1;
    if ((size_t)length < f->size) {
        f->size = (size_t)length;
        if (f->pos > f->size) f->pos = f->size;
    } else if ((size_t)length > f->size) {
        uint8_t *nb = (uint8_t*)realloc(f->data, (size_t)length+1);
        if (!nb) { errno=ENOMEM; return -1; }
        memset(nb + f->size, 0, (size_t)length - f->size);
        f->data = nb;
        f->size = (size_t)length;
        f->data[f->size] = '\0';
    }
    return 0;
}

int fsync(int fd)     { return fflush(_fget(fd)); }
int fdatasync(int fd) { return fflush(_fget(fd)); }
int symlink(const char *t, const char *l)  { (void)t;(void)l; errno=ENOSYS; return -1; }
ssize_t readlink(const char *p, char *b, size_t n) { (void)p;(void)b;(void)n; errno=EINVAL; return -1; }
int link(const char *o, const char *n) { (void)o;(void)n; errno=ENOSYS; return -1; }

// ── DIR ───────────────────────────────────────────────────────────────────────
DIR *opendir(const char *name) {
    if (!exfat_available) { errno=ENODEV; return NULL; }

    uint32_t dir_cl;

    if (!name || !*name || (name[0]=='/' && name[1]=='\0')) {
        dir_cl = global_exfat.boot.root_dir_cluster;
    } else {
        const char *p = name;
        if (*p == '/') p++;
        dir_cl = global_exfat.boot.root_dir_cluster;
        char buf[4096]; int bi=0;
        while (*p) {
            if (*p=='/') {
                if (bi>0) {
                    buf[bi]='\0';
                    exfat_file_info_t info;
                    if (!exfat_find_in(&global_exfat, dir_cl, buf, &info) || !info.is_directory)
                    { errno=ENOENT; return NULL; }
                    dir_cl = info.first_cluster;
                    bi=0;
                }
            } else { buf[bi++]=*p; }
            p++;
        }
        if (bi>0) {
            buf[bi]='\0';
            exfat_file_info_t info;
            if (!exfat_find_in(&global_exfat, dir_cl, buf, &info)) { errno=ENOENT; return NULL; }
            if (!info.is_directory) { errno=ENOTDIR; return NULL; }
            dir_cl = info.first_cluster;
        }
    }

    DIR *d = (DIR*)malloc(sizeof(DIR));
    if (!d) { errno=ENOMEM; return NULL; }
    memset(d, 0, sizeof(DIR));
    d->cluster = dir_cl;
    d->idx     = 0;

    exfat_file_info_t files[64];
    int cnt = exfat_read_dir(&global_exfat, dir_cl, files, 64);
    d->count = (cnt > 0) ? cnt : 0;

    for (int i = 0; i < d->count; i++) {
        d->entries[i].d_ino  = (unsigned long)(i+1);
        d->entries[i].d_type = files[i].is_directory ? DT_DIR : DT_REG;
        int ni=0;
        while(files[i].name[ni] && ni<255){d->entries[i].d_name[ni]=files[i].name[ni];ni++;}
        d->entries[i].d_name[ni]='\0';
    }

    int nlen=0;
    while(name[nlen]&&nlen<4095){d->path[nlen]=name[nlen];nlen++;}
    d->path[nlen]='\0';
    return d;
}

struct dirent *readdir(DIR *dirp) {
    if (!dirp || dirp->idx >= dirp->count) return NULL;
    return &dirp->entries[dirp->idx++];
}

void rewinddir(DIR *dirp) { if(dirp) dirp->idx=0; }

int closedir(DIR *dirp) {
    if (!dirp) { errno=EBADF; return -1; }
    free(dirp);
    return 0;
}

int dirfd(DIR *dirp) { (void)dirp; return -1; }

int scandir(const char *dirp_path, struct dirent ***namelist,
            int (*sel)(const struct dirent *),
            int (*compar)(const struct dirent **, const struct dirent **)) {
    DIR *d = opendir(dirp_path);
    if (!d) return -1;

    struct dirent **list = NULL;
    int n = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (sel && !sel(ent)) continue;
        struct dirent **nl = (struct dirent**)realloc(list, (n+1)*sizeof(struct dirent*));
        if (!nl) { for(int i=0;i<n;i++) free(list[i]); free(list); closedir(d); return -1; }
        list = nl;
        list[n] = (struct dirent*)malloc(sizeof(struct dirent));
        if (!list[n]) { for(int i=0;i<n;i++) free(list[i]); free(list); closedir(d); return -1; }
        *list[n] = *ent;
        n++;
    }
    closedir(d);

    if (compar) {
        for (int i=0;i<n-1;i++)
            for (int j=0;j<n-1-i;j++)
                if (compar((const struct dirent**)&list[j], (const struct dirent**)&list[j+1])>0) {
                    struct dirent *tmp=list[j]; list[j]=list[j+1]; list[j+1]=tmp;
                }
    }
    *namelist = list;
    return n;
}

int alphasort(const struct dirent **a, const struct dirent **b) {
    return strcmp((*a)->d_name, (*b)->d_name);
}

// ── getcwd / chdir ────────────────────────────────────────────────────────────
char *getcwd(char *buf, size_t size) {
    if (!buf || size==0) { errno=EINVAL; return NULL; }
    size_t len=0; while(current_path[len]) len++;
    if (len+1 > size) { errno=ERANGE; return NULL; }
    for (size_t i=0;i<=len;i++) buf[i]=current_path[i];
    return buf;
}

int chdir(const char *path) {
    if (!exfat_available) { errno=ENODEV; return -1; }
    uint32_t dir_cl; char fname[256];
    if (!_resolve(path, &dir_cl, fname)) { errno=ENOENT; return -1; }
    exfat_file_info_t info;
    if (!exfat_find_in(&global_exfat, dir_cl, fname, &info) || !info.is_directory)
    { errno=ENOTDIR; return -1; }
    current_dir_cluster = info.first_cluster;
    if (path[0]=='/') {
        int i=0; while(path[i]&&i<255){current_path[i]=path[i];i++;} current_path[i]='\0';
    } else {
        size_t l=0; while(current_path[l]) l++;
        if (l>0 && current_path[l-1]!='/') { current_path[l]='/'; l++; }
        int i=0; while(path[i]&&l+i<255){current_path[l+i]=path[i];i++;} current_path[l+i]='\0';
    }
    return 0;
}

char *realpath(const char *path, char *resolved_path) {
    if (!resolved_path) resolved_path=(char*)malloc(4096);
    if (!resolved_path) return NULL;
    if (path[0]=='/') {
        int i=0; while(path[i]&&i<4095){resolved_path[i]=path[i];i++;} resolved_path[i]='\0';
    } else {
        getcwd(resolved_path, 4096);
        size_t l=0; while(resolved_path[l]) l++;
        if (l>0 && resolved_path[l-1]!='/'){resolved_path[l]='/';l++;}
        int i=0; while(path[i]&&l+i<4095){resolved_path[l+i]=path[i];i++;} resolved_path[l+i]='\0';
    }
    return resolved_path;
}
