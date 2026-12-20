// A freestanding Windows DLL for the PE loader's test (built by `sh build.sh linux test-pe` with mingw's ucrt g++:
// no CRT, no TLS, one import library of its own; see build.sh). Variants by macro:
//   (none)     the good mod: logs what it finds (relocated pointer, base, last error), calls an unbridged API function
//   NULLINIT   HsmlInit writes through a null pointer
//   FAKEIMP    imports <FAKEIMP> from KERNEL32.dll, which Windows never had: the loader must refuse it by name
//   ORDIMP     imports KERNEL32.dll by ordinal 77
//   NOINIT     no HsmlInit export (a DLL that is not a HSML mod: the loader unloads it)
//   DMCRASH    DllMain writes through a null pointer (after the marker)
//   DMFALSE    DllMain returns FALSE (after the marker): the load is refused
//   ROLE_DM    (with OWNDLL) DllMain opens a file handle, a Find handle and a stream, then returns FALSE; with DMFREAD it
//              instead opens a stream and freads into address 8: the fault is in libc, inside the shim, with files.cpp's lock held
//   HDRWRITE   HsmlInit writes to the first byte of the image (the PE headers, which must be read-only)
//   HOOKDLL    HsmlInit hooks the stand-in's f_80001000 (adds 20000 to what the chain behind it returns) and f_80001200
//              (checks its four arguments, adds 5); with HOOKFAIL it then returns 0, so the core must take the hooks out;
//              with HOOKTWICE it hooks f_80001000 a second time too (adds 300)
//   APIDLL     HsmlInit uses the rest of the API: version and size, HostOf (called, and hooked through HookHost), null detours
//              (refused), HostSym (a function with 8 arguments, data; HookHost of that function: its detour must get all
//              eight arguments and adds 1000),
//              a name that is not there), HookHost (hos_scale: adds 1), Log and LogLevel, the four menu functions
//   TLSDLL     a native static TLS directory (hand-made: mingw g++ emulates thread_local, and there is no CRT): an int
//              counter that starts at 7 in the template, 64 bytes of zero fill, and a TLS callback. The callback and
//              DllMain append "<who> reason <n> cnt <value of the counter on this thread>" to the file tls-events; HsmlInit
//              hooks f_80001000 with a detour that adds 1 to the counter and logs it and the first zero-fill int.
//              With TLSCRASH the callback writes through a null pointer on DLL_PROCESS_ATTACH. (DMFALSE works with it.)
//   HOOKMANY   HsmlInit hooks f_80001000 until Hook refuses (the thunk pool is full: two thunks a hook), then hooks
//              f_80001200 once more and logs what Hook answered; with POOLODD it first takes one thunk (HostSym), so the
//              pool is left with one thunk or none, whichever the API bridges used (the cases below run both)
//   SHIMDLL    HsmlInit calls a representative of each shim group (KERNEL32 memory, sync, time, WriteProcessMemory and
//              RtlLookupFunctionEntry; the UCRT string and onexit sets; bcrypt's BCryptHash) and logs each result as a
//              "[shimdll] ..." line that check.sh compares with the contract.
//   FILEDLL    HsmlInit works on files: reads, writes and lists "Config.INI" in its mod folder (which is config.ini on disk),
//              CreateFile/ReadFile/WriteFile/Find*/GetFileAttributes in the A and W forms and the CRT's fopen family, tries
//              paths that lead out of the game and mod folders (all must fail, with the Windows error), and reads what
//              GetModuleHandleW(NULL) and the PEB hand out as the main image. Each result is a "[filedll] ..." line.
//   OWNDLL     (built twice: ROLE_OWN and ROLE_USR) who may use an open stream or handle. The owner opens a CRT stream, a
//              CreateFile handle and a Find handle in its mod folder, tells their values in share.txt and, once the stand-in calls
//              the f_80001000 it hooks (after every HsmlInit), uses them again. The other mod reads share.txt, tries the
//              three on its own (all refused, "[ownusr] ..."), uses its own, and uses its own and ones it made through a call
//              whose return address lies outside every DLL (a stub it builds: an unattributable caller, let through).
// Every variant's DllMain writes the file MARK in the current directory (raw Linux syscalls: this DLL runs on Linux),
// so a test can tell that process-attach ran (the file is there) or did not (it is not).
#include "hsml.h"

#ifndef MARK
#define MARK "marker-good"
#endif

extern "C" {
__declspec(dllimport) unsigned long GetLastError(void);
__declspec(dllimport) void SetLastError(unsigned long);
#ifdef FAKEIMP
__declspec(dllimport) void* FAKEIMP(void);
#endif
#ifdef ORDIMP
__declspec(dllimport) void* HsmlTestOrdinal(void);
#endif
extern char __ImageBase;
}

[[maybe_unused]] static int g_val = 42;
__attribute__((used)) static int* g_ptr = &g_val;                  // needs a base relocation: its value is an address inside the image
[[maybe_unused]] static const char* const g_str = "relocated string";

// (mingw's long is 32 bits: the syscall arguments are long long)
static long long sc(long long n, long long a, long long b, long long c, long long d) {
    register long long r10 asm("r10") = d;
    long long r;
    asm volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return r;
}

[[maybe_unused]] static char* put(char* o, const char* s) { while (*s) *o++ = *s++; return o; }
[[maybe_unused]] static char* putn(char* o, unsigned long long v, int base) {
    char t[24]; int n = 0;
    do { t[n++] = "0123456789abcdef"[v % static_cast<unsigned>(base)]; v /= static_cast<unsigned>(base); } while (v);
    while (n) *o++ = t[--n];
    return o;
}

#if defined(HOOKDLL) || defined(APIDLL) || defined(TLSDLL) || defined(HOOKMANY)
typedef unsigned long long u64;
// (a Windows x64 function: what mingw makes of any function here. HSML must reach it through a SysV-callable bridge)
typedef u64 (*Fn4)(void*, u64, u64, u64);
static Fn4 g_next1000, g_next1000b, g_next1200;
[[maybe_unused]] static u64 Det1000(void* c, u64 a, u64 b, u64 d) { return g_next1000(c, a, b, d) + 20000; }
[[maybe_unused]] static u64 Det1200(void* c, u64 a, u64 b, u64 d) {
    u64 r = g_next1200(c, a, b, d) + 5;   // (the trampoline carries all four arguments on)
    return (a == 2 && b == 3 && d == 4 && static_cast<u64*>(c)[0] == 1) ? r : 0;
}
[[maybe_unused]] static u64 Det1000b(void* c, u64 a, u64 b, u64 d) { return g_next1000b(c, a, b, d) + 300; }
typedef u64 (*Fn8)(u64, u64, u64, u64, u64, u64, u64, u64);
typedef u64 (*Fn4h)(u64, u64, u64, u64);
static Fn4h g_nextScale;
typedef u64 (*Fn1)(void*);
static Fn1 g_nextOf;
[[maybe_unused]] static u64 DetOf(void* c) { return g_nextOf(c) + 100; }
static Fn8 g_nextSum8;
static void (*g_apiLog)(const char*, const char*);
// hos_sum8's detour: all eight arguments must arrive (the host calls it System V: five and six in r8 and r9, seven and eight on the stack)
[[maybe_unused]] static u64 DetSum8(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g, u64 h) {
    char m[96], *o = put(m, "hos_sum8 detour got ");
    u64 v[8] = {a, b, c, d, e, f, g, h};
    for (int i = 0; i < 8; i++) { o = putn(o, v[i], 10); if (i < 7) o = put(o, " "); }
    *o = 0; g_apiLog("apidll", m);
    return g_nextSum8(a, b, c, d, e, f, g, h) + 1000;
}
[[maybe_unused]] static u64 DetScale(u64 a, u64 b, u64 c, u64 d) { return g_nextScale(a, b, c, d) + 1; }
#endif

#ifdef SHIMDLL
typedef unsigned long long (*FnP)(void*);
static FnP g_nextPass;
static unsigned long long DetPass(void* c) { return g_nextPass(c); }
typedef unsigned long long u64;
extern "C" {
// (the import library each of these comes from is in build.sh: KERNEL32.dll, the two UCRT sets and bcrypt.dll)
__declspec(dllimport) void* VirtualAlloc(void*, u64, unsigned, unsigned);
__declspec(dllimport) int VirtualProtect(void*, u64, unsigned, unsigned*);
__declspec(dllimport) int VirtualFree(void*, u64, unsigned);
__declspec(dllimport) void InitializeSRWLock(void*);
__declspec(dllimport) void AcquireSRWLockExclusive(void*);
__declspec(dllimport) void ReleaseSRWLockExclusive(void*);
__declspec(dllimport) unsigned char TryAcquireSRWLockExclusive(void*);
__declspec(dllimport) void InitializeCriticalSection(void*);
__declspec(dllimport) void EnterCriticalSection(void*);
__declspec(dllimport) int TryEnterCriticalSection(void*);
__declspec(dllimport) void LeaveCriticalSection(void*);
__declspec(dllimport) void DeleteCriticalSection(void*);
__declspec(dllimport) unsigned TlsAlloc(void);
__declspec(dllimport) int TlsSetValue(unsigned, void*);
__declspec(dllimport) void* TlsGetValue(unsigned);
__declspec(dllimport) int TlsFree(unsigned);
__declspec(dllimport) u64 GetTickCount64(void);
__declspec(dllimport) void Sleep(unsigned);
__declspec(dllimport) void* GetCurrentProcess(void);
__declspec(dllimport) int WriteProcessMemory(void*, void*, const void*, u64, u64*);
__declspec(dllimport) u64 RtlLookupFunctionEntry(u64, u64*, void*);
__declspec(dllimport) void* CreateFileMappingA(void*, void*, unsigned, unsigned, unsigned, const char*);
__declspec(dllimport) void* MapViewOfFile(void*, unsigned, unsigned, unsigned, u64);
__declspec(dllimport) int UnmapViewOfFile(void*);
__declspec(dllimport) int CloseHandle(void*);
__declspec(dllimport) int __stdio_common_vsprintf(u64, char*, u64, const char*, void*, char*);
__declspec(dllimport) int __stdio_common_vfprintf(u64, void*, const char*, void*, char*);
__declspec(dllimport) void* __acrt_iob_func(unsigned);
__declspec(dllimport) int strncmp(const char*, const char*, u64);
__declspec(dllimport) u64 strcspn(const char*, const char*);
struct OnexitTable { void* first; void* last; void* end; };
__declspec(dllimport) int _initialize_onexit_table(OnexitTable*);
__declspec(dllimport) int _register_onexit_function(OnexitTable*, int (*)(void));
__declspec(dllimport) int _execute_onexit_table(OnexitTable*);
__declspec(dllimport) unsigned BCryptHash(void*, unsigned char*, unsigned, unsigned char*, unsigned, unsigned char*, unsigned);
}
// The lowest free file descriptor (open and close /dev/null): a leak of descriptors moves it up.
static long long probe_fd() { long long fd = sc(2, reinterpret_cast<long long>("/dev/null"), 0, 0, 0); if (fd >= 0) sc(3, fd, 0, 0, 0); return fd; }
static int vs(u64 opts, char* buf, u64 n, const char* fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = __stdio_common_vsprintf(opts, buf, n, fmt, nullptr, reinterpret_cast<char*>(ap));
    __builtin_va_end(ap);
    return r;
}
static int vf(u64 opts, void* stream, const char* fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = __stdio_common_vfprintf(opts, stream, fmt, nullptr, reinterpret_cast<char*>(ap));
    __builtin_va_end(ap);
    return r;
}
static unsigned long long vm_bytes() {   // the first number of /proc/self/statm is the address space in pages
    char t[64]; long long fd = sc(2, reinterpret_cast<long long>("/proc/self/statm"), 0, 0, 0);
    if (fd < 0) return 0;
    long long n = sc(0, fd, reinterpret_cast<long long>(t), 63, 0); sc(3, fd, 0, 0, 0);
    unsigned long long v = 0;
    for (long long i = 0; i < n && t[i] >= '0' && t[i] <= '9'; i++) v = v * 10 + static_cast<unsigned>(t[i] - '0');
    return v * 4096;
}
static char g_bigfmt[130000];
static char g_exitOrder[8];
static int g_exitN;
static int ExitA(void) { g_exitOrder[g_exitN++] = '1'; return 0; }
static int ExitB(void) { g_exitOrder[g_exitN++] = '2'; return 0; }
static int ExitC(void) { g_exitOrder[g_exitN++] = '3'; return 0; }
static char g_wbuf[16] = "AAAAAAAA";
static u64 g_srw, g_cs[5];
static char* hex2(char* o, unsigned v) { *o++ = "0123456789abcdef"[(v >> 4) & 15]; *o++ = "0123456789abcdef"[v & 15]; return o; }
static char* hex8(char* o, unsigned v) { for (int i = 28; i >= 0; i -= 4) *o++ = "0123456789abcdef"[(v >> i) & 15]; return o; }
#endif

