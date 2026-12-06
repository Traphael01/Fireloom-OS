/* Fire Loom time.h - time functions */
#ifndef _TIME_H
#define _TIME_H

#include <sys/types.h>
#include <sys/time.h>

#ifndef time_t
typedef unsigned long time_t;
#endif

#ifndef clock_t
typedef long clock_t;
#endif

#ifndef _STRUCT_TM_DEFINED
#define _STRUCT_TM_DEFINED
struct tm {
    int tm_sec;
    int tm_min;
    int tm_hour;
    int tm_mday;
    int tm_mon;
    int tm_year;
    int tm_wday;
    int tm_yday;
    int tm_isdst;
    long tm_gmtoff;
    const char *tm_zone;
};
#endif

#define CLOCKS_PER_SEC 1000000

time_t time(time_t *t);
time_t mktime(struct tm *tm);
double difftime(time_t t1, time_t t2);
struct tm *gmtime(const time_t *t);
struct tm *localtime(const time_t *t);
char *ctime(const time_t *t);
char *asctime(const struct tm *tm);
clock_t clock(void);
int nanosleep(const struct timespec *req, struct timespec *rem);

#endif