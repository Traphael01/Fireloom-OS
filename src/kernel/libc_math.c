// Fire Loom libc_math.c
#include <stdbool.h>
#include "libc/math.h"

#define _FL_PI    3.14159265358979323846
#define _FL_E     2.71828182845904523536
#define _FL_LN2   0.69314718055994530942
#define _FL_LN10  2.30258509299404568402
#define _FL_TINY  1e-300
#define _FL_HUGE  1e+300

static inline int _nan(double x)  { return x!=x; }
static inline int _inf(double x)  { return !_nan(x) && (x-x!=0.0); }

double fabs(double x)  { return __builtin_fabs(x); }
double floor(double x) { return __builtin_floor(x); }
double ceil(double x)  { return __builtin_ceil(x); }
double round(double x) { return __builtin_round(x); }
double trunc(double x) { return __builtin_trunc(x); }
double rint(double x)  { return __builtin_rint(x); }
double nearbyint(double x) { return __builtin_nearbyint(x); }
double sqrt(double x)  { return __builtin_sqrt(x); }
double fma(double x, double y, double z) { return __builtin_fma(x, y, z); }
double fmax(double x, double y) { return __builtin_fmax(x, y); }
double fmin(double x, double y) { return __builtin_fmin(x, y); }

double copysign(double x, double y) {
    unsigned long long bx, by;
    __builtin_memcpy(&bx, &x, 8);
    __builtin_memcpy(&by, &y, 8);
    bx = (bx & 0x7FFFFFFFFFFFFFFFULL) | (by & 0x8000000000000000ULL);
    __builtin_memcpy(&x, &bx, 8);
    return x;
}

double nextafter(double x, double y) {
    if (_nan(x)||_nan(y)) return x+y;
    if (x==y) return y;
    unsigned long long bx; __builtin_memcpy(&bx, &x, 8);
    if (x==0.0) bx = (y>0) ? 1ULL : 0x8000000000000001ULL;
    else if ((x>0) == (y>x)) bx++;
    else bx--;
    __builtin_memcpy(&x, &bx, 8);
    return x;
}

double fdim(double x, double y) { return (x>y) ? x-y : 0.0; }

double scalbn(double x, int n) {
    unsigned long long bx; __builtin_memcpy(&bx, &x, 8);
    int exp = (int)((bx >> 52) & 0x7FF);
    if (exp == 0 || exp == 0x7FF) return x;
    exp += n;
    if (exp >= 0x7FF) {
        unsigned long long i = (bx & 0x8000000000000000ULL) | 0x7FF0000000000000ULL;
        double r; __builtin_memcpy(&r, &i, 8); return r;
    }
    if (exp <= 0) return copysign(0.0, x);
    bx = (bx & 0x800FFFFFFFFFFFFFULL) | ((unsigned long long)exp << 52);
    __builtin_memcpy(&x, &bx, 8);
    return x;
}

double scalbln(double x, long n) {
    int ni = (n > 2000) ? 2000 : (n < -2000) ? -2000 : (int)n;
    return scalbn(x, ni);
}

double exp(double x) {
    if (_nan(x)) return x;
    if (x > 709.78) { unsigned long long i=0x7FF0000000000000ULL; double r; __builtin_memcpy(&r,&i,8); return r; }
    if (x < -745.0) return 0.0;
    double n = floor(x / _FL_LN2 + 0.5);
    double r = x - n * _FL_LN2;
    double term = 1.0, sum = 1.0;
    for (int k = 1; k <= 20; k++) {
        term *= r / k;
        sum  += term;
        if (term < 1e-17 && term > -1e-17) break;
    }
    return scalbn(sum, (int)n);
}

double exp2(double x)  { return exp(x * _FL_LN2); }
double expm1(double x) {
    if (fabs(x) < 1e-5)
        return x*(1.0 + x*(0.5 + x*(1.0/6.0 + x*(1.0/24.0))));
    return exp(x) - 1.0;
}

double log(double x) {
    if (_nan(x)) return x;
    if (x < 0) { unsigned long long i=0x7FF8000000000000ULL; double r; __builtin_memcpy(&r,&i,8); return r; }
    if (x == 0) { unsigned long long i=0xFFF0000000000000ULL; double r; __builtin_memcpy(&r,&i,8); return r; }
    if (_inf(x) && x>0) return x;
    unsigned long long bx; __builtin_memcpy(&bx, &x, 8);
    int e = (int)((bx >> 52) & 0x7FF) - 1023;
    bx = (bx & 0x800FFFFFFFFFFFFFULL) | 0x3FF0000000000000ULL;
    double m; __builtin_memcpy(&m, &bx, 8);
    double t = (m - 1.0) / (m + 1.0);
    double t2 = t*t, s = t, term = t;
    for (int k = 1; k <= 30; k++) {
        term *= t2;
        double add = term / (2*k+1);
        s += add;
        if (add < 1e-17 && add > -1e-17) break;
    }
    return 2.0*s + e * _FL_LN2;
}

