// HSML loader core: <game>\hsml\hsml.dll. Loaded by a proxy DLL (proxy.cpp: mfplat.dll, ...) the port
// imports, which calls HsmlCoreStart once per process. Which exe: any whose symbols (syms.hpp: COFF table, or a .map
// beside it) have f_<guest> functions, not a list of names. <game> is the exe's folder, or the folder above when the exe
// sits in bin\. Reads the symbols, installs detours for mods (chained when several hook one function; prologues
// relocated by x64len.hpp) and loads <game>\mods\<name>\hsml\*.dll and ...\hookshot\*.dll. Log: <game>\hsml.log.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <vector>
#include <map>
#include <algorithm>
#include <string>
#include "../hsml.h"
#include "syms.hpp"
#include "x64len.hpp"

typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;

#define HSML_RELEASE "2.0.2"

namespace {

constexpr u64 MEM_BASE = 0x100000000000ull, MAIN_BASE = 0x80020000ull;

FILE* g_log;
CRITICAL_SECTION g_logLock;
char g_dir[MAX_PATH], g_exe[MAX_PATH], g_port[64];

void Logf(const char* mod, const char* fmt, ...) {
    if (!g_log) return;
    EnterCriticalSection(&g_logLock);
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d [%s] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, mod ? mod : "hsml");
    va_list a; va_start(a, fmt); vfprintf(g_log, fmt, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
    LeaveCriticalSection(&g_logLock);
}

syms::Table g_syms;
u64 HostOf(u64 guest) { return g_syms.HostOf(guest); }
u64 HostSym(const char* name) { return name ? g_syms.Find(name) : 0; }

// ---- detours ----------------------------------------------------------------------------------------------------
// First hook on a function: 5-byte jmp at its start (whole instructions moved, relocated, to a trampoline) to a relay
// `jmp [slot]` near the exe. A second hook only changes the slot and gets the first detour as its "go on".
constexpr int kHookBytes = 128, kTramp = 16;   // per hook: relay (jmp [rip+0] + slot) at 0, trampoline at 16
u8* AllocNear(u64 target) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    u64 gran = si.dwAllocationGranularity;
    for (u64 a = (target & ~(gran - 1)) + gran; a < target + 0x7ff00000ull; a += gran) {
        void* p = VirtualAlloc(reinterpret_cast<void*>(a), 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return static_cast<u8*>(p);
    }
    return nullptr;
}
void AbsJmp(u8* at, u64 to) { at[0] = 0xff; at[1] = 0x25; memset(at + 2, 0, 4); memcpy(at + 6, &to, 8); }

struct Detour { u64 target; void** slot; };
std::vector<Detour> g_detours;
std::vector<std::pair<u8*, int>> g_pages;   // pages near the exe, bytes used
const char* Name(u64 guest, u64 host) {   // for the log: f_<guest> or the host address
    static thread_local char b[40];
    snprintf(b, sizeof b, guest ? "f_%llx" : "host %llx", static_cast<unsigned long long>(guest ? guest : host));
    return b;
}
CRITICAL_SECTION g_hookLock;

u8* Slot(u64 target) {   // kHookBytes in a page within rel32 reach of target
    for (auto& p : g_pages) {
        int64_t d = reinterpret_cast<int64_t>(p.first) - static_cast<int64_t>(target);
        if (p.second + kHookBytes <= 0x10000 && d > -0x7ff00000ll && d < 0x7ff00000ll) { u8* r = p.first + p.second; p.second += kHookBytes; return r; }
    }
    u8* np = AllocNear(target);
    if (!np) return nullptr;
    g_pages.push_back({np, kHookBytes});
    return np;
}

void* HookLocked(const char* mod, u64 guest, u64 target, void* detour) {   // guest 0: a host function
    for (Detour& d : g_detours) if (d.target == target) {   // already hooked by a mod: chain in front of it
        void* next = *d.slot;
        InterlockedExchangePointer(d.slot, detour);
        Logf(mod, "hook %s: chained (another mod hooks it too)", Name(guest, target));
        return next;
    }
    u8* t = reinterpret_cast<u8*>(target);
    x64::Plan pl = x64::PlanSteal(t);
    if (!pl.ok) {
        Logf(mod, "hook %s: can't move its first bytes (%s, byte %02x at +%d)%s", Name(guest, target), pl.why, pl.badByte, pl.badAt,
             t[0] == 0xe9 && !pl.ok ? " (hooked by something outside HSML?)" : "");
        return nullptr;
    }
    u8* relay = Slot(target);
    if (!relay) { Logf(mod, "hook %s: no memory near the exe", Name(guest, target)); return nullptr; }
    u8* tramp = relay + kTramp;
    if (pl.outLen + 14 > kHookBytes - kTramp || !x64::Relocate(pl, t, tramp)) {
        Logf(mod, "hook %s: its first bytes can't be moved to the trampoline (out of reach)", Name(guest, target));
        return nullptr;   // (the slot stays used: 128 bytes)
    }
    AbsJmp(tramp + pl.outLen, target + pl.len);
    int64_t rel = reinterpret_cast<int64_t>(relay) - static_cast<int64_t>(target + 5);
    AbsJmp(relay, reinterpret_cast<u64>(detour));
    void** slot = reinterpret_cast<void**>(relay + 6);
    DWORD old; VirtualProtect(t, pl.len, PAGE_EXECUTE_READWRITE, &old);
    u8 patch[32]; memcpy(patch, t, pl.len);
    patch[0] = 0xe9; int32_t r32 = static_cast<int32_t>(rel); memcpy(patch + 1, &r32, 4);
    for (int i = 5; i < pl.len; i++) patch[i] = 0xcc;   // (never run: the jmp skips them)
    memcpy(t, patch, pl.len);
    VirtualProtect(t, pl.len, old, &old);
    FlushInstructionCache(GetCurrentProcess(), t, pl.len);
    g_detours.push_back({target, slot});
    Logf(mod, "hook %s at %llx (%d bytes moved)", Name(guest, target), static_cast<unsigned long long>(target), pl.len);
    return tramp;
}
void* Hook(const char* mod, u64 guest, void* detour) {
    u64 target = HostOf(guest);
    if (!target) { Logf(mod, "hook f_%llx: not in this build of the game", static_cast<unsigned long long>(guest)); return nullptr; }
    EnterCriticalSection(&g_hookLock);
    void* r = HookLocked(mod, guest, target, detour);
    LeaveCriticalSection(&g_hookLock);
    return r;
}
void* HookHost(const char* mod, uint64_t host, void* detour) {
    if (!host) return nullptr;
    EnterCriticalSection(&g_hookLock);
    void* r = HookLocked(mod, 0, host, detour);
    LeaveCriticalSection(&g_hookLock);
    return r;
}
void ApiLog(const char* mod, const char* text) { Logf(mod, "%s", text); }

HsmlApi g_api;

// ---- the shared menu: <game>\hsml\hsml-ui.dll (ui/), loaded before the mods. Without it the menu calls of the API
// answer 0 and the mods run as before ---------------------------------------------------------------------------------
struct {
    int (*Start)(const HsmlApi*);
    void (*Mod)(const char* folder, const char* dir, int state);   // 0 off, 1 running, 2 failed, 3 its HsmlInit runs now
    int (*Register)(const char* folder, const char* mod, const HsmlMenuPage*);
    void (*OpenPage)(const char* mod);
    int (*IsOpen)();
    int (*TakesPad)();
    bool on;
} g_ui;
const char* g_curFolder;   // the mod folder whose HsmlInit runs (MenuRegister belongs to it)
int MenuRegister(const char* mod, const HsmlMenuPage* page) { return g_ui.on ? g_ui.Register(g_curFolder, mod, page) : 0; }
void MenuOpenPage(const char* mod) { if (g_ui.on) g_ui.OpenPage(mod); }
int MenuIsOpen() { return g_ui.on ? g_ui.IsOpen() : 0; }
int MenuTakesPad() { return g_ui.on ? g_ui.TakesPad() : 0; }
void UiMod(const char* folder, const char* dir, int state) { if (g_ui.on) g_ui.Mod(folder, dir, state); }

void LoadUi() {
    char dll[MAX_PATH];
    snprintf(dll, sizeof dll, "%s\\hsml\\hsml-ui.dll", g_dir);
    if (GetFileAttributesA(dll) == INVALID_FILE_ATTRIBUTES) { Logf(nullptr, "no hsml\\hsml-ui.dll: mods run without the shared menu"); return; }
    HMODULE m = LoadLibraryExA(dll, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!m) { Logf(nullptr, "hsml-ui.dll: load failed (error %lu): no shared menu", GetLastError()); return; }
#define UI(field, name) g_ui.field = reinterpret_cast<decltype(g_ui.field)>(reinterpret_cast<void*>(GetProcAddress(m, name)))
    UI(Start, "HsmlUiStart"); UI(Mod, "HsmlUiMod"); UI(Register, "HsmlUiRegister"); UI(OpenPage, "HsmlUiOpenPage");
    UI(IsOpen, "HsmlUiIsOpen"); UI(TakesPad, "HsmlUiTakesPad");
#undef UI
    if (!g_ui.Start || !g_ui.Mod || !g_ui.Register || !g_ui.OpenPage || !g_ui.IsOpen || !g_ui.TakesPad) { Logf(nullptr, "hsml-ui.dll: not this HSML's menu (exports missing): no shared menu"); return; }
    g_ui.on = g_ui.Start(&g_api) != 0;
    Logf(nullptr, "shared menu: %s", g_ui.on ? "on" : "off (see its lines above)");
}

// ---- mods -------------------------------------------------------------------------------------------------------
// On / Off from the menu: a running mod's folder can't be renamed (its DLL is loaded), so the menu leaves its wishes
// in <game>\hsml\onoff.txt ("off = <folder>" / "on = <folder>", the folder's name as it is now) and they are carried
// out here, before the mods load: off = the folder gets a _ in front, on = its leading _ or - goes
void ApplyOnOff() {
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s\\hsml\\onoff.txt", g_dir);
    FILE* f = fopen(path, "rb");
    if (!f) return;
    char line[400];
    while (fgets(line, sizeof line, f)) {
        char* eq = strchr(line, '=');
        if (!eq || line[0] == '#') continue;
        bool on = !strncmp(line, "on", 2), off = !strncmp(line, "off", 3);
        char* name = eq + 1; while (*name == ' ' || *name == '\t') name++;
        for (char* e = name + strlen(name); e > name && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        bool isOff = name[0] == '_' || name[0] == '-';
        if ((!on && !off) || !name[0] || strpbrk(name, "\\/:") || !strcmp(name, "..") || on != isOff) continue;
        char from[MAX_PATH], to[MAX_PATH];
        snprintf(from, sizeof from, "%s\\mods\\%s", g_dir, name);
        if (on) snprintf(to, sizeof to, "%s\\mods\\%s", g_dir, name + 1); else snprintf(to, sizeof to, "%s\\mods\\_%s", g_dir, name);
        if (MoveFileA(from, to)) Logf(nullptr, "%s: turned %s in the menu: the folder is now mods\\%s%s", name, on ? "on" : "off", on ? "" : "_", on ? name + 1 : name);
        else Logf(nullptr, "%s: could not be turned %s (rename failed, error %lu): it stays as it is", name, on ? "on" : "off", GetLastError());
    }
    fclose(f);
    DeleteFileA(path);
}

void LoadMods() {
    char pattern[MAX_PATH];
    snprintf(pattern, sizeof pattern, "%s\\mods\\*", g_dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) { Logf(nullptr, "no mods folder"); return; }
    std::vector<std::string> dirs;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
        dirs.push_back(fd.cFileName);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    std::sort(dirs.begin(), dirs.end());
    int loaded = 0;
    for (const std::string& d : dirs) {
        char modDir[MAX_PATH], dllPat[MAX_PATH];
        snprintf(modDir, sizeof modDir, "%s\\mods\\%s", g_dir, d.c_str());
        std::vector<std::string> seen;   // a DLL name in both hsml\ and hookshot\ loads once (from hsml\)
        for (const char* sub : {"hsml", "hookshot"}) {   // hsml\: any port; hookshot\: the 1.0 layout, still read
            snprintf(dllPat, sizeof dllPat, "%s\\%s\\*.dll", modDir, sub);
            HANDLE hd = FindFirstFileA(dllPat, &fd);
            if (hd == INVALID_HANDLE_VALUE) continue;
            do {
                bool dup = false;
                for (const std::string& n : seen) dup |= !_stricmp(n.c_str(), fd.cFileName);
                if (dup) { Logf(nullptr, "%s\\%s\\%s: skipped (already loaded from hsml\\)", d.c_str(), sub, fd.cFileName); continue; }
                seen.push_back(fd.cFileName);
                if (d[0] == '-' || d[0] == '_') { Logf(nullptr, "%s\\%s\\%s: off (folder name starts with %c)", d.c_str(), sub, fd.cFileName, d[0]); UiMod(d.c_str(), modDir, 0); continue; }
                char dll[MAX_PATH]; snprintf(dll, sizeof dll, "%s\\%s\\%s", modDir, sub, fd.cFileName);
                HMODULE m = LoadLibraryExA(dll, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
                auto init = m ? reinterpret_cast<HsmlInitFn>(GetProcAddress(m, "HsmlInit")) : nullptr;
                if (!init) { Logf(nullptr, "%s: %s", dll, m ? "no HsmlInit export: not a HSML mod" : "load failed"); if (m) FreeLibrary(m); else UiMod(d.c_str(), modDir, 2); continue; }
                UiMod(d.c_str(), modDir, 3);
                g_curFolder = d.c_str();
                int ok = init(&g_api, modDir);
                g_curFolder = nullptr;
                UiMod(d.c_str(), modDir, ok ? 1 : 2);
                Logf(nullptr, "%s\\%s\\%s: %s", d.c_str(), sub, fd.cFileName, ok ? "loaded" : "not installed (see its lines above)");
                loaded += ok != 0;
            } while (FindNextFileA(hd, &fd));
            FindClose(hd);
        }
    }
    Logf(nullptr, "%d mod(s) loaded", loaded);
}

// The ports known by name: they always get hsml.log, so missing symbols show there. Any other exe is a port only if it
// has f_ symbols; without them HSML only forwards and writes nothing.
const struct { const char* exe; const char* port; } kKnown[] = {
    {"hookshot.exe", "hookshot"}, {"longshot.exe", "longshot"}, {"triforce.exe", "triforce"}, {"relink-game.exe", "relink"},
};

void PortOf(const char* exe, bool* known) {
    const char* nm = strrchr(exe, '\\') + 1;
    *known = false;
    for (auto& k : kKnown) if (!_stricmp(nm, k.exe)) { snprintf(g_port, sizeof g_port, "%s", k.port); *known = true; return; }
    snprintf(g_port, sizeof g_port, "%s", nm);
    char* dot = strrchr(g_port, '.'); if (dot) *dot = 0;
    for (char* c = g_port; *c; c++) *c = static_cast<char>(tolower(static_cast<unsigned char>(*c)));
}

void GameDirOf(const char* exe) {
    strcpy(g_dir, exe);
    *strrchr(g_dir, '\\') = 0;                                            // the exe's folder
    char* s = strrchr(g_dir, '\\');
    if (s && !_stricmp(s + 1, "bin")) *s = 0;                             // <game>\bin\x.exe -> <game>
}

void Start(const char* proxy) {
    GetModuleFileNameA(nullptr, g_exe, MAX_PATH);
    if (!strrchr(g_exe, '\\')) return;
    bool known;
    PortOf(g_exe, &known);
    GameDirOf(g_exe);
    u64 base = reinterpret_cast<u64>(GetModuleHandleA(nullptr));
    bool syms = syms::Load(g_syms, g_exe, base);                         // (log not open yet: silent)
    if (!syms && known) {   // a launcher with the port's name (Hookshot: <game>\hookshot.exe starts bin\hookshot.exe): silent
        char inBin[MAX_PATH];
        snprintf(inBin, sizeof inBin, "%s\\bin\\%s", g_dir, strrchr(g_exe, '\\') + 1);
        if (_stricmp(inBin, g_exe) && GetFileAttributesA(inBin) != INVALID_FILE_ATTRIBUTES) return;
    }
    if (!known && !syms) return;
    char path[MAX_PATH]; snprintf(path, sizeof path, "%s\\hsml.log", g_dir);
    g_log = fopen(path, "w");
    char self[MAX_PATH] = "?";
    HMODULE me = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&Start), &me)) GetModuleFileNameA(me, self, MAX_PATH);
    Logf(nullptr, "HSML %s (%s, through %s) in %s (port %s), game folder %s", HSML_RELEASE, self, proxy, g_exe, g_port, g_dir);
    if (!syms) { Logf(nullptr, "symbols: %s: mods not loaded", g_syms.why.c_str()); return; }
    Logf(nullptr, "symbols: %zu guest functions, from the %s", g_syms.guest.size(), g_syms.source.c_str());
    InitializeCriticalSection(&g_hookLock);
    g_api = {HSML_VERSION, sizeof(HsmlApi), MEM_BASE, MAIN_BASE, g_dir, HostOf, Hook, ApiLog, HostSym, HookHost,
             g_port, g_exe, HSML_RELEASE, MenuRegister, MenuOpenPage, MenuIsOpen, MenuTakesPad};
    LoadUi();
    ApplyOnOff();
    LoadMods();
}

}  // namespace

