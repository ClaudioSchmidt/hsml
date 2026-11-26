// The test mods on Linux (build.sh linux test-mods): the few Windows calls init-fails and late-hook make, on pthreads.
// Not for real mods: they use their own OS block (see the mods' hookshot/hs_rt.cpp).
#pragma once
#include <pthread.h>
#include <unistd.h>
#include <cstddef>

typedef long LONG;
typedef unsigned long DWORD;
typedef void* HANDLE;
#define WINAPI
inline LONG InterlockedIncrement(volatile LONG* p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
inline void Sleep(DWORD ms) { usleep(static_cast<useconds_t>(ms) * 1000); }
struct HsTestThread { DWORD (*f)(void*); void* a; };
inline void* HsTestThreadRun(void* p) {
    HsTestThread t = *static_cast<HsTestThread*>(p);
    delete static_cast<HsTestThread*>(p);
    t.f(t.a);
    return nullptr;
}
inline HANDLE CreateThread(void*, size_t, DWORD (*f)(void*), void* a, DWORD, DWORD*) {
    pthread_t t;
    HsTestThread* h = new HsTestThread{f, a};
    if (pthread_create(&t, nullptr, HsTestThreadRun, h)) { delete h; return nullptr; }
    pthread_detach(t);
    return reinterpret_cast<HANDLE>(1);
}
inline void CloseHandle(HANDLE) {}