double log2(double x)  { return log(x) / _FL_LN2; }
double log10(double x) { return log(x) / _FL_LN10; }
double log1p(double x) {
    if (fabs(x) < 1e-4) return x*(1.0 - x*(0.5 - x*(1.0/3.0 - x*0.25)));
    return log(1.0 + x);
}

double pow(double base, double exp_val) {
    if (_nan(base)||_nan(exp_val)) return base+exp_val;
    if (exp_val == 0.0) return 1.0;
    if (base == 1.0)   return 1.0;
    if (base == 0.0) {
        if (exp_val > 0) return 0.0;
        unsigned long long i=0x7FF0000000000000ULL; double r; __builtin_memcpy(&r,&i,8); return r;
    }
    if (exp_val == floor(exp_val) && fabs(exp_val) < 1e15) {
        long long ie = (long long)exp_val;
        bool neg = ie < 0; if(neg) ie=-ie;
        double r=1.0, b=base;
        while(ie){if(ie&1)r*=b; b*=b; ie>>=1;}
        return neg ? 1.0/r : r;
    }
    if (base < 0) { unsigned long long i=0x7FF8000000000000ULL; double r; __builtin_memcpy(&r,&i,8); return r; }
    return exp(exp_val * log(base));
}

double cbrt(double x) {
    if (x == 0) return 0;
    bool neg = x < 0; if(neg) x=-x;
    double r = exp(log(x) / 3.0);
    r = (2.0*r + x/(r*r)) / 3.0;
    r = (2.0*r + x/(r*r)) / 3.0;
    return neg ? -r : r;
}

static double _sin_core(double x) {
    double x2=x*x, t=x, s=x;
    t*=-x2/6;    s+=t;
    t*=-x2/20;   s+=t;
    t*=-x2/42;   s+=t;
    t*=-x2/72;   s+=t;
    t*=-x2/110;  s+=t;
    t*=-x2/156;  s+=t;
    return s;
}

static double _cos_core(double x) {
    double x2=x*x, s=1.0, t=1.0;
    t*=-x2/2;   s+=t;
    t*=-x2/12;  s+=t;
    t*=-x2/30;  s+=t;
    t*=-x2/56;  s+=t;
    t*=-x2/90;  s+=t;
    t*=-x2/132; s+=t;
    return s;
}

static void _sincos_reduce(double x, double *rx, int *quad) {
    x = fmod(x, 2*_FL_PI);
    if (x < 0) x += 2*_FL_PI;
    *quad = (int)(x / (_FL_PI/2));
    *rx = x - *quad * (_FL_PI/2);
}

double sin(double x) {
    if (_nan(x)||_inf(x)) return x-x;
    double r; int q; _sincos_reduce(x, &r, &q);
    switch(q&3) {
    case 0: return  _sin_core(r);
    case 1: return  _cos_core(r);
    case 2: return -_sin_core(r);
    default: return -_cos_core(r);
    }
}

double cos(double x) {
    if (_nan(x)||_inf(x)) return x-x;
    double r; int q; _sincos_reduce(x, &r, &q);
    switch(q&3) {
    case 0: return  _cos_core(r);
    case 1: return -_sin_core(r);
    case 2: return -_cos_core(r);
    default: return  _sin_core(r);
    }
}

double tan(double x) {
    double s=sin(x), c=cos(x);
    return (c != 0) ? s/c : copysign(_FL_HUGE, s);
}

double atan(double x) {
    bool neg = x < 0; if(neg) x=-x;
    bool inv = x > 1.0; if(inv) x = 1.0/x;
    double x2=x*x, t=x, s=x;
    for (int k=1; k<=30; k++) {
        t *= -x2;
        double add = t/(2*k+1);
        s += add;
        if (fabs(add) < 1e-17) break;
    }
    if (inv) s = _FL_PI/2 - s;
    return neg ? -s : s;
}