#ifdef FILEDLL
typedef unsigned long long u64;
typedef unsigned short u16;
extern "C" {
__declspec(dllimport) void* CreateFileW(const u16*, unsigned, unsigned, void*, unsigned, unsigned, void*);
__declspec(dllimport) void* CreateFileA(const char*, unsigned, unsigned, void*, unsigned, unsigned, void*);
__declspec(dllimport) int ReadFile(void*, void*, unsigned, unsigned*, void*);
__declspec(dllimport) int WriteFile(void*, const void*, unsigned, unsigned*, void*);
__declspec(dllimport) void* FindFirstFileW(const u16*, void*);
__declspec(dllimport) void* FindFirstFileA(const char*, void*);
__declspec(dllimport) int FindNextFileW(void*, void*);
__declspec(dllimport) int FindNextFileA(void*, void*);
__declspec(dllimport) int FindClose(void*);
__declspec(dllimport) unsigned GetFileAttributesW(const u16*);
__declspec(dllimport) unsigned GetFileAttributesA(const char*);
__declspec(dllimport) int CloseHandle(void*);
__declspec(dllimport) void* GetModuleHandleW(const u16*);
struct CFile;
__declspec(dllimport) CFile* fopen(const char*, const char*);
__declspec(dllimport) int fclose(CFile*);
__declspec(dllimport) u64 fread(void*, u64, u64, CFile*);
__declspec(dllimport) char* fgets(char*, int, CFile*);
__declspec(dllimport) int _fseeki64(CFile*, long long, int);
__declspec(dllimport) long long _ftelli64(CFile*);
__declspec(dllimport) CFile* __acrt_iob_func(unsigned);
}
static void* const BAD = reinterpret_cast<void*>(~0ull);
static char g_mod[512];                  // the mod folder: HsmlInit's dir
static char g_pb[4][640];
static u16 g_wb[4][640];
static int g_pi;
#ifndef ROLE_DM   // the refusing DLL needs none of these
static const char* M(const char* rel) { char* o = g_pb[g_pi++ & 3]; char* e = put(o, g_mod); e = put(e, rel); *e = 0; return o; }
static const u16* W(const char* s) { u16* o = g_wb[g_pi++ & 3]; u16* e = o; while (*s) *e++ = static_cast<unsigned char>(*s++); *e = 0; return o; }
static void* opn(bool wide, const char* p, unsigned acc, unsigned disp) {
    return wide ? CreateFileW(W(p), acc, 7, nullptr, disp, 0x80, nullptr) : CreateFileA(p, acc, 7, nullptr, disp, 0x80, nullptr);
}
// opens and closes: "ok", or "error <the Windows error>"
static char* verdict(char* o, bool wide, const char* p, unsigned acc, unsigned disp) {
    SetLastError(0);
    void* h = opn(wide, p, acc, disp);
    unsigned e = GetLastError();
    if (h != BAD) { CloseHandle(h); return put(o, "ok"); }
    o = put(o, "error "); return putn(o, e, 10);
}
static char* attrs(char* o, bool wide, const char* p) {
    SetLastError(0);
    unsigned a = wide ? GetFileAttributesW(W(p)) : GetFileAttributesA(p);
    unsigned e = GetLastError();
    if (a == 0xffffffffu) { o = put(o, "error "); return putn(o, e, 10); }
    o = put(o, "0x"); return putn(o, a, 16);
}
// reads a whole small file; the number of bytes, or -1
static int slurp(bool wide, const char* p, char* buf, unsigned cap) {
    void* h = opn(wide, p, 0x80000000u, 3);
    if (h == BAD) return -1;
    unsigned got = 0;
    int ok = ReadFile(h, buf, cap - 1, &got, nullptr);
    CloseHandle(h);
    if (!ok) return -1;
    buf[got] = 0;
    return static_cast<int>(got);
}
static bool spit(bool wide, const char* p, unsigned disp, const char* text) {
    void* h = opn(wide, p, 0x40000000u, disp);
    if (h == BAD) return false;
    unsigned n = 0, len = 0; while (text[len]) len++;
    int ok = WriteFile(h, text, len, &n, nullptr);
    CloseHandle(h);
    return ok && n == len;
}
#endif
alignas(8) static char g_fd[600];        // WIN32_FIND_DATAW (592 bytes) or WIN32_FIND_DATAA (320)
static char* list(char* o, bool wide, const char* pat) {   // the matches of a pattern: [name size attributes], then how the listing ended
    SetLastError(0);
    void* h = wide ? FindFirstFileW(W(pat), g_fd) : FindFirstFileA(pat, g_fd);
    if (h == BAD) { unsigned e = GetLastError(); o = put(o, "error "); return putn(o, e, 10); }
    for (int n = 0; n < 50; n++) {
        if (n) *o++ = ',';
        *o++ = '[';
        if (wide) { const u16* w = reinterpret_cast<const u16*>(g_fd + 44); while (*w) *o++ = static_cast<char>(*w++); }
        else o = put(o, g_fd + 44);
        o = put(o, " size "); o = putn(o, *reinterpret_cast<unsigned*>(g_fd + 32), 10);
        o = put(o, " attr 0x"); o = putn(o, *reinterpret_cast<unsigned*>(g_fd), 16); *o++ = ']';
        SetLastError(0);
        int more = wide ? FindNextFileW(h, g_fd) : FindNextFileA(h, g_fd);
        if (!more) { unsigned e = GetLastError(); o = put(o, " then error "); o = putn(o, e, 10); break; }
    }
    FindClose(h);
    return o;
}
// What a path that must lead nowhere does: open to read, CREATE_ALWAYS, TRUNCATE_EXISTING, its attributes, A form then W form.
static void refused(const HsmlApi* api, const char* label, const char* p) {
    char b[512], *o = put(b, label); o = put(o, ": read ");
    o = verdict(o, false, p, 0x80000000u, 3); *o++ = '/'; o = verdict(o, true, p, 0x80000000u, 3);
    o = put(o, ", create "); o = verdict(o, false, p, 0x40000000u, 2); *o++ = '/'; o = verdict(o, true, p, 0x40000000u, 2);
    o = put(o, ", truncate "); o = verdict(o, false, p, 0x40000000u, 5); *o++ = '/'; o = verdict(o, true, p, 0x40000000u, 5);
    o = put(o, ", attributes "); o = attrs(o, false, p); *o++ = '/'; o = attrs(o, true, p);
    *o = 0; api->Log("filedll", b);
}
extern "C" __declspec(dllimport) int __stdio_common_vfprintf(u64, void*, const char*, void*, char*);
static int fwr(CFile* f, const char* fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = __stdio_common_vfprintf(0, f, fmt, nullptr, reinterpret_cast<char*>(ap));
    __builtin_va_end(ap);
    return r;
}
static const char* ftry(const char* p, const char* mode) { CFile* f = fopen(p, mode); if (!f) return "NULL"; fclose(f); return "ok"; }
// What a write at a path does (round 3: only the calling DLL's own mod folder takes one): CreateFile with a write access (CREATE_ALWAYS,
// CREATE_NEW, a plain write open), a creating or truncating disposition with a read access (OPEN_ALWAYS, TRUNCATE_EXISTING), fopen w, a, r+
static void writes(const HsmlApi* api, const char* label, const char* fresh, const char* existing) {
    char b[700], *o = put(b, label);
    o = put(o, ": CREATE_NEW "); o = verdict(o, false, fresh, 0x40000000u, 1);
    o = put(o, ", create "); o = verdict(o, false, fresh, 0x40000000u, 2); *o++ = '/'; o = verdict(o, true, fresh, 0x40000000u, 2);
    o = put(o, ", OPEN_ALWAYS read "); o = verdict(o, true, fresh, 0x80000000u, 4);
    o = put(o, ", truncate "); o = verdict(o, false, existing, 0x40000000u, 5);
    o = put(o, ", write open "); o = verdict(o, true, existing, 0x40000000u, 3);
    o = put(o, ", fopen w "); o = put(o, ftry(fresh, "w")); o = put(o, ", a "); o = put(o, ftry(fresh, "a")); o = put(o, ", r+ "); o = put(o, ftry(existing, "r+"));
    o = put(o, ", w over the old one "); o = put(o, ftry(existing, "wb"));
    *o = 0; api->Log("filedll", b);
}
#endif

#ifdef TLSDLL
extern "C" {
unsigned _tls_index = 0;                                 // the loader writes the slot here
extern char __tls_start__ asm("___tls_start__");         // the linker's bounds of the .tls section (the template)
extern char __tls_end__ asm("___tls_end__");
}
__attribute__((section(".tls"), used)) static int tls_cnt = 7;
// this thread's block: gs:[0x58] is the TLS array, entry _tls_index the block, the template at its start
static char* tls_block() {
    char* arr; asm volatile("movq %%gs:0x58,%0" : "=r"(arr));
    return *reinterpret_cast<char**>(arr + 8ull * _tls_index);
}
static int* tls_counter() { return reinterpret_cast<int*>(tls_block() + (&reinterpret_cast<char&>(tls_cnt) - &__tls_start__)); }
static int* tls_fill() { return reinterpret_cast<int*>(tls_block() + (&__tls_end__ - &__tls_start__)); }   // (SizeOfZeroFill 64)
static void tls_event(const char* who, unsigned long reason) {
    char b[96], *o = put(b, who); o = put(o, " reason "); o = putn(o, reason, 10); o = put(o, " cnt "); o = putn(o, static_cast<unsigned>(*tls_counter()), 10); *o++ = '\n';
    long long fd = sc(257, -100, reinterpret_cast<long long>("tls-events"), 0x441, 0644);   // O_WRONLY|O_CREAT|O_APPEND
    if (fd >= 0) { sc(1, fd, reinterpret_cast<long long>(b), o - b, 0); sc(3, fd, 0, 0, 0); }
}
static void __stdcall TlsCb(void*, unsigned long reason, void*) {
#ifdef TLSCRASH
    if (reason == 1) *static_cast<volatile int*>(nullptr) = 1;
#endif
    tls_event("tls-callback", reason);
}
__attribute__((used)) static void (__stdcall* const g_tlsCbs[])(void*, unsigned long, void*) = {TlsCb, nullptr};
struct TlsDir { u64 start, end, index, callbacks; unsigned zeroFill, chars; };
extern "C" { __attribute__((section(".rdata$T"))) extern const TlsDir _tls_used; }
__attribute__((used, section(".rdata$T"))) extern const TlsDir _tls_used = {
    reinterpret_cast<u64>(&__tls_start__), reinterpret_cast<u64>(&__tls_end__), reinterpret_cast<u64>(&_tls_index),
    reinterpret_cast<u64>(g_tlsCbs), 64, 0};
[[maybe_unused]] static const HsmlApi* g_tlsApi;
[[maybe_unused]] static Fn4 g_nextT;
[[maybe_unused]] static u64 DetT(void* c, u64 a, u64 b, u64 d) {
    int v = ++*tls_counter();
    char m[96], *o = put(m, "f_80001000: counter now "); o = putn(o, static_cast<unsigned>(v), 10);
    o = put(o, ", fill "); o = putn(o, static_cast<unsigned>(*tls_fill()), 10); *o = 0;
    g_tlsApi->Log("tlsdll", m);
    return g_nextT(c, a, b, d);
}
#endif
#ifdef HOOKMANY
static u64 DetMany(void*, u64, u64, u64) { return 777; }   // (never calls on: nothing here needs the trampolines)
#endif

