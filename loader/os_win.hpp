// HSML core, Windows: the OS calls core.cpp made before the Linux port, moved here as they were (os.hpp says what each
// function is for). Included by os.hpp only.
#pragma once
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace os {

struct Mutex {
    CRITICAL_SECTION cs;
    void Init() { InitializeCriticalSection(&cs); }
    void Enter() { EnterCriticalSection(&cs); }
    void Leave() { LeaveCriticalSection(&cs); }
};

inline void LocalTime(unsigned* h, unsigned* m, unsigned* s, unsigned* ms) {
    SYSTEMTIME t; GetLocalTime(&t);
    *h = t.wHour; *m = t.wMinute; *s = t.wSecond; *ms = t.wMilliseconds;
}
inline unsigned long ThreadId() { return GetCurrentThreadId(); }
inline unsigned long LastError() { return GetLastError(); }
// Windows' text for an error code, without its line break ("The specified module could not be found")
inline const char* ErrText(unsigned long e) {
    static thread_local char b[256];
    DWORD n = FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, b, sizeof b, nullptr);
    while (n && (b[n - 1] == '\r' || b[n - 1] == '\n' || b[n - 1] == ' ' || b[n - 1] == '.')) b[--n] = 0;
    if (!n) snprintf(b, sizeof b, "no text for it");
    return b;
}
inline int StrICmp(const char* a, const char* b) { return _stricmp(a, b); }
inline int StrNICmp(const char* a, const char* b, size_t n) { return _strnicmp(a, b, n); }

inline bool Exists(const char* path) { return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES; }
inline bool IsDir(const char* path) {
    DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
inline bool Rename(const char* from, const char* to, bool replace) {
    return replace ? MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) != 0 : MoveFileA(from, to) != 0;
}
inline void Remove(const char* path) { DeleteFileA(path); }
inline bool List(const char* dir, bool dirs, const char* ext, std::vector<std::string>& out) {
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof pattern, "%s\\*%s", dir, dirs ? "" : ext);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (dirs && (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.')) continue;
        out.push_back(fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return true;
}
inline bool ExePath(char* out, size_t cap) {
    GetModuleFileNameA(nullptr, out, static_cast<DWORD>(cap));
    return strrchr(out, '\\') != nullptr;
}
inline bool ModuleOf(const void* addr, char* path, size_t cap, uint64_t* base) {
    HMODULE m = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCSTR>(addr), &m) || !m) return false;
    GetModuleFileNameA(m, path, static_cast<DWORD>(cap));
    if (base) *base = reinterpret_cast<uint64_t>(m);
    return true;
}

inline void* LoadLib(const char* path, char* log, size_t logCap, char* reason, size_t reasonCap, char* how, size_t howCap) {
    if (how && howCap) how[0] = 0;
    HMODULE m = LoadLibraryExA(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m) {
        DWORD e = GetLastError();
        snprintf(log, logCap, "error %lu, %s", e, ErrText(e));
        snprintf(reason, reasonCap, "Windows error %lu: %s", e, ErrText(e));
    }
    return reinterpret_cast<void*>(m);
}
inline void* LibSym(void* lib, const char* name) { return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(lib), name)); }
inline void FreeLib(void* lib) { FreeLibrary(static_cast<HMODULE>(lib)); }
inline bool LibFallbackOn() { return false; }   // (HS_LIB_FALLBACK is empty: the core never asks)