#ifdef HS_TEST   // offline (build.sh test): symbols and prologues of the given functions against the exe mapped as an image
static int Check(const char* label, u64 h, bool hook, u64 base) {
    if (!h) { Logf(nullptr, "%s MISSING", label); return 1; }
    if (!hook) { Logf(nullptr, "%s rva %llx found", label, static_cast<unsigned long long>(h - base)); return 0; }
    x64::Plan pl = x64::PlanSteal(reinterpret_cast<const u8*>(h));
    if (pl.ok) Logf(nullptr, "%s rva %llx prologue ok (%d bytes)", label, static_cast<unsigned long long>(h - base), pl.len);
    else Logf(nullptr, "%s rva %llx PROLOGUE BAD: %s, byte %02x at +%d", label, static_cast<unsigned long long>(h - base), pl.why, pl.badByte, pl.badAt);
    return !pl.ok;
}
int main(int argc, char** argv) {
    g_log = stdout; InitializeCriticalSection(&g_logLock);
    if (argc < 2) { printf("usage: hsmltest <exe> [h<guest> | <guest> | @<host symbol> | all] ...\n"); return 2; }
    HMODULE m = LoadLibraryExA(argv[1], nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!m) { Logf(nullptr, "map failed %lu", GetLastError()); return 1; }
    u64 base = reinterpret_cast<u64>(m) & ~3ull;
    bool known; PortOf(argv[1], &known);
    if (!syms::Load(g_syms, argv[1], base)) { Logf(nullptr, "symbols: %s", g_syms.why.c_str()); return 1; }
    Logf(nullptr, "port %s: %zu guest functions, from the %s", g_port, g_syms.guest.size(), g_syms.source.c_str());
    int bad = 0;
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "all")) {   // every f_ function: could HSML hook it? (no result code: a survey)
            std::map<std::string, int> why;
            size_t ok = 0;
            for (auto& s : g_syms.guest) {
                x64::Plan pl = x64::PlanSteal(reinterpret_cast<const u8*>(s.host));
                if (pl.ok) { ok++; continue; }
                char k[96]; snprintf(k, sizeof k, "%s (byte %02x at +%d)", pl.why, pl.badByte, pl.badAt);
                why[k]++;
            }
            Logf(nullptr, "all: %zu of %zu functions hookable", ok, g_syms.guest.size());
            std::vector<std::pair<int, std::string>> top;
            for (auto& w : why) top.push_back({w.second, w.first});
            std::sort(top.rbegin(), top.rend());
            for (size_t k = 0; k < top.size() && k < 12; k++) Logf(nullptr, "  %6d %s", top[k].first, top[k].second.c_str());
            continue;
        }
        if (argv[i][0] == '@') { bad += Check(argv[i] + 1, HostSym(argv[i] + 1), true, base); continue; }
        bool hook = argv[i][0] == 'h';   // h<addr>: will be hooked, so its first bytes must be movable
        u64 g = strtoull(argv[i] + hook, nullptr, 16);
        char label[32]; snprintf(label, sizeof label, "f_%llx", static_cast<unsigned long long>(g));
        bad += Check(label, HostOf(g), hook, base);
    }
    return bad;
}
#else
// Called by the proxy DLL (from its DllMain) after it set up forwarding. Once per process: the named mutex also keeps
// out a HSML 1.x loader (dbghelp.dll / winmm.dll with the loader built in) that runs in the same process.
extern "C" __declspec(dllexport) int HsmlCoreStart(const char* proxy) {
    static LONG once;
    if (InterlockedExchange(&once, 1)) return 0;
    char name[64];
    snprintf(name, sizeof name, "Local\\hsml-%lu", GetCurrentProcessId());
    HANDLE m = CreateMutexA(nullptr, FALSE, name);   // kept open for the process's life
    if (!m || GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    InitializeCriticalSection(&g_logLock);
    Start(proxy ? proxy : "?");
    return 1;
}
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
#endif