double atan2(double y, double x) {
    if (x == 0) {
        if (y == 0) return 0;
        return y > 0 ? _FL_PI/2 : -_FL_PI/2;
    }
    double a = atan(y/x);
    if (x < 0) a += (y >= 0) ? _FL_PI : -_FL_PI;
    return a;
}

double asin(double x) {
    if (x > 1||x < -1) { unsigned long long i=0x7FF8000000000000ULL; double r; __builtin_memcpy(&r,&i,8); return r; }
    if (x ==  1) return  _FL_PI/2;
    if (x == -1) return -_FL_PI/2;
    return atan(x / sqrt(1.0 - x*x));
}

double acos(double x) {
    if (x > 1||x < -1) { unsigned long long i=0x7FF8000000000000ULL; double r; __builtin_memcpy(&r,&i,8); return r; }
    return _FL_PI/2 - asin(x);
}

double sinh(double x) {
    if (fabs(x) < 1e-6) return x;
    double ex = exp(x);
    return (ex - 1.0/ex) * 0.5;
}

double cosh(double x) {
    double ex = exp(x);
    return (ex + 1.0/ex) * 0.5;
}

double tanh(double x) {
    if (fabs(x) > 20) return x > 0 ? 1.0 : -1.0;
    double e2x = exp(2*x);
    return (e2x-1.0)/(e2x+1.0);
}

double asinh(double x) { return log(x + sqrt(x*x + 1.0)); }

double acosh(double x) {
    if (x < 1) { unsigned long long i=0x7FF8000000000000ULL; double r; __builtin_memcpy(&r,&i,8); return r; }
    return log(x + sqrt(x*x - 1.0));
}

double atanh(double x) {
    if (fabs(x) >= 1) { unsigned long long i=0x7FF0000000000000ULL; double r; __builtin_memcpy(&r,&i,8); return r; }
    return 0.5 * log((1.0+x)/(1.0-x));
}

double hypot(double x, double y) {
    x = fabs(x); y = fabs(y);
    if (x == 0) return y;
    if (y == 0) return x;
    if (x > y) { double t=y/x; return x*sqrt(1.0+t*t); }
    else        { double t=x/y; return y*sqrt(1.0+t*t); }
}

double fmod(double x, double y) {
    if (y == 0) return copysign(0.0, x);
    return x - trunc(x/y)*y;
}

double remainder(double x, double y) {
    if (y == 0) return copysign(0.0, x);
    return x - round(x/y)*y;
}

double remquo(double x, double y, int *quo) {
    if (quo) *quo = (y!=0) ? (int)round(x/y) : 0;
    return remainder(x, y);
}

double modf(double x, double *iptr) {
    double ip = trunc(x);
    if (iptr) *iptr = ip;
    return x - ip;
}

double frexp(double x, int *exp_out) {
    if (x == 0 || _nan(x) || _inf(x)) { if(exp_out)*exp_out=0; return x; }
    unsigned long long bx; __builtin_memcpy(&bx, &x, 8);
    *exp_out = (int)((bx >> 52) & 0x7FF) - 1022;
    bx = (bx & 0x800FFFFFFFFFFFFFULL) | 0x3FE0000000000000ULL;
    __builtin_memcpy(&x, &bx, 8);
    return x;
}

double ldexp(double x, int exp_val) { return scalbn(x, exp_val); }

int ilogb(double x) {
    if (x==0) return -2147483647-1;
    unsigned long long bx; __builtin_memcpy(&bx, &x, 8);
    int e = (int)((bx>>52)&0x7FF);
    return e ? e-1023 : -1022;
}

double logb(double x) { return (double)ilogb(x); }

double erf(double x) {
    double t = 1.0/(1.0 + 0.3275911*fabs(x));
    double y = 1.0 - (((((1.061405429*t - 1.453152027)*t) + 1.421413741)*t
                        - 0.284496736)*t + 0.254829592)*t*exp(-x*x);
    return copysign(y, x);
}

double erfc(double x) { return 1.0 - erf(x); }

double lgamma(double x) {
    if (x < 0.5) return log(_FL_PI/sin(_FL_PI*x)) - lgamma(1.0-x);
    x -= 1.0;
    static const double c[] = {
        0.99999999999980993, 676.5203681218851, -1259.1392167224028,
        771.32342877765313, -176.61502916214059, 12.507343278686905,
        -0.13857109526572012, 9.9843695780195716e-6, 1.5056327351493116e-7
    };
    double a = c[0];
    double t = x + 7.5;
    for (int i=1; i<9; i++) a += c[i]/(x+i);
    return log(2.506628274631000502502)*log(t) - t + log(a);
}

