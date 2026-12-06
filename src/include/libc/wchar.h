/* Fire Loom wchar.h - wide character types */
#ifndef _WCHAR_H
#define _WCHAR_H

#include <stddef.h>

#ifndef WCHAR_MIN
#define WCHAR_MIN __WCHAR_MIN__
#endif
#ifndef WCHAR_MAX
#define WCHAR_MAX __WCHAR_MAX__
#endif
#ifndef WEOF
#define WEOF (-1)
#endif

wchar_t *wcscpy(wchar_t *dest, const wchar_t *src);
wchar_t *wcsncpy(wchar_t *dest, const wchar_t *src, size_t n);
int wcscmp(const wchar_t *s1, const wchar_t *s2);
int wcsncmp(const wchar_t *s1, const wchar_t *s2, size_t n);
size_t wcslen(const wchar_t *s);
int vswprintf(wchar_t *buffer, size_t size, const wchar_t *format, void *arg);

#endif