// Prints, for the inputs tests/linux/pe/cxxdll.cpp's math case uses, the line of bit patterns glibc's libm gives: the line
// check.sh expects the "[cxx] math:" line of that DLL to equal. Built with -O0 -fno-builtin and volatile inputs.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
int main(void) {
    volatile double x = 0.7, y = 2.5; volatile float f = 1.3f;
    double r[] = {sin(x), cos(x), tan(x), exp(x), log(y), pow(x, y), sqrt(y), atan2(x, y), fmod(y, x), floor(-x), ceil(x), cbrt(y), hypot(x, y)};
    float rf[] = {sinf(f), sqrtf(f), powf(f, 2.5f)};
    for (unsigned i = 0; i < sizeof r / sizeof r[0]; i++) { uint64_t u; memcpy(&u, &r[i], 8); printf("%016llx ", (unsigned long long)u); }
    for (unsigned i = 0; i < sizeof rf / sizeof rf[0]; i++) { uint32_t u; memcpy(&u, &rf[i], 4); printf("%08x ", u); }
    printf("\n");
    return 0;
}
