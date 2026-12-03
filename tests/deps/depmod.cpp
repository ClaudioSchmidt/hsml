// sh build.sh test-deps: one test mod, copied into every mod folder of the test (as <folder>\hsml\<name>.dll). Its
// HsmlInit logs one line under the folder's name and returns 0 when the folder holds a file named "fail" (a mod whose
// start fails: its dependents must not load).
// Linux (build.sh linux test-deps): the same, as a .so
#ifdef _WIN32
#include <windows.h>
#define SEP "\\"
#else
#include <sys/stat.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#include <thread>
#include <chrono>
#define SEP "/"
#define MAX_PATH 4096
#define INVALID_FILE_ATTRIBUTES 0xffffffffu
#define __declspec(x) __attribute__((visibility("default")))
static unsigned GetFileAttributesA(const char* p) { struct stat st; return stat(p, &st) ? INVALID_FILE_ATTRIBUTES : 0; }
#endif
#include <cstdio>
#include <cstring>
#include "../../hsml.h"

#ifndef _WIN32
// build.sh linux test-pe, the "shm" run: the native half of the named-mapping tests (folders shm2, shm4, shm5 and shm7; shm1, shm3 and shm6 are the
// DLL, tests/linux/pe/testdll.cpp). A block is POSIX shared memory, so a .so meets a DLL's named mapping with plain shm_open.
static char* shm_map(const char* nm, int flags, size_t size, int* fdOut) {
    int fd = shm_open(nm, flags, 0600);
    if (fd < 0) return nullptr;
    if ((flags & O_CREAT) && ftruncate(fd, (off_t)size) != 0) { close(fd); return nullptr; }
    void* v = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fdOut) *fdOut = fd; else close(fd);
    return v == MAP_FAILED ? nullptr : (char*)v;
}
static bool shm_exists(const char* nm) { int fd = shm_open(nm, O_RDWR, 0); if (fd < 0) return false; close(fd); return true; }
static void shm_role(const HsmlApi* api, const char* name) {
    char nm[512], line[512];
    int pid = (int)getpid();
    if (name[3] == '2') {
        // the DLL (shm1) made Local\hsml-test-shm-<pid> first: it is there, with its marker; write back
        snprintf(nm, sizeof nm, "/hsml-test-shm-%d", pid);
        char* v = shm_map(nm, O_RDWR, 4096, nullptr);
        bool seen = v && !strcmp(v, "DLL");
        if (v) { v[4] = 'S'; v[5] = 'O'; }
        // then a block of our own first (4096, "SO"), for the DLL to meet
        snprintf(nm, sizeof nm, "/hsml-test-shm2-%d", pid);
        char* w = shm_map(nm, O_RDWR | O_CREAT | O_EXCL, 4096, nullptr);
        if (w) { w[0] = 'S'; w[1] = 'O'; w[2] = 0; }
        snprintf(line, sizeof line, "shm2: DLL's block found with its marker: %s, own block made: %s", seen ? "yes" : "NO", w ? "yes" : "NO");
        api->Log("shmso", line);
    } else if (name[3] == '4') {
        // after the DLL's roles: shm3's own block went with its last handle and view; the one the .so made, and the one the DLL kept open,
        // are still there; the DLL's write into ours is visible; refused names made nothing. Then take down what the run left.
        char a[300], b2[300], c[300];
        snprintf(a, sizeof a, "/hsml-test-shm3-%d", pid);
        snprintf(b2, sizeof b2, "/hsml-test-shm2-%d", pid);
        snprintf(c, sizeof c, "/hsml-test-shm-%d", pid);
        bool goneA = !shm_exists(a), keptB = shm_exists(b2), keptC = shm_exists(c);
        char* w = shm_map(b2, O_RDWR, 4096, nullptr);
        bool wrote = w && w[8] == 'W';
        bool none = !shm_exists("/a") && !shm_exists("/..") && !shm_exists("/.");
        char big[300]; big[0] = '/'; memset(big + 1, 'x', 255); big[256] = 0;
        none = none && !shm_exists(big);   // (255 characters: the longest that would still have fitted, so a refused 300 cannot have left this one)
        snprintf(line, sizeof line, "shm4: DLL-made block gone after its last close: %s; .so-made block kept: %s; block the DLL still holds: %s; "
                 "DLL's write seen: %s; refused names left nothing: %s",
                 goneA ? "yes" : "NO", keptB ? "yes" : "NO", keptC ? "yes" : "NO", wrote ? "yes" : "NO", none ? "yes" : "NO");
        api->Log("shmso", line);
        shm_unlink(b2); shm_unlink(c);
        shm_unlink(a);   // (only if the loader failed to)
    } else if (name[3] == '5') {
        // a native creator caught between shm_open(O_CREAT) and ftruncate: the block is there with size 0, and gets its size 8 ms later,
        // from another thread, while the DLL of shm6 (loaded right after this init) is already asking for it
        char nm[64]; snprintf(nm, sizeof nm, "/hsml-test-shm5-%d", pid);
        int fd = shm_open(nm, O_RDWR | O_CREAT | O_EXCL, 0600);
        snprintf(line, sizeof line, "shm5: block made with size 0: %s", fd >= 0 ? "yes" : "NO");
        api->Log("shmso", line);
        if (fd >= 0) std::thread([fd]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
            if (ftruncate(fd, 4096) == 0) {
                char* v = (char*)mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
                if (v != MAP_FAILED) { memcpy(v, "LATE", 5); munmap(v, 4096); }
            }
            close(fd);
        }).detach();
    } else if (name[3] == '7') {
        // after shm6: the DLL got the block (not ERROR_ACCESS_DENIED), it is the same memory, and it has its full size
        char nm[64]; snprintf(nm, sizeof nm, "/hsml-test-shm5-%d", pid);
        bool late = false, dll = false;
        for (int i = 0; i < 200 && !late; i++) {   // (the thread of shm5 has long finished; a second at most)
            char* v = shm_map(nm, O_RDWR, 4096, nullptr);
            if (v) { late = memcmp(v, "LATE", 5) == 0; dll = v[100] == 'D'; }
            if (!late) usleep(5000);
        }
        struct stat st; int fd = shm_open(nm, O_RDWR, 0); bool full = fd >= 0 && fstat(fd, &st) == 0 && st.st_size == 4096;
        if (fd >= 0) close(fd);
        snprintf(line, sizeof line, "shm7: late-sized block has its size: %s, creator's marker: %s, DLL's write seen: %s", full ? "yes" : "NO", late ? "yes" : "NO", dll ? "yes" : "NO");
        api->Log("shmso", line);
        shm_unlink(nm);
    }
}
#endif

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    const char* name = strrchr(modDir, SEP[0]) ? strrchr(modDir, SEP[0]) + 1 : modDir;
#ifndef _WIN32
    if (name[0] == 's' && name[1] == 'h' && name[2] == 'm' && (name[3] == '2' || name[3] == '4' || name[3] == '5' || name[3] == '7') && !name[4]) { shm_role(api, name); return 1; }
#endif
    char fail[MAX_PATH]; snprintf(fail, sizeof fail, "%s" SEP "fail", modDir);
    bool ok = GetFileAttributesA(fail) == INVALID_FILE_ATTRIBUTES;
    api->Log(name, ok ? "dep-test init: ok" : "dep-test init: returning 0 (a \"fail\" file is in its folder)");
    return ok;
}
