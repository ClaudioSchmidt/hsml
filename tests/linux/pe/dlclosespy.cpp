// A LD_PRELOAD for the PE test, two spies in one:
// - every dlclose() of the process appends a line "dlclose <handle>" to ./dlclose-calls, then goes on to the real one. A
//   PE image is not a dlopen handle: the core must never hand one to dlclose (glibc tolerates the bad handle, so only a
//   spy can tell).
// - with HSML_TEST_NO_MEMFD set, memfd_create() fails (EMFILE): the thunk pool cannot be made.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

extern "C" __attribute__((visibility("default"))) int memfd_create(const char* name, unsigned flags) {
    if (getenv("HSML_TEST_NO_MEMFD")) { errno = EMFILE; return -1; }
    auto real = reinterpret_cast<int (*)(const char*, unsigned)>(dlsym(RTLD_NEXT, "memfd_create"));
    if (!real) { errno = ENOSYS; return -1; }
    return real(name, flags);
}

extern "C" __attribute__((visibility("default"))) int dlclose(void* h) {   // (the build hides symbols by default)
    int fd = open("dlclose-calls", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd >= 0) {
        char t[64];
        int n = snprintf(t, sizeof t, "dlclose %p\n", h);
        if (write(fd, t, static_cast<size_t>(n)) < 0) {}
        close(fd);
    }
    auto real = reinterpret_cast<int (*)(void*)>(dlsym(RTLD_NEXT, "dlclose"));
    return real ? real(h) : 0;
}
