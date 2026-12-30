/* The module has no C library of its own state: what of it FFmpeg names but none of these decoders needs ends here. It is text
 * for messages that nobody reads, options in words, files, clocks. What it does need, memory and names, follows after that; the
 * mathematics are the ones of the library. */
#include <arm_neon.h>
#include <stddef.h>
#include <stdint.h>

int* __errno(void)
{
    static int e;
    return &e;
}
void* _impure_ptr;
#define NOTHING(type, name) type name(void); type name(void) { return (type)0; }
#define NONE(name) int name(void); int name(void) { return -1; }
/* A text without a letter */
int vsnprintf(char* out, size_t bytes, const char* f, __builtin_va_list l)
{
    (void)f, (void)l;
    if (bytes)
        out[0] = 0;
    return 0;
}
int snprintf(char* out, size_t bytes, const char* f, ...)
{
    (void)f;
    if (bytes)
        out[0] = 0;
    return 0;
}
int __xpg_strerror_r(int e, char* out, size_t bytes)
{
    (void)e;
    if (bytes)
        out[0] = 0;
    return 0;
}
/* A number at whose beginning there is none */
long strtol(const char* s, char** end, int base) { (void)base; if (end) *end = (char*)(size_t)s; return 0; }
unsigned long strtoul(const char* s, char** end, int base) { (void)base; if (end) *end = (char*)(size_t)s; return 0; }
long long strtoll(const char* s, char** end, int base) { (void)base; if (end) *end = (char*)(size_t)s; return 0; }
unsigned long long strtoull(const char* s, char** end, int base) { (void)base; if (end) *end = (char*)(size_t)s; return 0; }
double strtod(const char* s, char** end) { if (end) *end = (char*)(size_t)s; return 0; }
NOTHING(int, sscanf)
NOTHING(int, fprintf)
NOTHING(int, fputs)
NOTHING(int, fclose)
NOTHING(int, fread)
NOTHING(int, setvbuf)
NOTHING(int, isatty)
NOTHING(int, clock)
NOTHING(int, gettimeofday)
NOTHING(void*, fdopen)
NOTHING(void*, getenv)
NOTHING(void*, gmtime_r)
NOTHING(void*, localtime_r)
NONE(open)
NONE(fcntl)
NONE(mktime)
NONE(iconv_open)
NONE(iconv_close)
void abort(void) { __builtin_trap(); }

/* ---- What is needed ---- */

void* memcpy(void* restrict to, const void* restrict from, size_t n)
{
    uint8_t* d = to;
    const uint8_t* s = from;
    for (; n >= 32u; n -= 32u, d += 32, s += 32)
        vst1q_u8(d, vld1q_u8(s)), vst1q_u8(d + 16, vld1q_u8(s + 16));
    for (; n >= 8u; n -= 8u, d += 8, s += 8)
        vst1_u8(d, vld1_u8(s));
    while (n--)
        *d++ = *s++;
    return to;
}
void* memmove(void* to, const void* from, size_t n)
{
    uint8_t* d = to;
    const uint8_t* s = from;
    if ((uintptr_t)d - (uintptr_t)s >= n) /* Forwards nothing is overwritten that is still to come */
    {
        for (; n >= 16u; n -= 16u, d += 16, s += 16)
            vst1q_u8(d, vld1q_u8(s));
        while (n--)
            *d++ = *s++;
        return to;
    }
    for (; n >= 16u; n -= 16u)
        vst1q_u8(d + n - 16u, vld1q_u8(s + n - 16u));
    while (n--)
        d[n] = s[n];
    return to;
}
void* memset(void* to, int v, size_t n)
{
    uint8_t* d = to;
    const uint8x16_t all = vdupq_n_u8((uint8_t)v);
    for (; n >= 32u; n -= 32u, d += 32)
        vst1q_u8(d, all), vst1q_u8(d + 16, all);
    while (n--)
        *d++ = (uint8_t)v;
    return to;
}
int memcmp(const void* a, const void* b, size_t n)
{
    const uint8_t *p = a, *q = b;
    for (; n; --n, ++p, ++q)
        if (*p != *q)
            return *p - *q;
    return 0;
}
void* memchr(const void* a, int c, size_t n)
{
    for (const uint8_t* p = a; n; --n, ++p)
        if (*p == (uint8_t)c)
            return (void*)(uintptr_t)p;
    return NULL;
}
size_t strlen(const char* s)
{
    size_t n = 0u;
    while (s[n])
        ++n;
    return n;
}
int strncmp(const char* a, const char* b, size_t n)
{
    for (; n; --n, ++a, ++b)
        if (*a != *b || !*a)
            return (uint8_t)*a - (uint8_t)*b;
    return 0;
}
int strcmp(const char* a, const char* b) { return strncmp(a, b, ~(size_t)0); }
char* strcpy(char* restrict to, const char* restrict from)
{
    memcpy(to, from, strlen(from) + 1u);
    return to;
}
char* strchr(const char* s, int c)
{
    for (;; ++s)
    {
        if (*s == (char)c)
            return (char*)(uintptr_t)s;
        if (!*s)
            return NULL;
    }
}
size_t strspn(const char* s, const char* of)
{
    size_t n = 0u;
    while (s[n] && strchr(of, s[n]))
        ++n;
    return n;
}
size_t strcspn(const char* s, const char* of)
{
    size_t n = 0u;
    while (s[n] && !strchr(of, s[n]))
        ++n;
    return n;
}
char* strstr(const char* s, const char* what)
{
    const size_t n = strlen(what);
    for (;; ++s)
    {
        if (strncmp(s, what, n) == 0)
            return (char*)(uintptr_t)s;
        if (!*s)
            return NULL;
    }
}
void* bsearch(const void* key, const void* base, size_t count, size_t size, int (*compare)(const void*, const void*))
{
    size_t low = 0u, high = count;
    while (low < high)
    {
        const size_t at = (low + high) / 2u;
        const uint8_t* p = (const uint8_t*)base + at * size;
        const int c = compare(key, p);
        if (c == 0)
            return (void*)(uintptr_t)p;
        if (c < 0)
            high = at;
        else
            low = at + 1u;
    }
    return NULL;
}
