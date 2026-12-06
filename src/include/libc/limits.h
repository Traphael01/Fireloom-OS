/* Fire Loom limits.h - implementation limits */
#ifndef _LIMITS_H
#define _LIMITS_H

#define CHAR_BIT __CHAR_BIT__
#define SCHAR_MIN (-128)
#define SCHAR_MAX 127
#define UCHAR_MAX 255
#define CHAR_MIN (-128)
#define CHAR_MAX 127
#define MB_LEN_MAX 16

#define SHRT_MIN (-32768)
#define SHRT_MAX 32767
#define USHRT_MAX 65535

#define INT_MIN (-2147483648)
#define INT_MAX 2147483647
#define UINT_MAX 4294967295U

#define LONG_MIN (-9223372036854775808L)
#define LONG_MAX 9223372036854775807L
#define ULONG_MAX 18446744073709551615UL

#define LLONG_MIN (-9223372036854775808LL)
#define LLONG_MAX 9223372036854775807LL
#define ULLONG_MAX 18446744073709551615ULL
#define SSIZE_MAX (__LONG_MAX__ * 2L + 1L)

#define _I8_MIN (-128)
#define _I8_MAX 127
#define _UI8_MAX 255
#define _I16_MIN (-32768)
#define _I16_MAX 32767
#define _UI16_MAX 65535
#define _I32_MIN (-2147483648L)
#define _I32_MAX 2147483647L
#define _UI32_MAX 4294967295UL
#define _I64_MIN (-9223372036854775808LL)
#define _I64_MAX 9223372036854775807LL
#define _UI64_MAX 18446744073709551615ULL

#define _I8_C(v) v
#define _I16_C(v) v
#define _I32_C(v) v
#define _I64_C(v) v
#define _UI8_C(v) v
#define _UI16_C(v) v
#define _UI32_C(v) v
#define _UI64_C(v) v

#endif