inline uint64_t PageSize() { SYSTEM_INFO si; GetSystemInfo(&si); return si.dwPageSize; }
inline uint64_t AllocGranularity() { SYSTEM_INFO si; GetSystemInfo(&si); return si.dwAllocationGranularity; }
inline void* AllocAt(uint64_t at, size_t n) { return VirtualAlloc(reinterpret_cast<void*>(at), n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }
inline void CodePage(void* page, size_t n, bool writable) {
    DWORD old; VirtualProtect(page, n, writable ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ, &old);
    if (!writable) FlushInstructionCache(GetCurrentProcess(), page, n);
}
inline bool MakeWritable(void* p, size_t n, unsigned long* old) {
    DWORD o;
    bool ok = VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &o) != 0;
    *old = o;
    return ok;
}
inline void Restore(void* p, size_t n, unsigned long old) {
    DWORD o; VirtualProtect(p, n, static_cast<DWORD>(old), &o);
    FlushInstructionCache(GetCurrentProcess(), p, n);
}
inline uint64_t MainBase() { return reinterpret_cast<uint64_t>(GetModuleHandleA(nullptr)); }
inline void ImageRange(uint64_t base, uint64_t* lo, uint64_t* hi) {
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    *lo = base; *hi = base + nt->OptionalHeader.SizeOfImage;
}
inline bool MapImage(const char* path, uint64_t* base, char* err, size_t cap) {
    HMODULE m = LoadLibraryExA(path, nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!m) { DWORD e = GetLastError(); snprintf(err, cap, "error %lu, %s", e, ErrText(e)); return false; }
    *base = reinterpret_cast<uint64_t>(m) & ~3ull;
    return true;
}

// A vectored handler, installed only while an HsmlInit runs (g++ has no __try). It sees the exception first, reports it
// and lets it go on (EXCEPTION_CONTINUE_SEARCH): HSML does not try to survive it
inline CrashReport& CrashTo() { static CrashReport r; return r; }
inline LONG CALLBACK CrashVeh(EXCEPTION_POINTERS* e) {
    const EXCEPTION_RECORD* r = e->ExceptionRecord;
    const char* what;
    switch (r->ExceptionCode) {   // fatal ones only: not C++ throws (0xe06d7363), not breakpoints
        case EXCEPTION_ACCESS_VIOLATION: what = "access violation"; break;
        case EXCEPTION_ILLEGAL_INSTRUCTION: what = "illegal instruction"; break;
        case EXCEPTION_STACK_OVERFLOW: what = "stack overflow"; break;
        case EXCEPTION_INT_DIVIDE_BY_ZERO: what = "integer divide by zero"; break;
        case EXCEPTION_PRIV_INSTRUCTION: what = "privileged instruction"; break;
        case EXCEPTION_IN_PAGE_ERROR: what = "in-page error"; break;
        default: return EXCEPTION_CONTINUE_SEARCH;
    }
    uint64_t at = reinterpret_cast<uint64_t>(r->ExceptionAddress), off = at, mb = 0;
    char path[MAX_PATH] = "no module";
    if (ModuleOf(r->ExceptionAddress, path, MAX_PATH, &mb)) off = at - mb;
    const char* file = strrchr(path, '\\') ? strrchr(path, '\\') + 1 : path;
    char detail[64] = "";
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2)
        snprintf(detail, sizeof detail, ", %s %llx", r->ExceptionInformation[0] == 1 ? "writing" : r->ExceptionInformation[0] == 8 ? "running" : "reading",
                 static_cast<unsigned long long>(r->ExceptionInformation[1]));
    char text[160];
    snprintf(text, sizeof text, "exception %08lx (%s%s)", r->ExceptionCode, what, detail);
    if (CrashTo()) CrashTo()(text, at, file, off);
    return EXCEPTION_CONTINUE_SEARCH;
}
inline void* CrashGuardOn(CrashReport report) { CrashTo() = report; return AddVectoredExceptionHandler(1, CrashVeh); }
inline void CrashGuardOff(void* guard) { if (guard) RemoveVectoredExceptionHandler(guard); }

// The named mutex also keeps out a HSML 1.x loader (dbghelp.dll / winmm.dll with the loader built in) that runs in the
// same process. Kept open for the process's life
inline bool FirstInProcess() {
    char name[64];
    snprintf(name, sizeof name, "Local\\hsml-%lu", GetCurrentProcessId());
    HANDLE m = CreateMutexA(nullptr, FALSE, name);
    return m && GetLastError() != ERROR_ALREADY_EXISTS;
}

}  // namespace os
