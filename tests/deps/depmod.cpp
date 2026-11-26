// sh build.sh test-deps: one test mod, copied into every mod folder of the test (as <folder>\hsml\<name>.dll). Its
// HsmlInit logs one line under the folder's name and returns 0 when the folder holds a file named "fail" (a mod whose
// start fails: its dependents must not load).
// Linux (build.sh linux test-deps): the same, as a .so
#ifdef _WIN32
#include <windows.h>
#define SEP "\\"
#else
#include <sys/stat.h>
#define SEP "/"
#define MAX_PATH 4096
#define INVALID_FILE_ATTRIBUTES 0xffffffffu
#define __declspec(x) __attribute__((visibility("default")))
static unsigned GetFileAttributesA(const char* p) { struct stat st; return stat(p, &st) ? INVALID_FILE_ATTRIBUTES : 0; }
#endif
#include <cstdio>
#include <cstring>
#include "../../hsml.h"

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    const char* name = strrchr(modDir, SEP[0]) ? strrchr(modDir, SEP[0]) + 1 : modDir;
    char fail[MAX_PATH]; snprintf(fail, sizeof fail, "%s" SEP "fail", modDir);
    bool ok = GetFileAttributesA(fail) == INVALID_FILE_ATTRIBUTES;
    api->Log(name, ok ? "dep-test init: ok" : "dep-test init: returning 0 (a \"fail\" file is in its folder)");
    return ok;
}
