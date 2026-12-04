/* Tiny runtime linked into every app: the compiler may call these. */
#include <stddef.h>
void *memcpy(void *d, const void *s, size_t n) {          /* rep movs: DOOM copies a lot */
    void *r = d; size_t q = n >> 2;
    __asm__ volatile("cld; rep movsl" : "+D"(d), "+S"(s), "+c"(q) : : "memory");
    n &= 3; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
void *memmove(void *d, const void *s, size_t n) {
    char *a = d; const char *b = s;
    if (a < b || a >= b + n) return memcpy(d, s, n);
    if (a < b) while (n--) *a++ = *b++;
    else { a += n; b += n; while (n--) *--a = *--b; }
    return d;
}
void *memset(void *d, int c, size_t n) {
    void *r = d; unsigned v = (unsigned char)c; v |= v << 8; v |= v << 16; size_t q = n >> 2;
    __asm__ volatile("cld; rep stosl" : "+D"(d), "+c"(q) : "a"(v) : "memory");
    n &= 3; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(v) : "memory");
    return r;
}
int memcmp(const void *x, const void *y, size_t n) {
    const unsigned char *a = x, *b = y;
    for (; n; n--, a++, b++) if (*a != *b) return *a - *b;
    return 0;
}
