#pragma once
// Fire Loom string.h — estende src/intf/string.h con tutto quello che serve a CPython
// NON include l'originale string.h per evitare conflitti — ridichiaara tutto

#include <stddef.h>
#include <stdint.h>

// ─── già implementate in string.c ─────────────────────────────────────────────
size_t strlen(const char *s);
int    strcmp(const char *s1, const char *s2);
int    strncmp(const char *s1, const char *s2, size_t n);
char  *strcpy(char *dest, const char *src);
char  *strncpy(char *dest, const char *src, size_t n);
char  *strcat(char *dest, const char *src);
char  *strchr(const char *s, int c);
void  *memset(void *ptr, int value, size_t num);
void  *memcpy(void *dest, const void *src, size_t num);
void  *memmove(void *dest, const void *src, size_t num);
int    memcmp(const void *ptr1, const void *ptr2, size_t num);
int    atoi(const char *str);
char  *itoa(int value, char *str, int base);

// ─── nuove — implementate in libc_sys.c ───────────────────────────────────────
char  *strdup(const char *s);
char  *strndup(const char *s, size_t n);
char  *strstr(const char *haystack, const char *needle);
char  *strrstr(const char *haystack, const char *needle);
char  *strtok(char *str, const char *delim);
char  *strtok_r(char *str, const char *delim, char **saveptr);
char  *strerror(int errnum);
char  *strerror_r(int errnum, char *buf, size_t buflen);
size_t strnlen(const char *s, size_t maxlen);
int    strcasecmp(const char *s1, const char *s2);
int    strncasecmp(const char *s1, const char *s2, size_t n);
char  *strrchr(const char *s, int c);
char  *strpbrk(const char *s, const char *accept);
size_t strspn(const char *s, const char *accept);
size_t strcspn(const char *s, const char *reject);
void  *memchr(const void *s, int c, size_t n);
void  *memrchr(const void *s, int c, size_t n);
int    strncasecmp(const char *s1, const char *s2, size_t n);
char  *strcasestr(const char *haystack, const char *needle);
void  *mempcpy(void *dest, const void *src, size_t n);
int    strcmp_natural(const char *a, const char *b); // helper interno
size_t strlcpy(char *dst, const char *src, size_t size);
size_t strlcat(char *dst, const char *src, size_t size);
char  *strchrnul(const char *s, int c);
int    ffs(int i);   // find first set bit