double tgamma(double x) {
    if (x < 0.5) return _FL_PI / (sin(_FL_PI*x) * tgamma(1.0-x));
    return exp(lgamma(x));
}

double j0(double x) {
    if (fabs(x) < 8.0) {
        double y=x*x;
        return (57568490574.0+y*(-13362590354.0+y*(651619640.7+y*(-11214424.18+y*(77392.33017+y*(-184.9052456)))))) /
               (57568490411.0+y*(1029532985.0+y*(9494680.718+y*(59272.64853+y*(267.8532712+y)))));
    }
    double ax=fabs(x), z=8.0/ax, y=z*z, xx=ax-0.785398164;
    double p1=1.0+y*(-0.1098628627e-2+y*(0.2734510407e-4+y*(-0.2073370639e-5+y*0.2093887211e-6)));
    double q1=-0.1562499995e-1+y*(0.1430488765e-3+y*(-0.6911147651e-5+y*(0.7621095161e-6-y*0.934935152e-7)));
    return sqrt(0.636619772/ax)*(cos(xx)*p1-z*sin(xx)*q1);
}

double j1(double x) { return sin(x)/x - cos(x); }

int __fpclassify(double x) {
    unsigned long long bits; __builtin_memcpy(&bits, &x, 8);
    unsigned int exp  = (bits >> 52) & 0x7FF;
    unsigned long long mant = bits & 0x000FFFFFFFFFFFFFULL;
    if      (exp==0x7FF && mant!=0) return 0; // NAN
    else if (exp==0x7FF && mant==0) return 1; // INF
    else if (exp==0)                return mant ? 3 : 2; // SUBNORMAL/ZERO
    else                            return 4; // NORMAL
}

int __fpclassifyf(float x) {
    unsigned int bits; __builtin_memcpy(&bits, &x, 4);
    unsigned int exp  = (bits>>23)&0xFF;
    unsigned int mant = bits&0x7FFFFF;
    if      (exp==0xFF&&mant) return 0;
    else if (exp==0xFF)       return 1;
    else if (exp==0)          return mant?3:2;
    else                      return 4;
}

// ── float wrappers ────────────────────────────────────────────────────────────
float fabsf(float x)  { return (float)fabs(x);  }
float floorf(float x) { return (float)floor(x); }
float ceilf(float x)  { return (float)ceil(x);  }
float roundf(float x) { return (float)round(x); }
float truncf(float x) { return (float)trunc(x); }
float rintf(float x)  { return (float)rint(x);  }
float sqrtf(float x)  { return (float)sqrt(x);  }
float cbrtf(float x)  { return (float)cbrt(x);  }
float powf(float x, float y)  { return (float)pow(x, y);   }
float expf(float x)   { return (float)exp(x);   }
float exp2f(float x)  { return (float)exp2(x);  }
float expm1f(float x) { return (float)expm1(x); }
float logf(float x)   { return (float)log(x);   }
float log2f(float x)  { return (float)log2(x);  }
float log10f(float x) { return (float)log10(x); }
float log1pf(float x) { return (float)log1p(x); }
float sinf(float x)   { return (float)sin(x);   }
float cosf(float x)   { return (float)cos(x);   }
float tanf(float x)   { return (float)tan(x);   }
float asinf(float x)  { return (float)asin(x);  }
float acosf(float x)  { return (float)acos(x);  }
float atanf(float x)  { return (float)atan(x);  }
float atan2f(float y, float x) { return (float)atan2(y, x); }
float sinhf(float x)  { return (float)sinh(x);  }
float coshf(float x)  { return (float)cosh(x);  }
float tanhf(float x)  { return (float)tanh(x);  }
float fmodf(float x, float y)  { return (float)fmod(x, y);  }
float hypotf(float x, float y) { return (float)hypot(x, y); }
float copysignf(float x, float y) { return (float)copysign(x, y); }
float fmaxf(float x, float y)  { return (float)fmax(x, y);  }
float fminf(float x, float y)  { return (float)fmin(x, y);  }

// NaN silenzioso (serve a MicroPython con float: parsenum "nan").
double nan(const char *tag)
{
    (void)tag;
    unsigned long long u = 0x7FF8000000000000ULL;
    double r;
    __builtin_memcpy(&r, &u, 8);
    return r;
}
float nanf(const char *tag)
{
    (void)tag;
    return (float)nan(tag);
}
