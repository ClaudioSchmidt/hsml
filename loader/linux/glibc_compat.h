/* HSML on Linux: every .so HSML and its mods build must load where the ports run. Hookshot's Linux build needs glibc
   2.35 (Ubuntu 22.04, Debian 12, SteamOS 3); a build on a newer system (glibc 2.38 and later) would otherwise ask for
   symbols that only exist there. Force-included (-include) into every Linux compile by the build scripts:
   - glibc 2.38 renamed strtol / strtoul / strtoull / sscanf / ... to their C23 forms (__isoc23_*, GLIBC_2.38) for any
     program built with _GNU_SOURCE, which g++ always sets. The C23 change (a 0b prefix read as binary) is of no use
     here: the old names are kept.
   - libm 2.38 gave fmodf (and fmod, fmodl) new versions, 2.39 to 2.44 more float functions (sqrtf, atan2f, ...); the
     2.2.5 ones are the same function.
   `sh build.sh linux glibc` checks the result: nothing above GLIBC_2.35. */
#pragma once
#if defined(__linux__) && !defined(__ASSEMBLER__)
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   /* (as g++ sets it; a C file's own #define would come after features.h, too late) */
#endif
#include <features.h>
#undef __GLIBC_USE_C2X_STRTOL
#define __GLIBC_USE_C2X_STRTOL 0
#undef __GLIBC_USE_C23_STRTOL
#define __GLIBC_USE_C23_STRTOL 0
#if defined(__GLIBC__) && defined(__x86_64__)
__asm__(".symver fmodf, fmodf@GLIBC_2.2.5");
__asm__(".symver fmod, fmod@GLIBC_2.2.5");
__asm__(".symver fmodl, fmodl@GLIBC_2.2.5");
/* libm 2.39 to 2.44 did the same to these (seen on glibc 2.44: acosf, asinf, atan2f, sqrtf, remainderf asked for
   GLIBC_2.43); the 2.2.5 ones are the same functions with the old error handling */
__asm__(".symver acosf, acosf@GLIBC_2.2.5");
__asm__(".symver asinf, asinf@GLIBC_2.2.5");
__asm__(".symver atan2f, atan2f@GLIBC_2.2.5");
__asm__(".symver sqrtf, sqrtf@GLIBC_2.2.5");
__asm__(".symver remainderf, remainderf@GLIBC_2.2.5");
__asm__(".symver remainder, remainder@GLIBC_2.2.5");
__asm__(".symver acoshf, acoshf@GLIBC_2.2.5");
__asm__(".symver atanhf, atanhf@GLIBC_2.2.5");
__asm__(".symver coshf, coshf@GLIBC_2.2.5");
__asm__(".symver sinhf, sinhf@GLIBC_2.2.5");
__asm__(".symver cosh, cosh@GLIBC_2.2.5");
__asm__(".symver sinh, sinh@GLIBC_2.2.5");
__asm__(".symver log10f, log10f@GLIBC_2.2.5");
__asm__(".symver exp10, exp10@GLIBC_2.2.5");
__asm__(".symver tgammaf, tgammaf@GLIBC_2.2.5");
/* The static libstdc++ (linked into every .so) was built on the newer system and asks for some of them itself: the
   emergency exception pool reads its tunable with __isoc23_strtoul, std::random_device calls arc4random (2.36). Each
   .so gets its own copies, weak and hidden (one per .so whatever the number of files that include this; never
   exported), so the link never needs glibc's */
#include <stdlib.h>
#include <stdint.h>
#include <sys/random.h>
#ifdef __cplusplus
extern "C" {
#endif
#define HSML_COMPAT __attribute__((weak, visibility("hidden"), unused))
HSML_COMPAT long __isoc23_strtol(const char* s, char** e, int b) { return strtol(s, e, b); }
HSML_COMPAT unsigned long __isoc23_strtoul(const char* s, char** e, int b) { return strtoul(s, e, b); }
HSML_COMPAT long long __isoc23_strtoll(const char* s, char** e, int b) { return strtoll(s, e, b); }
HSML_COMPAT unsigned long long __isoc23_strtoull(const char* s, char** e, int b) { return strtoull(s, e, b); }
#ifdef __cplusplus
HSML_COMPAT uint32_t arc4random(void) __THROW {   /* (as stdlib.h declares it: noexcept) */
#else
HSML_COMPAT uint32_t arc4random(void) {
#endif
    uint32_t v = 0;
    while (getrandom(&v, sizeof v, 0) != (ssize_t)sizeof v) {}
    return v;
}
#undef HSML_COMPAT
#ifdef __cplusplus
}
#endif
#endif
#endif