#ifdef OWNDLL
typedef unsigned long long u64;
extern "C" {
__declspec(dllimport) void* CreateFileA(const char*, unsigned, unsigned, void*, unsigned, unsigned, void*);
__declspec(dllimport) int ReadFile(void*, void*, unsigned, unsigned*, void*);
__declspec(dllimport) int WriteFile(void*, const void*, unsigned, unsigned*, void*);
__declspec(dllimport) void* FindFirstFileA(const char*, void*);
__declspec(dllimport) int FindNextFileA(void*, void*);
__declspec(dllimport) int FindClose(void*);
__declspec(dllimport) int CloseHandle(void*);
__declspec(dllimport) void* VirtualAlloc(void*, u64, unsigned, unsigned);
struct CFile;
__declspec(dllimport) CFile* fopen(const char*, const char*);
__declspec(dllimport) int fclose(CFile*);
__declspec(dllimport) u64 fread(void*, u64, u64, CFile*);
__declspec(dllimport) char* fgets(char*, int, CFile*);
__declspec(dllimport) int _fseeki64(CFile*, long long, int);
__declspec(dllimport) long long _ftelli64(CFile*);
__declspec(dllimport) int __stdio_common_vfprintf(u64, void*, const char*, void*, char*);
}
static void* const BAD = reinterpret_cast<void*>(~0ull);
static char g_mod[512];
static char g_pb[4][640];
static int g_pi;
[[maybe_unused]] static const char* M(const char* rel) { char* o = g_pb[g_pi++ & 3]; char* e = put(o, g_mod); e = put(e, rel); *e = 0; return o; }
[[maybe_unused]] static int fwr(CFile* f, const char* fmt, ...) {
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int r = __stdio_common_vfprintf(0, f, fmt, nullptr, reinterpret_cast<char*>(ap));
    __builtin_va_end(ap);
    return r;
}
#ifndef DMFREAD   // (the fread-fault variant opens no Find handle)
alignas(8) static char g_fd[600];   // WIN32_FIND_DATAA (320)
#endif
#ifndef ROLE_DM
static const HsmlApi* g_api;
#endif
#ifdef ROLE_OWN
#define WHO "ownown"
#else
#define WHO "ownusr"
#endif
// a result: "<n>" or "NULL"; the Windows error after a failed handle call
#ifndef ROLE_DM
static char* num(char* o, long long v) { if (v < 0) { *o++ = '-'; v = -v; } return putn(o, static_cast<u64>(v), 10); }
static char* err(char* o, unsigned long e) { o = put(o, " error "); return putn(o, e, 10); }
#endif
// What was opened: a stream, a file handle, a Find handle
struct Mine { CFile* s; void* h; void* f; };
#ifdef ROLE_OWN
static Mine g_mine;   // the owner's
#endif
#ifdef ROLE_OWN
typedef u64 (*FnO)(void*, u64, u64, u64);
static FnO g_nextO;
static u64 DetOwn(void* c, u64 a, u64 b, u64 d) {
    static bool done;
    if (!done) {
        done = true;
        char out[512], *o, buf[32];
        // the stream: where it stands (the other mod's reads must not have moved it), a read, a write, the close
        long long tl = _ftelli64(g_mine.s);
        u64 r = fread(buf, 1, 4, g_mine.s); buf[r < 31 ? r : 31] = 0;
        _fseeki64(g_mine.s, 0, 0);
        int w = fwr(g_mine.s, "Z");
        int c1 = fclose(g_mine.s);
        o = put(out, "owner later: stream tell "); o = num(o, tl); o = put(o, " fread "); o = num(o, static_cast<long long>(r)); o = put(o, " ["); o = put(o, buf); o = put(o, "] printf "); o = num(o, w);
        o = put(o, " fclose "); o = num(o, c1);
        // the handle: its position, a write, the close
        unsigned got = 0; int rf = ReadFile(g_mine.h, buf, 4, &got, nullptr); buf[got < 31 ? got : 31] = 0;
        unsigned put1 = 0; int wf = WriteFile(g_mine.h, "Q", 1, &put1, nullptr);
        int ch = CloseHandle(g_mine.h);
        o = put(o, "; handle ReadFile "); o = num(o, rf); o = put(o, " ["); o = put(o, buf); o = put(o, "] WriteFile "); o = num(o, wf); o = put(o, " CloseHandle "); o = num(o, ch);
        // the Find handle: the next entry is still there, then the end, then the close
        SetLastError(0); int n1 = FindNextFileA(g_mine.f, g_fd);
        SetLastError(0); int n2 = FindNextFileA(g_mine.f, g_fd); unsigned long e2 = GetLastError();
        int cf = FindClose(g_mine.f);
        o = put(o, "; find next "); o = num(o, n1); o = put(o, " then "); o = num(o, n2); o = err(o, e2); o = put(o, " close "); o = num(o, cf);
        *o = 0; g_api->Log(WHO, out);
    }
    return g_nextO(c, a, b, d);
}
#endif
#ifdef ROLE_USR
// A call whose return address is in no DLL: a stub of our own (an executable page), a Win64 function that calls `fn` with the
// first four arguments as given and the fifth (a stack argument: ReadFile's overlapped, CreateFileA's disposition) = fifth,
// the sixth = 0x80 and the seventh = 0.
static void* stub(void* fn, unsigned char fifth) {
    static unsigned char* page; static int used;
    if (!page) page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, 0x3000, 0x40));
    unsigned char* p = page + 64 * used++;
    static const unsigned char code[] = {
        0x48, 0x83, 0xEC, 0x38,                                  // sub rsp, 0x38
        0x48, 0xC7, 0x44, 0x24, 0x20, 0x00, 0x00, 0x00, 0x00,    // mov qword [rsp+0x20], fifth
        0x48, 0xC7, 0x44, 0x24, 0x28, 0x80, 0x00, 0x00, 0x00,    // mov qword [rsp+0x28], 0x80
        0x48, 0xC7, 0x44, 0x24, 0x30, 0x00, 0x00, 0x00, 0x00,    // mov qword [rsp+0x30], 0
        0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,                      // mov rax, fn
        0xFF, 0xD0,                                              // call rax
        0x48, 0x83, 0xC4, 0x38,                                  // add rsp, 0x38
        0xC3 };
    for (unsigned i = 0; i < sizeof code; i++) p[i] = code[i];
    p[9] = fifth;
    u64 a = reinterpret_cast<u64>(fn);
    for (int i = 0; i < 8; i++) p[33 + i] = static_cast<unsigned char>(a >> (8 * i));
    return p;
}
static u64 hexval(const char* s) { u64 v = 0; for (;; s++) { char c = *s; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (d < 0) return v; v = v * 16 + static_cast<u64>(d); } }
typedef CFile* (*FOpen)(const char*, const char*);
typedef int (*FClose)(CFile*);
typedef u64 (*FRead)(void*, u64, u64, CFile*);
typedef void* (*FCreate)(const char*, unsigned, unsigned, void*, unsigned, unsigned, void*);
typedef int (*FRF)(void*, void*, unsigned, unsigned*, void*);
typedef int (*FCH)(void*);
typedef void* (*FFF)(const char*, void*);
typedef int (*FFN)(void*, void*);
#endif
#endif

extern "C" int __stdcall DllMain(void*, unsigned long reason, void*) {
    if (reason == 1) {
        long long fd = sc(257, -100, static_cast<long long>(reinterpret_cast<unsigned long long>(MARK)), 0x241, 0644);   // openat(AT_FDCWD, MARK, O_WRONLY|O_CREAT|O_TRUNC)
        if (fd >= 0) { sc(3, fd, 0, 0, 0); }                                    // close
#ifdef TLSDLL
        tls_event("DllMain", reason);
#endif
#ifdef DMCRASH
        *static_cast<volatile int*>(nullptr) = 1;
#endif
#ifdef DMFALSE
        return 0;
#endif
#if defined(ROLE_DM) && defined(DMFREAD)
        fread(reinterpret_cast<void*>(8), 1, 1, fopen("..\\mods\\04df\\own.txt", "rb"));
        return 0;   // (never reached)
#elif defined(ROLE_DM)
        // opens a file handle (the first of the process: 0x1000), a Find handle (0x1008) and a stream in the game folder, and
        // refuses its own load: files.cpp must close and drop all three before the image goes
        CreateFileA("..\\mods\\05dm\\own.txt", 0x80000000u, 7, nullptr, 3, 0x80, nullptr);
        FindFirstFileA("..\\mods\\05dm\\*.dat", g_fd);
        fopen("..\\mods\\05dm\\own.txt", "rb");
        return 0;
#endif
    }
    return 1;
}

