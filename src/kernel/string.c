// Fire Loom String Library
// No dependencies - bare metal C

#include "string.h"
#include <stdint.h>

// Get length of string
size_t strlen(const char *str)
{
    size_t len = 0;
    while (str[len] != '\0')
    {
        len++;
    }
    return len;
}

// Compare two strings
int strcmp(const char *str1, const char *str2)
{
    while (*str1 && (*str1 == *str2))
    {
        str1++;
        str2++;
    }
    return *(unsigned char *)str1 - *(unsigned char *)str2;
}

// Compare first n characters of two strings
int strncmp(const char *str1, const char *str2, size_t n)
{
    while (n && *str1 && (*str1 == *str2))
    {
        str1++;
        str2++;
        n--;
    }
    if (n == 0)
    {
        return 0;
    }
    return *(unsigned char *)str1 - *(unsigned char *)str2;
}

// Copy string
char *strcpy(char *dest, const char *src)
{
    char *original = dest;
    while ((*dest++ = *src++))
        ;
    return original;
}

// Copy n characters
char *strncpy(char *dest, const char *src, size_t n)
{
    size_t i;
    for (i = 0; i < n && src[i] != '\0'; i++)
    {
        dest[i] = src[i];
    }
    for (; i < n; i++)
    {
        dest[i] = '\0';
    }
    return dest;
}

// Concatenate strings
char *strcat(char *dest, const char *src)
{
    char *original = dest;
    while (*dest)
        dest++;
    while ((*dest++ = *src++))
        ;
    return original;
}

// Find character in string
char *strchr(const char *str, int c)
{
    while (*str)
    {
        if (*str == (char)c)
        {
            return (char *)str;
        }
        str++;
    }
    return NULL;
}

// Set memory to value
void *memset(void *ptr, int value, size_t num)
{
    unsigned char *p = (unsigned char *)ptr;
    while (num--)
    {
        *p++ = (unsigned char)value;
    }
    return ptr;
}

// Copy memory
void *memcpy(void *dest, const void *src, size_t num)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;
    size_t qwords = num / sizeof(uint64_t);
    if (qwords) {
        // x86-64 REP MOVSQ usa il motore di copia veloce della CPU e riduce
        // le scritture per i grandi blit (incluso il framebuffer). Non
        // richiede allineamento; il resto viene copiato byte per byte.
        __asm__ volatile("rep movsq"
                         : "+D"(d), "+S"(s), "+c"(qwords)
                         :
                         : "memory");
        num &= sizeof(uint64_t) - 1;
    }
    while (num--) *d++ = *s++;
    return dest;
}

// Move memory (handles overlap)
void *memmove(void *dest, const void *src, size_t num)
{
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;

    if (d < s)
    {
        // Copy forward
        while (num--)
        {
            *d++ = *s++;
        }
    }
    else
    {
        // Copy backward
        d += num;
        s += num;
        while (num--)
        {
            *--d = *--s;
        }
    }
    return dest;
}

// Compare memory
int memcmp(const void *ptr1, const void *ptr2, size_t num)
{
    const unsigned char *p1 = (const unsigned char *)ptr1;
    const unsigned char *p2 = (const unsigned char *)ptr2;

    while (num--)
    {
        if (*p1 != *p2)
        {
            return *p1 - *p2;
        }
        p1++;
        p2++;
    }
    return 0;
}

// Convert integer to string
char *itoa(int value, char *str, int base)
{
    char *ptr = str;
    char *ptr1 = str;
    char tmp_char;
    int tmp_value;

    if (base < 2 || base > 36)
    {
        *str = '\0';
        return str;
    }

    do
    {
        tmp_value = value;
        value /= base;
        *ptr++ = "0123456789abcdefghijklmnopqrstuvwxyz"[tmp_value - value * base];
    } while (value);

    if (tmp_value < 0 && base == 10)
    {
        *ptr++ = '-';
    }
    *ptr-- = '\0';

    // Reverse string
    while (ptr1 < ptr)
    {
        tmp_char = *ptr;
        *ptr-- = *ptr1;
        *ptr1++ = tmp_char;
    }

    return str;
}

// Convert string to integer
int atoi(const char *str)
{
    int result = 0;
    int sign = 1;

    // Skip whitespace
    while (*str == ' ' || *str == '\t' || *str == '\n')
    {
        str++;
    }

    // Handle sign
    if (*str == '-')
    {
        sign = -1;
        str++;
    }
    else if (*str == '+')
    {
        str++;
    }

    // Convert digits
    while (*str >= '0' && *str <= '9')
    {
        result = result * 10 + (*str - '0');
        str++;
    }

    return sign * result;
}
