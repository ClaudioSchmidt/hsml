// HSML core: what differs between Windows and Linux, in one place (header only, like syms.hpp: every build of the
// core is one translation unit, core.cpp, also when tests/ include it). core.cpp calls these functions and never the
// OS itself; the Windows bodies (os_win.hpp) are the calls core.cpp made before HSML 2.1's Linux port, moved as they
// were, so the Windows core behaves and logs as before. Linux: linux/os_linux.hpp, the symbols linux/syms_elf.hpp.
//
// Paths and names in the log keep each OS's own form: HS_SEP between folders ("mods\x" on Windows, "mods/x" on
// Linux), mods are *.dll / *.so (HS_LIB, and HS_LIB_FALLBACK), the menu host hsml\hsml-ui.dll / hsml/libhsml-ui.so (HS_UI_LIB).
#pragma once
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#define HS_SEP "\\"
#define HS_SEPC '\\'
#define HS_LIB ".dll"
#define HS_LIB_FALLBACK ""               // (no second kind of mod library here)
#define HS_EXE ".exe"                    // the ports' exe names: hookshot.exe ...
#define HS_UI_LIB "hsml-ui.dll"
#define HS_PATH MAX_PATH
#define HS_EXPORT extern "C" __declspec(dllexport)
#else
#define HS_SEP "/"
#define HS_SEPC '/'
#define HS_LIB ".so"
#define HS_LIB_FALLBACK ".dll"           // a mod folder with no .so may hold .dll mods (the PE loader, linux/pe/)
#define HS_EXE ""                        // ... and on Linux without the .exe: bin/hookshot
#define HS_UI_LIB "libhsml-ui.so"
#define HS_PATH 4096
#define HS_EXPORT extern "C" __attribute__((visibility("default")))
#endif

namespace os {

// ---- text, time, threads ----
struct Mutex;                                          // recursive (as a CRITICAL_SECTION): Init once, then Enter / Leave
void LocalTime(unsigned* h, unsigned* m, unsigned* s, unsigned* ms);   // the local time of day
unsigned long ThreadId();
unsigned long LastError();                             // of the last call below that failed (GetLastError / errno)
const char* ErrText(unsigned long e);                  // the OS's text for it, without a line break or final dot
int StrICmp(const char* a, const char* b);
int StrNICmp(const char* a, const char* b, size_t n);

// ---- files ----
bool Exists(const char* path);
bool IsDir(const char* path);
bool Rename(const char* from, const char* to, bool replace);   // false: LastError says why
void Remove(const char* path);
// The names in dir: its folders (dirs: not those starting with .) or its files ending in ext. false: dir can't be read
bool List(const char* dir, bool dirs, const char* ext, std::vector<std::string>& out);
bool ExePath(char* out, size_t cap);                   // the running exe, full path
// The module (exe, DLL, .so) that holds addr: its full path and load address. false: none
bool ModuleOf(const void* addr, char* path, size_t cap, uint64_t* base);

// ---- libraries (mods, the menu host) ----
// LoadLib: 0 on failure, with why in two forms: log = the hsml.log text in "load failed (<log>)", reason = the
// player's text in "<file> did not load (<reason>)". On success how (when given) says if the file went a way worth a log
// line ("loaded through the PE loader"), else it is empty; Windows always leaves it empty
void* LoadLib(const char* path, char* log, size_t logCap, char* reason, size_t reasonCap, char* how = nullptr, size_t howCap = 0);
// HS_LIB_FALLBACK (".dll" on Linux, "" on Windows): the files a mod folder may load when its hsml\ and hookshot\ hold
// no HS_LIB file. LibFallbackOn: false when the player turned that off (Linux: HSML_LINUX_DLL=0 in the environment)
bool LibFallbackOn();
void* LibSym(void* lib, const char* name);
void FreeLib(void* lib);

// ---- memory for the hook engine ----
uint64_t PageSize();
uint64_t AllocGranularity();                           // where AllocAt may place a region
void* AllocAt(uint64_t at, size_t n);                  // read-write, exactly at `at`, or 0
void CodePage(void* page, size_t n, bool writable);   // RWX while written, then RX and the instruction cache flushed
bool MakeWritable(void* p, size_t n, unsigned long* old);   // a function's first bytes: RWX; false: LastError
void Restore(void* p, size_t n, unsigned long old);   // ... back to `old`, the instruction cache flushed
uint64_t MainBase();                                   // the running exe's load address
void ImageRange(uint64_t base, uint64_t* lo, uint64_t* hi);   // the exe image mapped at base: [lo, hi)
// The exe file mapped as its image would be, read-only, for the offline survey (build.sh test): its base, or false
// with err = "error <n>, <text>"
bool MapImage(const char* path, uint64_t* base, char* err, size_t cap);

// ---- a crash in a mod's HsmlInit ----
// From CrashGuardOn until CrashGuardOff, a fatal fault of this process calls report(what, at, module file, offset)
// first, then goes on as without HSML (the game ends, or the port's own handler takes it). what: "exception c0000005
// (access violation, writing 10)" on Windows, "signal 11 (segmentation fault, address 10)" on Linux
typedef void (*CrashReport)(const char* what, uint64_t at, const char* file, uint64_t off);
void* CrashGuardOn(CrashReport report);
void CrashGuardOff(void* guard);

// ---- once per process ----
// true for the first core in this process (a second copy of the core, or a HSML 1.x loader on Windows, gets false)
bool FirstInProcess();

}  // namespace os

#ifdef _WIN32
#include "os_win.hpp"
#include "syms.hpp"
#else
#include "linux/os_linux.hpp"
#include "linux/syms_elf.hpp"
#endif