#ifndef NOINIT
extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* dir) {
#ifdef HDRWRITE
    *static_cast<volatile char*>(&__ImageBase) = 'X';
    api->Log("alpha", "header page is writable");   // (never reached while the headers are read-only)
    return 1;
#endif
#ifdef NULLINIT
    *static_cast<volatile int*>(nullptr) = 1;
    return 1;
#elif defined(TLSDLL) && defined(INIT0)
    (void)api;
    return 0;   // (turned down by itself: the core must give the TLS slot back)
#elif defined(TLSDLL)
    g_tlsApi = api;
    g_nextT = reinterpret_cast<Fn4>(api->Hook("tlsdll", 0x80001000, reinterpret_cast<void*>(DetT)));
    api->Log("tlsdll", g_nextT ? "hooked" : "hook refused");
    { char m[48], *o = put(m, "tls index "); o = putn(o, _tls_index, 10); *o = 0; api->Log("tlsdll", m); }
    return g_nextT != nullptr;
#elif defined(HOOKMANY)
#ifdef POOLODD
    api->HostSym("hos_sum8");
#endif
    int n = 0;
    while (n < 5000 && api->Hook("hookmany", 0x80001000, reinterpret_cast<void*>(DetMany))) n++;
    void* last = api->Hook("hookmany", 0x80001200, reinterpret_cast<void*>(DetMany));
    char m[96], *o = put(m, "hooks until refusal: "); o = putn(o, static_cast<unsigned>(n), 10);
    o = put(o, ", then Hook(f_80001200) = "); o = putn(o, reinterpret_cast<u64>(last), 10); *o = 0;
    api->Log("hookmany", m);
    return 1;
#elif defined(HOOKDLL)
    g_next1000 = reinterpret_cast<Fn4>(api->Hook("hookdll", 0x80001000, reinterpret_cast<void*>(Det1000)));
    g_next1200 = reinterpret_cast<Fn4>(api->Hook("hookdll", 0x80001200, reinterpret_cast<void*>(Det1200)));
#ifdef HOOKTWICE
    g_next1000b = reinterpret_cast<Fn4>(api->Hook("hookdll", 0x80001000, reinterpret_cast<void*>(Det1000b)));
    if (!g_next1000b) return 0;
#endif
    api->Log("hookdll", g_next1000 && g_next1200 ? "both hooks went in" : "a hook was refused");
#ifdef HOOKFAIL
    return 0;
#else
    return g_next1000 && g_next1200;
#endif
#elif defined(APIDLL)
    char b[256], *o;
    o = put(b, "api version "); o = putn(o, api->version, 10); o = put(o, api->version == 4 ? ", ok" : ", WRONG");
    o = put(o, "; size "); o = putn(o, api->size, 10); o = put(o, api->size == sizeof(HsmlApi) ? ", the core's own" : ", WRONG");
    *o = 0; api->Log("apidll", b);
    // HostOf of a guest function is callable from Windows code, as HostSym's functions are (f_80001100 adds 7 to ctx[0])
    u64 f0 = api->HostOf(0x80001000), none = api->HostOf(0x1234), fo = api->HostOf(0x80001100);
    u64* pf = reinterpret_cast<u64*>(api->HostSym("hos_addr_f1000"));
    u64 ctx[4] = {5, 0, 0, 0};
    u64 viaOf = fo ? reinterpret_cast<Fn1>(fo)(ctx) : 0;
    o = put(b, "HostOf(f_80001100)(ctx) = "); o = putn(o, viaOf, 10);
    o = put(o, "; HostOf(f_80001000) "); o = put(o, f0 && pf && *pf != f0 ? "is a thunk, not the raw address" : "WRONG");
    o = put(o, "; HostOf(no such function) "); o = putn(o, none, 10);
    *o = 0; api->Log("apidll", b);
    // HostSym("a64_lookup"): its result is a host function the DLL calls with the Windows ABI (f_80001100: ctx[0] + 7)
    {
        typedef u64 (*Lookup)(u64);
        Lookup lk = reinterpret_cast<Lookup>(api->HostSym("a64_lookup"));
        u64 hit = lk ? lk(0x80001100) : 0, miss = lk ? lk(0x1234) : 1;
        u64 ctx2[4] = {5, 0, 0, 0};
        u64 viaLk = hit ? reinterpret_cast<Fn1>(hit)(ctx2) : 0;
        o = put(b, "HostSym(a64_lookup)(f_80001100)(ctx) = "); o = putn(o, viaLk, 10);
        o = put(o, "; (no such guest) "); o = putn(o, miss, 10);
        *o = 0; api->Log("apidll", b);
    }
    // null detours are refused before anything is hooked (f_80001000 and hos_sum8 must still run as before)
    void* nh = api->Hook("apidll", 0x80001000, nullptr);
    void* nhh = api->HookHost("apidll", api->HostSym("hos_sum8"), nullptr);
    o = put(b, "null detour: Hook "); o = putn(o, reinterpret_cast<u64>(nh), 10); o = put(o, ", HookHost "); o = putn(o, reinterpret_cast<u64>(nhh), 10);
    *o = 0; api->Log("apidll", b);
    // HookHost takes the wrapped HostOf address and hooks the function behind it
    g_nextOf = reinterpret_cast<Fn1>(api->HookHost("apidll", fo, reinterpret_cast<void*>(DetOf)));
    api->Log("apidll", g_nextOf ? "HookHost(HostOf(f_80001100)): in" : "HookHost(HostOf(f_80001100)): refused");
    Fn8 sum8 = reinterpret_cast<Fn8>(api->HostSym("hos_sum8"));
    o = put(b, "HostSym(hos_sum8)(1..8) = "); o = putn(o, sum8 ? sum8(1, 2, 3, 4, 5, 6, 7, 8) : 0, 10);
    *o = 0; api->Log("apidll", b);
    // hooked after the call above, so that call keeps its meaning (204, the unhooked function); the host's own call goes through it
    g_apiLog = api->Log;
    g_nextSum8 = reinterpret_cast<Fn8>(api->HookHost("apidll", api->HostSym("hos_sum8"), reinterpret_cast<void*>(DetSum8)));
    api->Log("apidll", g_nextSum8 ? "HookHost(hos_sum8): in" : "HookHost(hos_sum8): refused");
    const int* data = reinterpret_cast<const int*>(api->HostSym("hos_data"));
    o = put(b, "HostSym(hos_data) reads "); o = putn(o, data ? static_cast<unsigned>(*data) : 0, 16);
    o = put(o, "; HostSym(no_such_symbol) = "); o = putn(o, api->HostSym("no_such_symbol"), 10);
    *o = 0; api->Log("apidll", b);
    g_nextScale = reinterpret_cast<Fn4h>(api->HookHost("apidll", api->HostSym("hos_scale"), reinterpret_cast<void*>(DetScale)));
    api->Log("apidll", g_nextScale ? "HookHost(hos_scale): in" : "HookHost(hos_scale): refused");
    api->LogLevel("apidll", HSML_LOG_WARNING, "a warning through LogLevel");
    api->LogLevel("apidll", HSML_LOG_ERROR, "an error through LogLevel");
    int reg = api->MenuRegister("apidll", reinterpret_cast<const HsmlMenuPage*>(0xdeadbeefull));   // (a garbage pointer: never read)
    api->MenuOpenPage("apidll");
    o = put(b, "MenuRegister(garbage) = "); o = putn(o, static_cast<unsigned>(reg), 10);
    o = put(o, ", MenuIsOpen = "); o = putn(o, static_cast<unsigned>(api->MenuIsOpen()), 10);
    o = put(o, ", MenuTakesPad = "); o = putn(o, static_cast<unsigned>(api->MenuTakesPad()), 10);
    *o = 0; api->Log("apidll", b);
    return g_nextScale != 0 && g_nextOf != 0 && g_nextSum8 != 0;
#elif defined(OWNDLL)
    g_api = api;
    { u64 n = 0; while (dir[n] && n < 500) { g_mod[n] = dir[n]; n++; } g_mod[n] = 0; }
    char b[1024], *o;
#ifdef ROLE_USR
    char buf[64];
#endif
#ifdef ROLE_OWN
    { // open one of each in the own folder, tell the values (share.txt), and use them later (DetOwn, when the host runs its hooked function)
        g_mine.s = fopen(M("\\data.txt"), "r+");
        g_mine.h = CreateFileA(M("\\data2.txt"), 0xC0000000u, 7, nullptr, 3, 0x80, nullptr);
        g_mine.f = FindFirstFileA(M("\\*.dat"), g_fd);
        o = put(b, "S="); o = putn(o, reinterpret_cast<u64>(g_mine.s), 16); o = put(o, " H="); o = putn(o, reinterpret_cast<u64>(g_mine.h), 16);
        o = put(o, " F="); o = putn(o, reinterpret_cast<u64>(g_mine.f), 16); o = put(o, "\n"); *o = 0;
        void* sh = CreateFileA(M("\\share.txt"), 0x40000000u, 7, nullptr, 2, 0x80, nullptr);
        unsigned n = 0, len = 0; while (b[len]) len++;
        int ok = sh != BAD && WriteFile(sh, b, len, &n, nullptr) && n == len;
        if (sh != BAD) CloseHandle(sh);
        g_nextO = reinterpret_cast<FnO>(api->Hook(WHO, 0x80001000, reinterpret_cast<void*>(DetOwn)));
        o = put(b, "opened: stream "); o = put(o, g_mine.s ? "ok" : "NULL"); o = put(o, ", handle "); o = put(o, g_mine.h != BAD ? "ok" : "BAD");
        o = put(o, ", find "); o = put(o, g_mine.f != BAD ? "ok" : "BAD"); o = put(o, ", share.txt "); o = put(o, ok ? "ok" : "FAILED"); o = put(o, ", hook "); o = put(o, g_nextO ? "ok" : "refused");
        *o = 0; api->Log(WHO, b);
        return g_mine.s && g_mine.h != BAD && g_mine.f != BAD && ok && g_nextO;
    }
#else
    { // the other mod: the owner's values, from its folder
        void* sh = CreateFileA(M("\\..\\10ow\\share.txt"), 0x80000000u, 7, nullptr, 3, 0x80, nullptr);
        unsigned got = 0; buf[0] = 0;
        if (sh != BAD) { ReadFile(sh, buf, 63, &got, nullptr); CloseHandle(sh); buf[got] = 0; }
        CFile* os = nullptr; void* oh = BAD; void* of = BAD;
        for (const char* c = buf; *c; c++) {
            if (c[0] == 'S' && c[1] == '=') os = reinterpret_cast<CFile*>(hexval(c + 2));
            if (c[0] == 'H' && c[1] == '=') oh = reinterpret_cast<void*>(hexval(c + 2));
            if (c[0] == 'F' && c[1] == '=') of = reinterpret_cast<void*>(hexval(c + 2));
        }
        char rb[16] = {0}; unsigned n;
        { // the owner's stream
            u64 r = fread(rb, 1, 4, os);
            char* g = fgets(rb, 8, os);
            int sk = _fseeki64(os, 5, 0);
            long long tl = _ftelli64(os);
            int w = fwr(os, "Y");
            int cl = fclose(os);
            o = put(b, "other mod's stream: fread "); o = num(o, static_cast<long long>(r)); o = put(o, ", fgets "); o = put(o, g ? "text" : "NULL"); o = put(o, ", seek "); o = num(o, sk);
            o = put(o, ", tell "); o = num(o, tl); o = put(o, ", printf "); o = num(o, w); o = put(o, ", fclose "); o = num(o, cl);
            *o = 0; api->Log(WHO, b);
        }
        { // the owner's file handle
            SetLastError(0); int r = ReadFile(oh, rb, 4, &n, nullptr); unsigned long e1 = GetLastError();
            SetLastError(0); int w = WriteFile(oh, "Y", 1, &n, nullptr); unsigned long e2 = GetLastError();
            SetLastError(0); int c = CloseHandle(oh); unsigned long e3 = GetLastError();
            o = put(b, "other mod's handle: ReadFile "); o = num(o, r); o = err(o, e1); o = put(o, ", WriteFile "); o = num(o, w); o = err(o, e2); o = put(o, ", CloseHandle "); o = num(o, c); o = err(o, e3);
            *o = 0; api->Log(WHO, b);
        }
        { // the owner's Find handle
            SetLastError(0); int nx = FindNextFileA(of, g_fd); unsigned long e1 = GetLastError();
            SetLastError(0); int c = FindClose(of); unsigned long e2 = GetLastError();
            o = put(b, "other mod's find handle: FindNextFile "); o = num(o, nx); o = err(o, e1); o = put(o, ", FindClose "); o = num(o, c); o = err(o, e2);
            *o = 0; api->Log(WHO, b);
        }
    }
    { // its own: used by itself, then through the stub (an unattributable caller)
        CFile* s = fopen(M("\\own.txt"), "rb");
        void* h = CreateFileA(M("\\own.txt"), 0x80000000u, 7, nullptr, 3, 0x80, nullptr);
        void* f = FindFirstFileA(M("\\*.txt"), g_fd);
        char rb[16] = {0}; unsigned n = 0;
        u64 r = fread(rb, 1, 5, s); rb[r < 15 ? r : 15] = 0;
        int cs = fclose(s);
        int rh = ReadFile(h, buf, 5, &n, nullptr); buf[n < 63 ? n : 63] = 0;
        int ch = CloseHandle(h);
        int nf = FindNextFileA(f, g_fd);
        int cf = FindClose(f);
        o = put(b, "own objects: stream fread "); o = num(o, static_cast<long long>(r)); o = put(o, " ["); o = put(o, rb); o = put(o, "] fclose "); o = num(o, cs);
        o = put(o, ", handle ReadFile "); o = num(o, rh); o = put(o, " ["); o = put(o, buf); o = put(o, "] CloseHandle "); o = num(o, ch);
        o = put(o, ", find next "); o = num(o, nf); o = put(o, " close "); o = num(o, cf);
        *o = 0; api->Log(WHO, b);
    }
    { // its own objects, used from a call whose return address is in no DLL: let through
        CFile* s = fopen(M("\\own.txt"), "rb");
        void* h = CreateFileA(M("\\own.txt"), 0x80000000u, 7, nullptr, 3, 0x80, nullptr);
        void* f = FindFirstFileA(M("\\*.txt"), g_fd);
        char rb[16] = {0}; unsigned n = 0;
        u64 r = reinterpret_cast<FRead>(stub(reinterpret_cast<void*>(fread), 0))(rb, 1, 5, s); rb[r < 15 ? r : 15] = 0;
        int cs = reinterpret_cast<FClose>(stub(reinterpret_cast<void*>(fclose), 0))(s);
        int rh = reinterpret_cast<FRF>(stub(reinterpret_cast<void*>(ReadFile), 0))(h, buf, 5, &n, nullptr); buf[n < 63 ? n : 63] = 0;
        int ch = reinterpret_cast<FCH>(stub(reinterpret_cast<void*>(CloseHandle), 0))(h);
        int nf = reinterpret_cast<FFN>(stub(reinterpret_cast<void*>(FindNextFileA), 0))(f, g_fd);
        int cf = reinterpret_cast<FCH>(stub(reinterpret_cast<void*>(FindClose), 0))(f);
        o = put(b, "unattributable caller on own objects: stream fread "); o = num(o, static_cast<long long>(r)); o = put(o, " ["); o = put(o, rb); o = put(o, "] fclose "); o = num(o, cs);
        o = put(o, ", handle ReadFile "); o = num(o, rh); o = put(o, " ["); o = put(o, buf); o = put(o, "] CloseHandle "); o = num(o, ch);
        o = put(o, ", find next "); o = num(o, nf); o = put(o, " close "); o = num(o, cf);
        *o = 0; api->Log(WHO, b);
    }
    { // objects opened through the stub (owner unknown), used by this mod: let through
        CFile* s = reinterpret_cast<FOpen>(stub(reinterpret_cast<void*>(fopen), 0))(M("\\own.txt"), "rb");
        void* h = reinterpret_cast<FCreate>(stub(reinterpret_cast<void*>(CreateFileA), 3))(M("\\own.txt"), 0x80000000u, 7, nullptr, 3, 0x80, nullptr);
        void* f = reinterpret_cast<FFF>(stub(reinterpret_cast<void*>(FindFirstFileA), 0))(M("\\*.txt"), g_fd);
        char rb[16] = {0}; unsigned n = 0;
        u64 r = fread(rb, 1, 5, s); rb[r < 15 ? r : 15] = 0;
        int cs = fclose(s);
        int rh = ReadFile(h, buf, 5, &n, nullptr); buf[n < 63 ? n : 63] = 0;
        int ch = CloseHandle(h);
        int nf = FindNextFileA(f, g_fd);
        int cf = FindClose(f);
        o = put(b, "objects of an unattributable caller: stream fread "); o = num(o, static_cast<long long>(r)); o = put(o, " ["); o = put(o, rb); o = put(o, "] fclose "); o = num(o, cs);
        o = put(o, ", handle ReadFile "); o = num(o, rh); o = put(o, " ["); o = put(o, buf); o = put(o, "] CloseHandle "); o = num(o, ch);
        o = put(o, ", find next "); o = num(o, nf); o = put(o, " close "); o = num(o, cf);
        *o = 0; api->Log(WHO, b);
    }
    { // what a DLL whose load was refused had open (handles 0x1000 and 0x1008): gone, though this unattributable caller passes any owner check
        SetLastError(0); int c1 = reinterpret_cast<FCH>(stub(reinterpret_cast<void*>(CloseHandle), 0))(reinterpret_cast<void*>(0x1000)); unsigned long e1 = GetLastError();
        SetLastError(0); int c2 = reinterpret_cast<FCH>(stub(reinterpret_cast<void*>(FindClose), 0))(reinterpret_cast<void*>(0x1008)); unsigned long e2 = GetLastError();
        o = put(b, "objects of a refused DLL: CloseHandle "); o = num(o, c1); o = err(o, e1); o = put(o, ", FindClose "); o = num(o, c2); o = err(o, e2);
        *o = 0; api->Log(WHO, b);
    }
    return 1;
#endif
#elif defined(FILEDLL)
    char b[1024], *o, buf[64];
    { u64 n = 0; while (dir[n] && n < 500) { g_mod[n] = dir[n]; n++; } g_mod[n] = 0; }   // (dir is the mod folder)
    { // content: the file is config.ini on disk; the mod says Config.INI, CONFIG.ini, /config.INI
        int r1 = slurp(false, M("\\Config.INI"), buf, 64);
        o = put(b, "read Config.INI (config.ini on disk): "); o = putn(o, static_cast<unsigned>(r1), 10); o = put(o, " bytes ["); o = put(o, r1 > 0 ? buf : ""); o = put(o, "]");
        bool wr = spit(true, M("\\CONFIG.ini"), 2, "new=1");
        int r2 = slurp(true, M("/config.INI"), buf, 64);
        o = put(o, "; CREATE_ALWAYS through CONFIG.ini "); o = put(o, wr ? "ok" : "FAILED"); o = put(o, ", read back "); o = putn(o, static_cast<unsigned>(r2), 10);
        o = put(o, " bytes ["); o = put(o, r2 > 0 ? buf : ""); o = put(o, "]");
        int r3 = slurp(false, "Game.CFG", buf, 64);   // (relative: the game folder)
        o = put(o, "; relative Game.CFG: "); o = putn(o, static_cast<unsigned>(r3), 10); o = put(o, " bytes ["); o = put(o, r3 > 0 ? buf : ""); o = put(o, "]");
        *o = 0; api->Log("filedll", b);
    }
    { // CREATE_NEW keeps the case it is given and refuses a second time; OPEN_ALWAYS and TRUNCATE_EXISTING on what is there
        bool c1 = spit(false, M("\\Fresh.Cfg"), 1, "x");
        SetLastError(0);
        void* h = opn(false, M("\\fresh.cfg"), 0x40000000u, 1);
        unsigned e = GetLastError();
        if (h != BAD) CloseHandle(h);
        SetLastError(0);
        void* t = opn(true, M("\\FRESH.CFG"), 0x40000000u, 5);
        unsigned et = GetLastError();
        int rt = slurp(false, M("\\fresh.CFG"), buf, 64);
        if (t != BAD) CloseHandle(t);
        SetLastError(0);
        void* t2 = opn(false, M("\\absent.cfg"), 0x40000000u, 5);
        unsigned et2 = GetLastError();
        if (t2 != BAD) CloseHandle(t2);
        o = put(b, "CREATE_NEW Fresh.Cfg "); o = put(o, c1 ? "ok" : "FAILED"); o = put(o, ", again as fresh.cfg: "); o = put(o, h == BAD ? "refused" : "OPENED");
        o = put(o, " error "); o = putn(o, e, 10); o = put(o, "; TRUNCATE_EXISTING of it: "); o = put(o, t != BAD ? "ok" : "FAILED"); o = put(o, " error "); o = putn(o, et, 10);
        o = put(o, ", then it holds "); o = putn(o, static_cast<unsigned>(rt), 10); o = put(o, " bytes; TRUNCATE_EXISTING of a missing file: "); o = put(o, t2 == BAD ? "refused" : "OPENED");
        o = put(o, " error "); o = putn(o, et2, 10);
        *o = 0; api->Log("filedll", b);
    }
    { // attributes
        o = put(b, "attributes: file A "); o = attrs(o, false, M("\\CONFIG.INI")); o = put(o, ", file W "); o = attrs(o, true, M("\\Config.ini"));
        o = put(o, ", mod folder "); o = attrs(o, false, g_mod); o = put(o, ", hsml folder W "); o = attrs(o, true, M("\\HSML"));
        o = put(o, ", missing "); o = attrs(o, false, M("\\nothing.ini")); o = put(o, ", missing folder "); o = attrs(o, true, M("\\nothing\\x.ini"));
        *o = 0; api->Log("filedll", b);
    }
    { // listing
        o = put(b, "list *.INI A: "); o = list(o, false, M("\\*.INI"));
        o = put(o, "; list fresh.* W: "); o = list(o, true, M("\\fresh.*"));
        o = put(o, "; list nothing* A: "); o = list(o, false, M("\\nothing*"));
        o = put(o, "; list in a missing folder W: "); o = list(o, true, M("\\nothing\\*"));
        *o = 0; api->Log("filedll", b);
    }
    { // the CRT
        CFile* f = fopen(M("/Config.INI"), "rb");
        char line[32]; line[0] = 0;
        long long end = -1, pos = -1;
        if (f) { if (fgets(line, 32, f)) {} pos = _ftelli64(f); _fseeki64(f, 0, 2); end = _ftelli64(f); fclose(f); }
        o = put(b, "fopen Config.INI: "); o = put(o, f ? "ok" : "NULL"); o = put(o, " fgets [");  o = put(o, line); o = put(o, "] after "); o = putn(o, static_cast<unsigned long long>(pos), 10);
        o = put(o, " bytes, seek end tells "); o = putn(o, static_cast<unsigned long long>(end), 10);
        o = put(o, "; fopen /etc/passwd "); o = put(o, fopen("/etc/passwd", "r") ? "OPENED" : "NULL");
        o = put(o, ", ..\\..\\x for writing "); o = put(o, fopen(M("\\..\\..\\x"), "w") ? "OPENED" : "NULL");
        o = put(o, ", the symlink out for reading "); o = put(o, fopen(M("\\evil.txt"), "r") ? "OPENED" : "NULL");
        o = put(o, ", a mode of \"zz\" "); o = put(o, fopen(M("\\Config.INI"), "zz") ? "OPENED" : "NULL");
        *o = 0; api->Log("filedll", b);
    }
    refused(api, "dotdot", M("\\..\\..\\x"));
    refused(api, "game folder's parent", "..\\x");
    refused(api, "absolute", "/etc/passwd");
    refused(api, "drive", "C:\\Windows\\x");
    refused(api, "device", "\\\\?\\C:\\x");
    refused(api, "unc", "\\\\server\\share\\x");
    refused(api, "symlink file", M("\\evil.txt"));
    refused(api, "symlink folder", M("\\outdir\\secret.txt"));
    refused(api, "through symlink", M("\\outdir\\new.txt"));
    refused(api, "tmp", "/tmp/hsml-pe-test-never");
    refused(api, "dotdot beyond root", M("\\..\\..\\..\\..\\..\\..\\..\\..\\etc\\passwd"));
    refused(api, "name", M("\\a:b"));
    { // listing outside
        o = put(b, "list outside: symlink folder "); o = list(o, false, M("\\outdir\\*")); o = put(o, ", /etc W "); o = list(o, true, "/etc/*");
        o = put(o, ", drive A "); o = list(o, false, "C:\\*"); o = put(o, ", dotdot W "); o = list(o, true, M("\\..\\..\\*"));
        *o = 0; api->Log("filedll", b);
    }
    { // the stand-in main image
        const unsigned char* h = static_cast<const unsigned char*>(GetModuleHandleW(nullptr));
        unsigned lf = h ? *reinterpret_cast<const unsigned*>(h + 0x3c) : 0;
        bool mz = h && h[0] == 'M' && h[1] == 'Z';
        bool pe = h && lf && lf < 0x400 && h[lf] == 'P' && h[lf + 1] == 'E' && h[lf + 2] == 0 && h[lf + 3] == 0;
        unsigned stamp = pe ? *reinterpret_cast<const unsigned*>(h + lf + 8) : 99;
        unsigned nsec = pe ? *reinterpret_cast<const unsigned short*>(h + lf + 6) : 99;
        u64 peb; asm volatile("movq %%gs:0x60,%0" : "=r"(peb));
        u64 img = *reinterpret_cast<const u64*>(peb + 0x10);
        o = put(b, "GetModuleHandleW(NULL): MZ "); o = put(o, mz ? "yes" : "NO"); o = put(o, ", e_lfanew 0x"); o = putn(o, lf, 16);
        o = put(o, ", PE signature "); o = put(o, pe ? "yes" : "NO"); o = put(o, ", TimeDateStamp "); o = putn(o, stamp, 10);
        o = put(o, ", sections "); o = putn(o, nsec, 10); o = put(o, ", not this DLL: "); o = put(o, h && h != static_cast<const void*>(&__ImageBase) ? "yes" : "NO");
        o = put(o, ", PEB ImageBaseAddress is it: "); o = put(o, img == reinterpret_cast<u64>(h) ? "yes" : "NO");
        *o = 0; api->Log("filedll", b);
    }
    // ---- fix round 1 of slice 07 (each line is one claim; tests/linux/pe/check.sh holds the expected text) ----
    { // a FIFO in the mod folder is refused at once (not waited for), by CreateFile in both forms and by fopen
        o = put(b, "FIFO: read "); o = verdict(o, false, M("\\pipe"), 0x80000000u, 3); *o++ = '/'; o = verdict(o, true, M("\\pipe"), 0x80000000u, 3);
        o = put(o, ", write "); o = verdict(o, false, M("\\pipe"), 0x40000000u, 3); *o++ = '/'; o = verdict(o, true, M("\\pipe"), 0x40000000u, 3);
        o = put(o, ", fopen r "); o = put(o, fopen(M("\\pipe"), "r") ? "OPENED" : "NULL");
        o = put(o, ", fopen w "); o = put(o, fopen(M("\\pipe"), "w") ? "OPENED" : "NULL");
        *o = 0; api->Log("filedll", b);
    }
    { // CloseHandle on a Find handle is refused, and FindClose still works after it
        SetLastError(0);
        void* h = FindFirstFileA(M("\\*.txt"), g_fd);
        SetLastError(0); int c = CloseHandle(h); unsigned ec = GetLastError();
        int f1 = FindClose(h);
        SetLastError(0); int f2 = FindClose(h); unsigned e2 = GetLastError();
        o = put(b, "find handle: CloseHandle "); o = putn(o, static_cast<unsigned>(c), 10); o = put(o, " error "); o = putn(o, ec, 10);
        o = put(o, ", FindClose after it "); o = putn(o, static_cast<unsigned>(f1), 10); o = put(o, ", FindClose again "); o = putn(o, static_cast<unsigned>(f2), 10);
        o = put(o, " error "); o = putn(o, e2, 10);
        *o = 0; api->Log("filedll", b);
    }
    { // the handle cap: 1024 open at once, the next fails with ERROR_TOO_MANY_OPEN_FILES, all can be closed, then one opens again
        static void* hs[1100];
        unsigned n = 0, last = 0;
        for (; n < 1100; n++) { SetLastError(0); hs[n] = opn(false, M("\\Config.INI"), 0x80000000u, 3); if (hs[n] == BAD) { last = GetLastError(); break; } }
        unsigned closed = 0; for (unsigned i = 0; i < n; i++) closed += CloseHandle(hs[i]) ? 1 : 0;
        void* again = opn(false, M("\\Config.INI"), 0x80000000u, 3);
        o = put(b, "handles: opened "); o = putn(o, n, 10); o = put(o, " then error "); o = putn(o, last, 10); o = put(o, ", closed "); o = putn(o, closed, 10);
        o = put(o, ", then one more "); o = put(o, again != BAD ? "ok" : "FAILED"); if (again != BAD) CloseHandle(again);
        *o = 0; api->Log("filedll", b);
    }
    { // the same cap holds for the CRT's streams: 1024 fopen, the next is NULL, fclose gives a slot back
        static CFile* fsx[1100];
        unsigned n = 0;
        for (; n < 1100; n++) { fsx[n] = fopen(M("\\Config.INI"), "rb"); if (!fsx[n]) break; }
        unsigned closed = 0; for (unsigned i = 0; i < n; i++) closed += fclose(fsx[i]) == 0 ? 1 : 0;
        CFile* again = fopen(M("\\Config.INI"), "rb");
        o = put(b, "streams: opened "); o = putn(o, n, 10); o = put(o, " then NULL, closed "); o = putn(o, closed, 10);
        o = put(o, ", then one more "); o = put(o, again ? "ok" : "FAILED"); if (again) fclose(again);
        *o = 0; api->Log("filedll", b);
    }
    { // a symlink in a listing is the link itself: reparse-point attribute, size 0, not what it points at
        o = put(b, "list symlinks: "); o = list(o, false, M("\\evil.*")); o = put(o, "; "); o = list(o, true, M("\\outdir*"));
        *o = 0; api->Log("filedll", b);
    }
    { // the folder of a mod that did not stay loaded is no root; the one of a loaded mod is (read, create, truncate, attributes: A then W)
        refused(api, "unloaded mod folder", M("\\..\\02ti\\secret.cfg"));
        refused(api, "unloaded no-HsmlInit mod folder", M("\\..\\03ni\\secret.cfg"));
        refused(api, "refused mod folder", M("\\..\\01dm\\secret.cfg"));
        int r = slurp(false, M("\\..\\00ld\\secret.cfg"), buf, 64);
        o = put(b, "loaded mod folder: read "); o = putn(o, static_cast<unsigned>(r), 10); o = put(o, " bytes ["); o = put(o, r > 0 ? buf : ""); o = put(o, "]");
        *o = 0; api->Log("filedll", b);
    }
    { // the host's own streams: not closed, not read; and the file calls of the CRT still work on a stream of ours
        CFile* in = __acrt_iob_func(0); CFile* out = __acrt_iob_func(1);
        char line[32]; line[0] = 0;
        char* g1 = fgets(line, 32, in);
        char big[8] = {0};
        u64 r1 = fread(big, 1, 4, in);
        char* g2 = fgets(line, 32, out);
        int c1 = fclose(out), c0 = fclose(in);
        o = put(b, "std streams: fgets(stdin) "); o = put(o, g1 ? "GOT DATA" : "NULL"); o = put(o, ", fread(stdin) "); o = putn(o, r1, 10);
        o = put(o, ", fgets(stdout) "); o = put(o, g2 ? "GOT DATA" : "NULL"); o = put(o, ", fclose(stdout) "); o = put(o, c1 == -1 ? "-1" : "other");
        o = put(o, ", fclose(stdin) "); o = put(o, c0 == -1 ? "-1" : "other");
        *o = 0; api->Log("filedll", b);
    }
    { // a stream the shims do not own (closed already, or never given out) is refused, not trusted: no double free, no read of freed memory
        CFile* f1 = fopen(M("\\dbl.dat"), "w");
        int c1 = f1 ? fclose(f1) : 99;
        int c2 = f1 ? fclose(f1) : 99;                       // the double fclose
        char rb[8] = {0}; char gb[8] = {0};
        u64 r = f1 ? fread(rb, 1, 4, f1) : 99;                // use after fclose
        char* g = f1 ? fgets(gb, 8, f1) : gb;
        int sk = f1 ? _fseeki64(f1, 0, 0) : 99;
        long long tl = f1 ? _ftelli64(f1) : 99;
        int w = f1 ? fwr(f1, "x") : 99;                     // and the printf family
        char junk[64] = {0};
        int cj = fclose(reinterpret_cast<CFile*>(junk));      // never ours
        o = put(b, "foreign stream: fclose "); o = putn(o, static_cast<unsigned>(c1), 10); o = put(o, ", again "); o = put(o, c2 == -1 ? "-1" : "other");
        o = put(o, ", fread "); o = putn(o, r, 10); o = put(o, ", fgets "); o = put(o, g ? "GOT" : "NULL");
        o = put(o, ", seek "); o = put(o, sk == -1 ? "-1" : "other"); o = put(o, ", tell "); o = put(o, tl == -1 ? "-1" : "other");
        o = put(o, ", printf "); o = put(o, w == -1 ? "-1" : "other"); o = put(o, ", fclose of a stack buffer "); o = put(o, cj == -1 ? "-1" : "other");
        *o = 0; api->Log("filedll", b);
    }
    { // a name that is not valid UTF-16 (a lone surrogate)
        u16* w = g_wb[g_pi++ & 3]; u16* e = w;
        const char* m = M("\\bad"); while (*m) *e++ = static_cast<unsigned char>(*m++);
        *e++ = 0xD800; *e++ = 'x'; *e = 0;
        o = put(b, "lone surrogate: read ");
        SetLastError(0); void* h = CreateFileW(w, 0x80000000u, 7, nullptr, 3, 0x80, nullptr); unsigned e1 = GetLastError();
        if (h != BAD) CloseHandle(h);
        SetLastError(0); unsigned a = GetFileAttributesW(w); unsigned e2 = GetLastError();
        o = put(o, h == BAD ? "refused" : "OPENED"); o = put(o, " error "); o = putn(o, e1, 10);
        o = put(o, ", attributes "); o = put(o, a == 0xffffffffu ? "refused" : "FOUND"); o = put(o, " error "); o = putn(o, e2, 10);
        *o = 0; api->Log("filedll", b);
    }
    { // fopen "w" over a longer file leaves it empty
        CFile* f = fopen(M("\\trunc.txt"), "w");
        int c = f ? fclose(f) : -1;
        int r = slurp(false, M("\\trunc.txt"), buf, 64);
        o = put(b, "fopen w over 10 bytes: "); o = put(o, f ? "ok" : "NULL"); o = put(o, ", fclose "); o = putn(o, static_cast<unsigned>(c), 10);
        o = put(o, ", then it holds "); o = putn(o, static_cast<unsigned>(r), 10); o = put(o, " bytes");
        *o = 0; api->Log("filedll", b);
    }
    { // the file is swapped for a symlink out of the folder after the path was checked and before it is opened (the test core does
      // the swap itself, between the mapping and open(): HSML_PE_TEST_SWAP_TARGET); the opened descriptor is checked again
        o = put(b, "swapped after the check: read A "); o = verdict(o, false, M("\\sw\\swap-a.txt"), 0x80000000u, 3);
        o = put(o, ", create W "); o = verdict(o, true, M("\\sw\\swap-b.txt"), 0x40000000u, 2);
        o = put(o, ", fopen r "); o = put(o, fopen(M("\\sw\\swap-c.txt"), "r") ? "OPENED" : "NULL");
        o = put(o, ", fopen w "); o = put(o, fopen(M("\\sw\\swap-d.txt"), "w") ? "OPENED" : "NULL");
        o = put(o, ", create OPEN_ALWAYS "); o = verdict(o, true, M("\\sw\\swapnew-a.txt"), 0x40000000u, 4);
        o = put(o, ", fopen w new "); o = put(o, fopen(M("\\sw\\swapnew-b.txt"), "w") ? "OPENED" : "NULL");
        *o = 0; api->Log("filedll", b);
    }
    { // the same swap between the check and the open, for a listing (the folder swapped) and for the attributes (the file swapped)
        o = put(b, "swapped folder and file: list A "); o = list(o, false, M("\\sw\\swapdir-a\\*"));
        o = put(o, ", list W "); o = list(o, true, M("\\sw\\swapdir-b\\*"));
        o = put(o, ", attributes A "); o = attrs(o, false, M("\\sw\\swap-e.txt")); o = put(o, ", attributes W "); o = attrs(o, true, M("\\sw\\swapdir-c"));
        *o = 0; api->Log("filedll", b);
    }
    { // a plain file where a folder is wanted keeps its own error (3, path not found): only a symlink there is refused (5)
        o = put(b, "file as folder: list A "); o = list(o, false, M("\\config.ini\\*"));
        o = put(o, ", list W "); o = list(o, true, M("\\trunc.txt\\*"));
        *o = 0; api->Log("filedll", b);
    }
    { // the Find handles together may hold only so many entries (the test core lowers the limit to 5; each *.txt listing holds 2)
        void* h1 = FindFirstFileA(M("\\*.txt"), g_fd);
        void* h2 = FindFirstFileA(M("\\*.txt"), g_fd);
        SetLastError(0); void* h3 = FindFirstFileA(M("\\*.txt"), g_fd); unsigned e3 = GetLastError();
        int c1 = h1 != BAD ? FindClose(h1) : 0;
        SetLastError(0); void* h4 = FindFirstFileA(M("\\*.txt"), g_fd); unsigned e4 = GetLastError();
        o = put(b, "find budget: 1st "); o = put(o, h1 != BAD ? "ok" : "FAILED"); o = put(o, ", 2nd "); o = put(o, h2 != BAD ? "ok" : "FAILED");
        o = put(o, ", 3rd "); o = put(o, h3 == BAD ? "refused" : "OPENED"); o = put(o, " error "); o = putn(o, e3, 10);
        o = put(o, ", after FindClose of the 1st ("); o = putn(o, static_cast<unsigned>(c1), 10); o = put(o, "): "); o = put(o, h4 != BAD ? "ok" : "refused");
        o = put(o, " error "); o = putn(o, h4 != BAD ? 0 : e4, 10);
        if (h2 != BAD) FindClose(h2);
        if (h3 != BAD) FindClose(h3);
        if (h4 != BAD) FindClose(h4);
        *o = 0; api->Log("filedll", b);
    }
    { // CloseHandle while ReadFile is running on the same handle (the test core closes it inside the call, asking for 99 bytes):
      // the read still finishes on its own file, and the handle is gone after it
        char rb[128];
        void* h = opn(false, M("\\Config.INI"), 0x80000000u, 3);
        unsigned got = 0; SetLastError(0);
        int ok = ReadFile(h, rb, 99, &got, nullptr); unsigned e1 = GetLastError();
        if (ok && got < 100) rb[got] = 0; else rb[0] = 0;
        SetLastError(0); unsigned got2 = 7; int ok2 = ReadFile(h, rb + 64, 4, &got2, nullptr); unsigned e2 = GetLastError();
        SetLastError(0); int c = CloseHandle(h); unsigned e3 = GetLastError();
        o = put(b, "close during ReadFile: read "); o = putn(o, static_cast<unsigned>(ok), 10); o = put(o, " error "); o = putn(o, ok ? 0 : e1, 10);
        o = put(o, " got "); o = putn(o, got, 10); o = put(o, " ["); o = put(o, rb); o = put(o, "]; read after: "); o = putn(o, static_cast<unsigned>(ok2), 10);
        o = put(o, " error "); o = putn(o, e2, 10); o = put(o, " got "); o = putn(o, got2, 10);
        o = put(o, "; CloseHandle after: "); o = putn(o, static_cast<unsigned>(c), 10); o = put(o, " error "); o = putn(o, e3, 10);
        *o = 0; api->Log("filedll", b);
    }
    { // round 3: writes only in the calling mod's own folder; reads stay allowed in the game folder and in other mods' folders
        writes(api, "write own folder", M("\\ownw.txt"), M("\\Fresh.Cfg"));
        writes(api, "write game folder", "gamew.txt", "Game.CFG");
        writes(api, "write other mod", M("\\..\\00ld\\w.txt"), M("\\..\\00ld\\secret.cfg"));
        int g = slurp(false, "Game.CFG", buf, 64);
        o = put(b, "after the writes: Game.CFG "); o = putn(o, static_cast<unsigned>(g), 10); o = put(o, " bytes ["); o = put(o, g > 0 ? buf : ""); o = put(o, "]");
        int s2 = slurp(true, M("\\..\\00ld\\secret.cfg"), buf, 64);
        o = put(o, ", other mod's secret.cfg "); o = putn(o, static_cast<unsigned>(s2), 10); o = put(o, " bytes ["); o = put(o, s2 > 0 ? buf : ""); o = put(o, "]");
        o = put(o, ", attributes of both: "); o = attrs(o, false, "Game.CFG"); o = put(o, "/"); o = attrs(o, true, M("\\..\\00ld\\secret.cfg"));
        o = put(o, ", listing *.CFG here: "); o = list(o, false, "*.CFG");
        *o = 0; api->Log("filedll", b);
    }
    return 1;
#elif defined(SHIMDLL)
    char b[512], *o;
    // Named mappings against POSIX shared memory (check.sh "shm" run: folders shm1 (this DLL), shm2 (the native tests/deps/depmod.so), shm3
    // (this DLL again), shm4 (native), shm5 (native: a block of size 0 that gets its size 8 ms later), shm6 (this DLL, asking for it at once),
    // shm7 (native). Each role is told by the last part of modDir; any other folder runs the shim groups below.
    {
        const char* e = dir; const char* last = dir;
        for (; *e; e++) if (*e == '/' || *e == '\\') last = e + 1;
        if (last[0] == 's' && last[1] == 'h' && last[2] == 'm' && last[3] >= '1' && last[3] <= '6' && last[3] != '2' && last[3] != '4' && !last[4]) {
            unsigned pid = static_cast<unsigned>(sc(39, 0, 0, 0, 0));   // getpid: GetCurrentProcessId is not in this DLL's imports
            char nm[400], *q;
            if (last[3] == '1') {
                // DLL first: Local\hsml-test-shm-<pid>, 4096 bytes, a marker; kept open for the whole run (as a real mod keeps its block)
                q = put(nm, "Local\\hsml-test-shm-"); q = putn(q, pid, 10); *q = 0;
                SetLastError(0);
                void* h = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nm);
                unsigned e1 = GetLastError();
                char* v = static_cast<char*>(MapViewOfFile(h, 2, 0, 0, 0));
                if (v) { v[0] = 'D'; v[1] = 'L'; v[2] = 'L'; v[3] = 0; }
                o = put(b, "shm1: created Local name, error "); o = putn(o, e1, 10); o = put(o, ", marker written: "); o = put(o, v ? "yes" : "NO");
                *o = 0; api->Log("shmdll", b);
            } else if (last[3] == '3') {
                // the DLL joins what the native mod wrote back, and what it created first
                q = put(nm, "Local\\hsml-test-shm-"); q = putn(q, pid, 10); *q = 0;
                SetLastError(0);
                void* h = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nm);
                unsigned e1 = GetLastError();
                char* v = static_cast<char*>(MapViewOfFile(h, 2, 0, 0, 0));
                bool back = v && v[4] == 'S' && v[5] == 'O';
                o = put(b, "shm3: DLL-first block: error "); o = putn(o, e1, 10); o = put(o, ", native write-back seen: "); o = put(o, back ? "yes" : "NO");
                *o = 0; api->Log("shmdll", b);
                if (v) UnmapViewOfFile(v);
                if (h) CloseHandle(h);
                // .so first: the native mod made /hsml-test-shm2-<pid> (4096, marker "SO")
                q = put(nm, "Global\\hsml-test-shm2-"); q = putn(q, pid, 10); *q = 0;
                SetLastError(0);
                void* h2 = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nm);
                unsigned e2 = GetLastError();
                char* v2 = static_cast<char*>(MapViewOfFile(h2, 2, 0, 0, 0));
                bool mark = v2 && v2[0] == 'S' && v2[1] == 'O';
                if (v2) { v2[8] = 'W'; v2[9] = 0; }   // the native mod reads this at the end
                SetLastError(0);
                void* h3 = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 8192, nm);
                unsigned e3 = GetLastError();
                // Local\, Global\ and no prefix are one name
                q = put(nm, "hsml-test-shm2-"); q = putn(q, pid, 10); *q = 0;
                SetLastError(0);
                void* h4 = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nm);
                unsigned e4 = GetLastError();
                o = put(b, "shm3: .so-first block: error "); o = putn(o, e2, 10); o = put(o, ", marker seen: "); o = put(o, mark ? "yes" : "NO");
                o = put(o, "; asking for 8192: handle "); o = put(o, h3 ? "NOT null" : "null"); o = put(o, " error "); o = putn(o, e3, 10);
                o = put(o, "; unprefixed name: error "); o = putn(o, e4, 10);
                *o = 0; api->Log("shmdll", b);
                if (h4) CloseHandle(h4);
                if (v2) UnmapViewOfFile(v2);
                if (h2) CloseHandle(h2);
                // a block this loader made goes with its last handle and view; the native mod looks for it in /dev/shm afterwards
                q = put(nm, "Global\\hsml-test-shm3-"); q = putn(q, pid, 10); *q = 0;
                void* h5 = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nm);
                char* v5 = static_cast<char*>(MapViewOfFile(h5, 2, 0, 0, 0));
                if (h5) CloseHandle(h5);
                if (v5) UnmapViewOfFile(v5);
                // names that are refused: ERROR_INVALID_NAME (123), nothing made
                static const char* const bad[] = {"Local\\a/b", "Local\\", "Global\\", "a\\b", "Local\\..", "Local\\."};
                o = put(b, "shm3: bad names:");
                for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
                    SetLastError(0);
                    void* hb = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, bad[i]);
                    unsigned eb = GetLastError();
                    o = put(o, " "); o = putn(o, hb ? 1 : 0, 10); o = put(o, "/"); o = putn(o, eb, 10);
                    if (hb) CloseHandle(hb);
                }
                char big[320]; for (int i = 0; i < 300; i++) big[i] = 'x'; big[300] = 0;
                SetLastError(0);
                void* hl = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, big);
                unsigned el = GetLastError();
                o = put(o, " long "); o = putn(o, hl ? 1 : 0, 10); o = put(o, "/"); o = putn(o, el, 10);
                if (hl) CloseHandle(hl);
                *o = 0; api->Log("shmdll", b);
            }
            if (last[3] == '6') {
                // the creator is between its create and its ftruncate: the shim waits a little for the size instead of ERROR_ACCESS_DENIED
                q = put(nm, "Local\\hsml-test-shm5-"); q = putn(q, pid, 10); *q = 0;
                SetLastError(0);
                void* h6 = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nm);
                unsigned e6 = GetLastError();
                char* v6 = static_cast<char*>(MapViewOfFile(h6, 2, 0, 0, 0));
                if (v6) v6[100] = 'D';
                o = put(b, "shm6: block still being sized: handle "); o = putn(o, h6 ? 1 : 0, 10); o = put(o, " error "); o = putn(o, e6, 10);
                o = put(o, ", view "); o = put(o, v6 ? "yes" : "NO");
                *o = 0; api->Log("shmdll", b);
                if (v6) UnmapViewOfFile(v6);
                if (h6) CloseHandle(h6);
            }
            return 1;   // (shm2, shm4, shm5 and shm7 are native: depmod.cpp)
        }
    }
    { // BCryptHash: SHA-256 of "abc" (pseudo handle 0x41), the FIPS 180-4 test vector, and of nothing
        unsigned char out[32], none[32];
        unsigned st = BCryptHash(reinterpret_cast<void*>(0x41), nullptr, 0, reinterpret_cast<unsigned char*>(const_cast<char*>("abc")), 3, out, 32);
        o = put(b, "sha256(abc) = "); for (int i = 0; i < 32; i++) o = hex2(o, out[i]);
        o = put(o, ", status "); o = hex8(o, st); *o = 0; api->Log("shimdll", b);
        st = BCryptHash(reinterpret_cast<void*>(0x41), nullptr, 0, nullptr, 0, none, 32);
        o = put(b, "sha256(empty) = "); for (int i = 0; i < 32; i++) o = hex2(o, none[i]);
        o = put(o, ", status "); o = hex8(o, st); *o = 0; api->Log("shimdll", b);
        unsigned char* in = reinterpret_cast<unsigned char*>(const_cast<char*>("abc"));
        unsigned bad = BCryptHash(reinterpret_cast<void*>(0x1234), nullptr, 0, in, 3, out, 32);
        unsigned sha1 = BCryptHash(reinterpret_cast<void*>(0x31), nullptr, 0, in, 3, out, 32);
        unsigned small = BCryptHash(reinterpret_cast<void*>(0x41), nullptr, 0, in, 3, out, 16);
        unsigned hmac = BCryptHash(reinterpret_cast<void*>(0x41), in, 3, in, 3, out, 32);
        unsigned nullin = BCryptHash(reinterpret_cast<void*>(0x41), nullptr, 0, nullptr, 3, out, 32);
        o = put(b, "BCryptHash statuses: unknown handle "); o = hex8(o, bad); o = put(o, ", SHA-1 "); o = hex8(o, sha1);
        o = put(o, ", 16-byte output "); o = hex8(o, small); o = put(o, ", HMAC secret "); o = hex8(o, hmac);
        o = put(o, ", null input with a length "); o = hex8(o, nullin); *o = 0; api->Log("shimdll", b);
    }
    { // strings
        int eq3 = strncmp("abcd", "abcz", 3), lt4 = strncmp("abcd", "abcz", 4);
        o = put(b, "strncmp(3) = "); o = putn(o, static_cast<unsigned>(eq3), 10); o = put(o, ", strncmp(4) < 0: "); o = put(o, lt4 < 0 ? "yes" : "NO");
        o = put(o, ", strcspn = "); o = putn(o, strcspn("hello, world", ", "), 10); *o = 0; api->Log("shimdll", b);
    }
    { // the onexit trio: run last registered first, then the table is empty
        OnexitTable t = {reinterpret_cast<void*>(1), reinterpret_cast<void*>(2), reinterpret_cast<void*>(3)};
        int r0 = _initialize_onexit_table(&t);
        bool empty = !t.first && !t.last && !t.end;
        int r1 = _register_onexit_function(&t, ExitA) | _register_onexit_function(&t, ExitB) | _register_onexit_function(&t, ExitC);
        int r2 = _execute_onexit_table(&t);
        int r3 = _execute_onexit_table(&t);   // (nothing left to run)
        o = put(b, "onexit: init "); o = putn(o, static_cast<unsigned>(r0), 10); o = put(o, empty ? " (empty)" : " (NOT empty)");
        o = put(o, ", register "); o = putn(o, static_cast<unsigned>(r1), 10); o = put(o, ", ran "); o = put(o, g_exitOrder);
        o = put(o, ", execute "); o = putn(o, static_cast<unsigned>(r2), 10); o = put(o, ", again "); o = putn(o, static_cast<unsigned>(r3), 10);
        o = put(o, ", after "); o = put(o, g_exitN == 3 ? "3 calls" : "WRONG count"); *o = 0; api->Log("shimdll", b);
    }
    { // memory
        char* p = static_cast<char*>(VirtualAlloc(nullptr, 4096, 0x3000, 4));
        bool w = false;
        if (p) { p[0] = 'x'; p[4095] = 'y'; w = p[0] == 'x' && p[4095] == 'y'; }
        unsigned old = 0xffff;
        int pr = p ? VirtualProtect(p, 4096, 2, &old) : 0;
        int fr = p ? VirtualFree(p, 0, 0x8000) : 0;
        SetLastError(0);
        void* huge = VirtualAlloc(nullptr, 1ull << 41, 0x3000, 4);
        o = put(b, "memory: VirtualAlloc "); o = put(o, p ? "ok" : "NULL"); o = put(o, ", writable "); o = put(o, w ? "yes" : "NO");
        o = put(o, ", VirtualProtect "); o = putn(o, static_cast<unsigned>(pr), 10); o = put(o, " old "); o = putn(o, old, 10);
        o = put(o, ", VirtualFree "); o = putn(o, static_cast<unsigned>(fr), 10); o = put(o, ", absurd size "); o = put(o, huge ? "NOT null" : "null");
        o = put(o, " error "); o = putn(o, GetLastError(), 10); *o = 0; api->Log("shimdll", b);
    }
    { // sync
        InitializeSRWLock(&g_srw);
        AcquireSRWLockExclusive(&g_srw);
        int heldTry = TryAcquireSRWLockExclusive(&g_srw) & 0xff;
        ReleaseSRWLockExclusive(&g_srw);
        int freeTry = TryAcquireSRWLockExclusive(&g_srw) & 0xff;
        ReleaseSRWLockExclusive(&g_srw);
        InitializeCriticalSection(g_cs);
        EnterCriticalSection(g_cs);
        int again = TryEnterCriticalSection(g_cs);   // (the owner may re-enter)
        LeaveCriticalSection(g_cs); LeaveCriticalSection(g_cs);
        DeleteCriticalSection(g_cs);
        unsigned t1 = TlsAlloc(), t2 = TlsAlloc();
        int s1 = TlsSetValue(t1, reinterpret_cast<void*>(0x1234)), s2 = TlsSetValue(t2, reinterpret_cast<void*>(0x5678));
        u64 v1 = reinterpret_cast<u64>(TlsGetValue(t1)), v2 = reinterpret_cast<u64>(TlsGetValue(t2));
        int fr = TlsFree(t1) & TlsFree(t2);
        o = put(b, "sync: SRW try while held "); o = putn(o, static_cast<unsigned>(heldTry), 10); o = put(o, ", after release ");
        o = putn(o, static_cast<unsigned>(freeTry), 10); o = put(o, "; CS re-enter "); o = putn(o, static_cast<unsigned>(again), 10);
        o = put(o, "; TLS "); o = put(o, t1 != t2 && t1 != 0xffffffffu && t2 != 0xffffffffu ? "distinct" : "NOT distinct");
        o = put(o, " set "); o = putn(o, static_cast<unsigned>(s1 & s2), 10); o = put(o, " read "); o = putn(o, v1, 16); o = put(o, ","); o = putn(o, v2, 16);
        o = put(o, " free "); o = putn(o, static_cast<unsigned>(fr), 10); *o = 0; api->Log("shimdll", b);
    }
    { // TLS indexes: an index that was never allocated or is already freed is refused, as on Windows; a freed one is not handed out again
        unsigned t = TlsAlloc();
        int f1 = TlsFree(t);
        SetLastError(0); int f2 = TlsFree(t); unsigned e2 = GetLastError();
        SetLastError(0); int f3 = TlsFree(63 == t ? 62 : 63); unsigned e3 = GetLastError();
        SetLastError(0); void* g4 = TlsGetValue(t); unsigned e4 = GetLastError();
        SetLastError(0); int s5 = TlsSetValue(t, reinterpret_cast<void*>(1)); unsigned e5 = GetLastError();
        unsigned t2 = TlsAlloc(); int f6 = TlsFree(t2); TlsFree(t2);
        o = put(b, "TLS indexes: free 1st "); o = putn(o, static_cast<unsigned>(f1), 10);
        o = put(o, ", free again "); o = putn(o, static_cast<unsigned>(f2), 10); o = put(o, " error "); o = putn(o, e2, 10);
        o = put(o, ", free never allocated "); o = putn(o, static_cast<unsigned>(f3), 10); o = put(o, " error "); o = putn(o, e3, 10);
        o = put(o, ", get freed "); o = putn(o, reinterpret_cast<u64>(g4), 10); o = put(o, " error "); o = putn(o, e4, 10);
        o = put(o, ", set freed "); o = putn(o, static_cast<unsigned>(s5), 10); o = put(o, " error "); o = putn(o, e5, 10);
        o = put(o, ", never reused "); o = put(o, t2 != t ? "yes" : "NO"); o = put(o, ", fresh one frees "); o = putn(o, static_cast<unsigned>(f6), 10);
        *o = 0; api->Log("shimdll", b);
    }
    { // file mappings: the handle and its views are counted, the last of them frees an unnamed mapping; a named one is shared
        long long fd0 = probe_fd(); unsigned fails = 0;
        for (int i = 0; i < 2000; i++) {
            void* h = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nullptr);
            if (!h) { fails++; continue; }
            void* v = MapViewOfFile(h, 2, 0, 0, 0);
            if (i & 1) { CloseHandle(h); if (v) UnmapViewOfFile(v); }
            else { if (v) UnmapViewOfFile(v); CloseHandle(h); }
        }
        long long fd1 = probe_fd();
        void* h = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nullptr);
        char* v = static_cast<char*>(MapViewOfFile(h, 2, 0, 0, 0));
        v[0] = 'k'; CloseHandle(h);
        bool alive = v[0] == 'k';
        int un = UnmapViewOfFile(v);
        SetLastError(0); int again = UnmapViewOfFile(v); unsigned eAgain = GetLastError();
        // a named mapping: shared while a handle or view is open (183, same memory), gone with the last of them. The names carry the
        // pid (they are POSIX shared memory now: a leftover or a parallel run must not meet them)
        char mapName[48]; { char* q = put(mapName, "hsml-test-map-"); q = putn(q, static_cast<unsigned>(sc(39, 0, 0, 0, 0)), 10); *q = 0; }
        void* n1 = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, mapName);
        char* nv = static_cast<char*>(MapViewOfFile(n1, 2, 0, 0, 0)); nv[0] = 'n';
        SetLastError(0);
        void* n1b = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, mapName);
        unsigned eShared = GetLastError();
        char* nvb = static_cast<char*>(MapViewOfFile(n1b, 2, 0, 0, 0));
        bool shared = nvb && nvb[0] == 'n';
        CloseHandle(n1); CloseHandle(n1b); UnmapViewOfFile(nvb);
        bool viewHolds = nv[0] == 'n';          // one view is still open, so the name still shares it
        SetLastError(0);
        void* n1c = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, mapName);
        unsigned eHeld = GetLastError();
        char* nvc = static_cast<char*>(MapViewOfFile(n1c, 2, 0, 0, 0));
        bool heldSame = nvc && nvc[0] == 'n';
        UnmapViewOfFile(nv); UnmapViewOfFile(nvc); CloseHandle(n1c);
        SetLastError(0);
        void* n2 = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, mapName);
        unsigned eNamed = GetLastError();
        char* nv2 = static_cast<char*>(MapViewOfFile(n2, 2, 0, 0, 0));
        bool fresh = nv2 && nv2[0] == 0;
        // distinct names, one per call: nothing may pile up (a leak ends in failures near the descriptor limit)
        long long fd2 = probe_fd(); unsigned nfails = 0;
        for (int i = 0; i < 2000; i++) {
            char nm[64]; char* q = put(nm, "hsml-uniq-"); q = putn(q, static_cast<unsigned>(sc(39, 0, 0, 0, 0)), 10); q = put(q, "-"); q = putn(q, static_cast<unsigned>(i), 10); *q = 0;
            void* nh = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nm);
            if (!nh) { nfails++; continue; }
            CloseHandle(nh);
        }
        long long fd3 = probe_fd();
        o = put(b, "mappings: 2000 create/map/close/unmap rounds, failures "); o = putn(o, fails, 10);
        o = put(o, ", descriptors leaked "); o = putn(o, static_cast<unsigned>(fd1 - fd0), 10);
        o = put(o, "; view outlives its closed handle: "); o = put(o, alive ? "yes" : "NO"); o = put(o, ", unmap "); o = putn(o, static_cast<unsigned>(un), 10);
        o = put(o, ", unmap again "); o = putn(o, static_cast<unsigned>(again), 10); o = put(o, " error "); o = putn(o, eAgain, 10);
        o = put(o, "; named, while open: error "); o = putn(o, eShared, 10); o = put(o, " shared: "); o = put(o, shared ? "yes" : "NO");
        o = put(o, ", with only a view open: error "); o = putn(o, eHeld, 10); o = put(o, " "); o = put(o, viewHolds && heldSame ? "same" : "NOT same");
        o = put(o, "; named after all closed: error "); o = putn(o, eNamed, 10); o = put(o, ", fresh zeroed memory: "); o = put(o, fresh ? "yes" : "NO");
        o = put(o, "; 2000 distinct names: failures "); o = putn(o, nfails, 10); o = put(o, ", descriptors leaked "); o = putn(o, static_cast<unsigned>(fd3 - fd2), 10);
        *o = 0; api->Log("shimdll", b);
        if (nv2) UnmapViewOfFile(nv2);
        if (n2) CloseHandle(n2);
    }
    { // file mappings share the cap of 1024 with file handles and streams: a handle and the memfd behind it take a slot each, every view
      // one more; the loop stops with ERROR_NOT_ENOUGH_MEMORY (8), and closing / unmapping gives the slots back
        static void* hs[1100];
        static void* vs2[1100];
        unsigned n = 0, last = 0;
        for (; n < 1100; n++) { SetLastError(0); hs[n] = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nullptr); if (!hs[n]) { last = GetLastError(); break; } }
        unsigned closed = 0; for (unsigned i = 0; i < n; i++) closed += CloseHandle(hs[i]) ? 1 : 0;
        void* again = CreateFileMappingA(reinterpret_cast<void*>(-1), nullptr, 4, 0, 4096, nullptr);
        bool againOk = again != nullptr;
        unsigned nv = 0, lastv = 0;
        for (; againOk && nv < 1100; nv++) { SetLastError(0); vs2[nv] = MapViewOfFile(again, 2, 0, 0, 0); if (!vs2[nv]) { lastv = GetLastError(); break; } }
        unsigned unm = 0; for (unsigned i = 0; i < nv; i++) unm += UnmapViewOfFile(vs2[i]) ? 1 : 0;
        void* v1 = againOk ? MapViewOfFile(again, 2, 0, 0, 0) : nullptr;
        if (v1) UnmapViewOfFile(v1);
        if (again) CloseHandle(again);
        o = put(b, "mapping cap: created "); o = putn(o, n, 10); o = put(o, " then error "); o = putn(o, last, 10); o = put(o, ", closed "); o = putn(o, closed, 10);
        o = put(o, ", then one more "); o = put(o, againOk ? "ok" : "FAILED");
        o = put(o, "; views of it: mapped "); o = putn(o, nv, 10); o = put(o, " then error "); o = putn(o, lastv, 10); o = put(o, ", unmapped "); o = putn(o, unm, 10);
        o = put(o, ", then one more "); o = put(o, v1 ? "ok" : "FAILED");
        *o = 0; api->Log("shimdll", b);
    }
    { // printf: exact fit, caps on width and precision, no exception out of a thunk
        char z[8] = "ZZZZZZ";
        int r1 = vs(1, z, 5, "%s", "abcde");   // _vsnprintf passes bit 0 (legacy null termination)
        bool exact = r1 == 5 && z[5] == 'Z' && z[0] == 'a' && z[4] == 'e';
        char t1[8] = "ZZZZZZ", t2[8] = "ZZZZZZ", t3[8] = "ZZZZZZ";
        int r2 = vs(1, t1, 4, "%s", "abcde"), r3 = vs(2, t2, 5, "%s", "abcde"), r4 = vs(0, t3, 4, "%s", "abcde");
        bool cut = t1[0] == 'a' && t1[3] == 'd' && t1[4] == 'Z';   // count characters, no NUL, nothing past them
        char sink[4] = "ZZZ";
        int n1 = vs(1, nullptr, 0, "%s", "abcde"), n2 = vs(2, nullptr, 0, "%s", "abcde"), n3 = vs(0, nullptr, 0, "%s", "abcde");
        int z1 = vs(1, sink, 0, "%s", "abcde"), z2 = vs(1, sink, 0, "%s", ""), z3 = vs(2, sink, 0, "%s", "abcde"), z4 = vs(0, sink, 0, "%s", "abcde");
        bool untouched = sink[0] == 'Z';
        char small[16];
        int w1 = vs(2, small, 16, "%2000000000d", 1), w2 = vs(2, small, 16, "%99999999999999999999d", 1);
        int w3 = vs(2, small, 16, "%*d", -2147483647 - 1, 5), w4 = vs(2, small, 16, "%.2000000000d", 1), w5 = vs(2, small, 16, "%4096d", 1);
        char* f = g_bigfmt; for (int i = 0; i < 20000; i++) f = put(f, "%4096d"); *f = 0;
        struct { u64 cur, max; } rl, lim;
        sc(97, 9, reinterpret_cast<long long>(&rl), 0, 0);
        lim = rl; lim.cur = vm_bytes() + (40ull << 20);
        if (lim.cur < rl.cur) sc(160, 9, reinterpret_cast<long long>(&lim), 0, 0);
        int big = vs(2, small, 16, g_bigfmt, 1);
        int bigf = vf(2, __acrt_iob_func(1), g_bigfmt, 1);   // (the same squeeze through a stream: the exception must be caught in the shim)
        sc(160, 9, reinterpret_cast<long long>(&rl), 0, 0);
        o = put(b, "printf: legacy exact fit returns "); o = putn(o, static_cast<unsigned>(r1), 10); o = put(o, exact ? ", no NUL written" : ", WRONG bytes");
        o = put(o, "; legacy truncation "); o = put(o, r2 == -1 ? "-1" : "NOT -1"); o = put(o, cut ? ", count characters and no NUL" : ", WRONG bytes");
        o = put(o, ", standard "); o = putn(o, static_cast<unsigned>(r3), 10);
        o = put(o, " ["); o = put(o, t2); o = put(o, "], neither bit "); o = put(o, r4 == -2 ? "-2" : "NOT -2"); o = put(o, " ["); o = put(o, t3);
        o = put(o, "]; no buffer, count 0: "); o = putn(o, static_cast<unsigned>(n1), 10); *o++ = ' '; o = putn(o, static_cast<unsigned>(n2), 10); *o++ = ' '; o = putn(o, static_cast<unsigned>(n3), 10);
        o = put(o, "; buffer, count 0: "); o = put(o, z1 == -1 ? "-1" : "NOT -1"); o = put(o, " "); o = putn(o, static_cast<unsigned>(z2), 10); o = put(o, " ");
        o = putn(o, static_cast<unsigned>(z3), 10); o = put(o, " "); o = put(o, z4 == -1 ? "-1" : "NOT -1"); o = put(o, untouched ? ", untouched" : ", WRITTEN");
        o = put(o, "; caps "); o = putn(o, static_cast<unsigned>(w1), 10); *o++ = ' '; o = putn(o, static_cast<unsigned>(w2), 10); *o++ = ' ';
        o = putn(o, static_cast<unsigned>(w3), 10); *o++ = ' '; o = putn(o, static_cast<unsigned>(w4), 10); *o++ = ' '; o = putn(o, static_cast<unsigned>(w5), 10);
        o = put(o, "; out of memory returns "); o = put(o, big == -1 ? "-1" : "NOT -1");
        o = put(o, "; vfprintf out of memory returns "); o = put(o, bigf == -1 ? "-1" : "NOT -1"); *o = 0; api->Log("shimdll", b);
    }
    { // time
        u64 t0 = GetTickCount64();
        Sleep(50);
        u64 d = GetTickCount64() - t0;
        o = put(b, "time: Sleep(50) moved GetTickCount64 by 50..1999 ms: "); o = put(o, d >= 50 && d < 2000 ? "yes" : "NO"); *o = 0; api->Log("shimdll", b);
    }
    { // WriteProcessMemory: own process only
        void* me = GetCurrentProcess();
        u64 w1 = 99, w2 = 99, w3 = 99, w4 = 99, w5 = 99;
        int r1 = WriteProcessMemory(me, g_wbuf, "ZZZ", 3, &w1);
        char* p = static_cast<char*>(VirtualAlloc(nullptr, 4096, 0x3000, 4));
        p[0] = 'a'; p[1] = 'b';
        unsigned old;
        VirtualProtect(p, 4096, 2, &old);   // read-only: only /proc/self/mem gets a write through
        int r2 = WriteProcessMemory(me, p, "QQ", 2, &w2);
        char c0 = p[0], c1 = p[1];
        SetLastError(0);
        int r3 = WriteProcessMemory(reinterpret_cast<void*>(0x1234), g_wbuf + 8, "BAD", 3, &w3);
        unsigned e3 = GetLastError();
        SetLastError(0);
        int r4 = WriteProcessMemory(me, reinterpret_cast<void*>(8), "x", 1, &w4);
        unsigned e4 = GetLastError();
        int r5 = WriteProcessMemory(me, g_wbuf, "", 0, &w5);
        o = put(b, "WriteProcessMemory: own data "); o = putn(o, static_cast<unsigned>(r1), 10); o = put(o, " wrote "); o = putn(o, w1, 10);
        o = put(o, " now "); g_wbuf[8] = 0; o = put(o, g_wbuf);
        o = put(o, "; read-only page "); o = putn(o, static_cast<unsigned>(r2), 10); o = put(o, " wrote "); o = putn(o, w2, 10);
        o = put(o, " now "); *o++ = c0; *o++ = c1;
        o = put(o, "; other process "); o = putn(o, static_cast<unsigned>(r3), 10); o = put(o, " error "); o = putn(o, e3, 10);
        o = put(o, " wrote "); o = putn(o, w3, 10); o = put(o, "; unmapped "); o = putn(o, static_cast<unsigned>(r4), 10);
        o = put(o, " error "); o = putn(o, e4, 10); o = put(o, " wrote "); o = putn(o, w4, 10);
        o = put(o, "; zero bytes "); o = putn(o, static_cast<unsigned>(r5), 10); *o = 0; api->Log("shimdll", b);
    }
    { // RtlLookupFunctionEntry: the game ELF's sized function symbols (hos_addr_f1000 holds f_80001000's raw host address)
        u64 raw = *reinterpret_cast<u64*>(api->HostSym("hos_addr_f1000"));
        u64 base = 0xdead, base2 = 0xdead, base3 = 0xdead, base4 = 0xdead, base5 = 0xdead;
        const unsigned* rf = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(raw, &base, nullptr));
        u64 begin = rf ? base + rf[0] : 0, size = rf ? static_cast<u64>(rf[1]) - rf[0] : 0;
        const unsigned* mid = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(raw + 1, &base2, nullptr));
        bool midSame = mid && mid == rf && base2 == base;   // (the same stable entry, as on Windows: a caller may hold several)
        const unsigned* last = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(raw + size - 1, &base4, nullptr));
        const unsigned* past = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(raw + size, &base5, nullptr));
        u64 data = reinterpret_cast<u64>(&g_val);
        bool dataNull = RtlLookupFunctionEntry(data, &base3, nullptr) == 0 && base3 == 0;
        bool dllNull = RtlLookupFunctionEntry(reinterpret_cast<u64>(&__ImageBase) + 0x1000, &base3, nullptr) == 0;
        bool zeroNull = RtlLookupFunctionEntry(0, &base3, nullptr) == 0;
        o = put(b, "RtlLookupFunctionEntry(f_80001000): found "); o = put(o, rf ? "yes" : "NO"); o = put(o, ", ImageBase + Begin == the host address: ");
        o = put(o, rf && begin == raw ? "yes" : "NO"); o = put(o, ", size "); o = putn(o, size, 10);
        o = put(o, ", UnwindData "); o = putn(o, rf ? rf[2] : 99, 10);
        o = put(o, ", middle finds it: "); o = put(o, midSame ? "yes" : "NO");
        o = put(o, ", last byte finds it: "); o = put(o, last && last[0] == rf[0] ? "yes" : "NO");
        o = put(o, ", first byte after: "); o = put(o, past != rf ? "another or none" : "SAME");
        o = put(o, ", data NULL: "); o = put(o, dataNull ? "yes" : "NO");
        o = put(o, ", DLL NULL: "); o = put(o, dllNull ? "yes" : "NO");
        o = put(o, ", 0 NULL: "); o = put(o, zeroNull ? "yes" : "NO"); *o = 0; api->Log("shimdll", b);
    }
    { // RtlLookupFunctionEntry looks only at the game's own code (the host ELF's symbols): a thunk is not the function, so it finds nothing
        u64 th = api->HostOf(0x80001000);
        u64 base = 0xdead, bm = 0xdead, bs = 0xdead, bt = 0xdead;
        const unsigned* rf = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(th, &base, nullptr));
        const unsigned* m1 = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(th + 1, &bm, nullptr));
        // a detour's SysV thunk sits just before the Windows thunk of its trampoline (BridgeHook makes them in that order)
        g_nextPass = reinterpret_cast<FnP>(api->Hook("shimdll", 0x80001100, reinterpret_cast<void*>(DetPass)));
        u64 tr = reinterpret_cast<u64>(g_nextPass);
        const unsigned* sv = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(tr - 32, &bs, nullptr));
        const unsigned* tw = reinterpret_cast<const unsigned*>(RtlLookupFunctionEntry(tr, &bt, nullptr));
        o = put(b, "RtlLookupFunctionEntry(thunk of f_80001000): NULL "); o = put(o, !rf && !base ? "yes" : "NO");
        o = put(o, "; mid-thunk NULL: "); o = put(o, !m1 && !bm ? "yes" : "NO");
        o = put(o, "; SysV detour thunk NULL: "); o = put(o, g_nextPass && !sv && !bs ? "yes" : "NO");
        o = put(o, "; thunk of a trampoline NULL: "); o = put(o, g_nextPass && !tw && !bt ? "yes" : "NO"); *o = 0; api->Log("shimdll", b);
    }
    return 1;
