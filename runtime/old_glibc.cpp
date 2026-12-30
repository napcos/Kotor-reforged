// What a new glibc puts in place of old functions, so that a program compiled on a new system runs on older ones too (2.35).
#ifdef __linux__
#include <cstdarg>
#include <cstddef>
#include <sys/random.h>
extern "C" {
long old_strtol(const char *, char **, int); unsigned long old_strtoul(const char *, char **, int); int old_vsscanf(const char *, const char *, va_list);
long long old_strtoll(const char *, char **, int); unsigned long long old_strtoull(const char *, char **, int);
__asm__(".symver old_strtol, strtol@GLIBC_2.2.5"); __asm__(".symver old_strtoul, strtoul@GLIBC_2.2.5"); __asm__(".symver old_vsscanf, vsscanf@GLIBC_2.2.5");
__asm__(".symver old_strtoll, strtoll@GLIBC_2.2.5"); __asm__(".symver old_strtoull, strtoull@GLIBC_2.2.5");
#define OURS __attribute__((visibility("hidden")))
OURS long __isoc23_strtol(const char *s, char **e, int b) { return old_strtol(s, e, b); }
OURS unsigned long __isoc23_strtoul(const char *s, char **e, int b) { return old_strtoul(s, e, b); }
OURS long long __isoc23_strtoll(const char *s, char **e, int b) { return old_strtoll(s, e, b); }
OURS unsigned long long __isoc23_strtoull(const char *s, char **e, int b) { return old_strtoull(s, e, b); }
OURS int __isoc23_sscanf(const char *s, const char *f, ...) { va_list a; va_start(a, f); const int n = old_vsscanf(s, f, a); va_end(a); return n; }
OURS unsigned arc4random() noexcept { unsigned v = 0; while (getrandom(&v, sizeof v, 0) != ssize_t(sizeof v)) {} return v; }
}
#endif
