// Prints, for the inputs tests/linux/pe/cxxrt.cpp uses, the bit patterns glibc's libm gives: the line check.sh expects the
// "float:" line of that DLL to equal. Built with -O0 -fno-builtin and volatile inputs so the compiler folds nothing.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static void hf(const char* n, float f) { uint32_t u; memcpy(&u, &f, 4); printf(" %s 0x%x", n, u); }
static void hd(const char* n, double d) { uint64_t u; memcpy(&u, &d, 8); printf(" %s 0x%llx", n, (unsigned long long)u); }
int main(void) {
    volatile float a = 1.25f, b = 0.75f, c = 0.3f, d1 = 1.5f, d2 = -2.5f, e = 2.1f, f1 = 10.5f, f2 = 3.25f, g = 7.5f, h1 = 1.7f, h2 = 2.9f, i = 2.0f;
    volatile double l = 12.5, p1 = 1.0001, p2 = 12345.5;
    printf("float:");
    hf("sinf", sinf(a)); hf("cosf", cosf(b)); hf("acosf", acosf(c)); hf("atan2f", atan2f(d1, d2)); hf("ceilf", ceilf(e));
    hf("fmodf", fmodf(f1, f2)); hf("logf", logf(g)); hf("powf", powf(h1, h2)); hf("sqrtf", sqrtf(i));
    hd("log", log(l)); hd("pow", pow(p1, p2));
    printf("\n");
    return 0;
}