#else
    char b[256], *o;
#ifdef FAKEIMP
    if (api->version == 0xdead) FAKEIMP();   // (never taken: the import is what counts)
#endif
#ifdef ORDIMP
    if (api->version == 0xdead) HsmlTestOrdinal();
#endif
    o = put(b, "relocated pointer reads "); o = putn(o, static_cast<unsigned>(*g_ptr), 10);
    o = put(o, g_ptr == &g_val ? ", points at its own variable" : ", WRONG target");
    o = put(o, ", string reads \""); o = put(o, g_str); o = put(o, "\"");
    *o = 0; api->Log("alpha", b);
    o = put(b, "image base "); o = putn(o, reinterpret_cast<unsigned long long>(&__ImageBase), 16);
    o = put(o, reinterpret_cast<unsigned long long>(&__ImageBase) != 0x10000000ull ? ": moved from its preferred base 10000000" : ": at its preferred base");
    *o = 0; api->Log("alpha", b);
    SetLastError(1234);
    o = put(b, "last error through KERNEL32: "); o = putn(o, GetLastError(), 10);
    *o = 0; api->Log("alpha", b);
    o = put(b, "api version "); o = putn(o, api->version, 10); o = put(o, ", HostOf returns "); o = putn(o, api->HostOf(0x1000), 10);
    o = put(o, ", modDir ends "); { const char* e = dir; while (*e) e++; o = put(o, e - dir >= 4 ? e - 4 : dir); }
    *o = 0; api->Log("alpha", b);
    return 1;
#endif
}
#endif   // NOINIT
