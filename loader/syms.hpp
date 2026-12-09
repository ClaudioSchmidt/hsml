// HSML: the exe's symbols (header only; core.cpp and the offline test). Two sources, in this order:
//   1. the COFF symbol table in the exe (llvm-mingw / GNU ld links keep it: Hookshot, Longshot, Triforce, ReLink)
//   2. <exe>.map beside the exe (an MSVC-style map: lld-link /map, link.exe /map), for ports linked without a symbol table.
//      Only used when it belongs to this exe: same link timestamp, or (timestamp 0) written within an hour after the exe.
// Guest functions are f_<guest hex>; HostSym finds any other name (the port's runtime: hos_*, rx_*, ...).
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <algorithm>

namespace syms {

struct Sym { uint64_t guest; uint64_t host; };
struct Named { std::string name; uint64_t host; };

struct Table {
    std::vector<Sym> guest;         // sorted by guest
    std::vector<uint8_t> coff;      // raw COFF symbols + string table (source 1), for Find
    std::vector<char> strs;
    std::vector<Named> named;       // non-f_ names from a map (source 2), sorted by name
    uint64_t base = 0;
    const IMAGE_SECTION_HEADER* sec = nullptr; int nSec = 0;
    std::string source, why;        // "COFF symbol table" / "<file>.map"; why: what failed

    uint64_t HostOf(uint64_t g) const {
        auto it = std::lower_bound(guest.begin(), guest.end(), g, [](const Sym& s, uint64_t v) { return s.guest < v; });
        return it != guest.end() && it->guest == g ? it->host : 0;
    }
    uint64_t Find(const char* want) const {
        size_t wl = strlen(want);
        if (!named.empty()) {
            auto it = std::lower_bound(named.begin(), named.end(), want, [](const Named& n, const char* w) { return n.name < w; });
            return it != named.end() && it->name == want ? it->host : 0;
        }
        size_t n = coff.size() / 18;
        for (size_t i = 0; i < n; ) {
            const uint8_t* s = &coff[i * 18];
            const char* name; size_t len;
            if (!*reinterpret_cast<const uint32_t*>(s)) {
                uint32_t o = *reinterpret_cast<const uint32_t*>(s + 4);
                if (o >= strs.size()) { i += 1 + s[17]; continue; }
                name = &strs[o]; len = strlen(name);
            } else { name = reinterpret_cast<const char*>(s); len = strnlen(name, 8); }
            short secNo = *reinterpret_cast<const short*>(s + 12);
            if (len == wl && !memcmp(name, want, wl) && secNo > 0 && secNo <= nSec)
                return base + sec[secNo - 1].VirtualAddress + *reinterpret_cast<const uint32_t*>(s + 8);
            i += 1 + s[17];
        }
        return 0;
    }
};

// f_<guest hex>: the Switch's addresses (0x80000000 up: Hookshot, Longshot, Triforce, ReLink), or ReKarina's, whose loader
// puts main at 0x7000000000 (its names run 0x7000000000 .. 0x7005a7e840 in 2.0.10)
inline bool GuestName(const char* name, uint64_t* g) {
    if (name[0] != 'f' || name[1] != '_') return false;
    char* end = nullptr;
    uint64_t v = strtoull(name + 2, &end, 16);
    if (!end || *end || end == name + 2) return false;
    if (!(v >= 0x80000000ull && v < 0x100000000ull) && !(v >= 0x7000000000ull && v < 0x7100000000ull)) return false;
    *g = v;
    return true;
}

inline bool FromCoff(Table& t, const char* exe) {
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(t.base + reinterpret_cast<IMAGE_DOS_HEADER*>(t.base)->e_lfanew);
    uint32_t symPtr = nt->FileHeader.PointerToSymbolTable, nSym = nt->FileHeader.NumberOfSymbols;
    if (!symPtr || !nSym) { t.why = "the exe has no COFF symbol table (stripped, or linked without one)"; return false; }
    HANDLE h = CreateFileA(exe, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { t.why = "cannot open the exe"; return false; }
    auto readAt = [&](uint64_t off, void* buf, DWORD len) {
        LARGE_INTEGER li; li.QuadPart = static_cast<LONGLONG>(off); SetFilePointerEx(h, li, nullptr, FILE_BEGIN);
        DWORD got = 0; return ReadFile(h, buf, len, &got, nullptr) && got == len;
    };
    t.coff.resize(static_cast<size_t>(nSym) * 18);
    uint32_t strLen = 0;
    bool ok = readAt(symPtr, t.coff.data(), static_cast<DWORD>(t.coff.size())) && readAt(symPtr + t.coff.size(), &strLen, 4);
    t.strs.assign(strLen + 1, 0);
    ok = ok && readAt(symPtr + t.coff.size(), t.strs.data(), strLen);
    CloseHandle(h);
    if (!ok) { t.why = "reading the symbol table failed"; t.coff.clear(); return false; }
    for (uint32_t i = 0; i < nSym; ) {
        const uint8_t* s = &t.coff[static_cast<size_t>(i) * 18];
        char name[24] = {};
        if (!*reinterpret_cast<const uint32_t*>(s)) {
            uint32_t o = *reinterpret_cast<const uint32_t*>(s + 4);
            if (o < strLen) strncpy(name, &t.strs[o], 23);
        } else memcpy(name, s, 8);
        uint32_t val = *reinterpret_cast<const uint32_t*>(s + 8); uint64_t g;
        short secNo = *reinterpret_cast<const short*>(s + 12);
        if (secNo > 0 && secNo <= t.nSec && GuestName(name, &g)) t.guest.push_back({g, t.base + t.sec[secNo - 1].VirtualAddress + val});
        i += 1 + s[17];
    }
    if (t.guest.empty()) { t.why = "the symbol table has no f_ functions"; return false; }
    t.source = "COFF symbol table";
    return true;
}

// MSVC-style map: "Timestamp is <hex>", "Preferred load address is <hex>", then " ssss:oooooooo  name  <rva+base hex> ..."
inline bool FromMap(Table& t, const char* exe) {
    std::string map = exe;
    size_t dot = map.find_last_of('.'), sl = map.find_last_of('\\');
    map = (dot != std::string::npos && (sl == std::string::npos || dot > sl) ? map.substr(0, dot) : map) + ".map";
    FILE* f = fopen(map.c_str(), "r");
    if (!f) return false;
    const char* mapName = strrchr(map.c_str(), '\\') ? strrchr(map.c_str(), '\\') + 1 : map.c_str();
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(t.base + reinterpret_cast<IMAGE_DOS_HEADER*>(t.base)->e_lfanew);
    uint32_t imgSize = nt->OptionalHeader.SizeOfImage;
    unsigned long stamp = 0; bool haveStamp = false;
    unsigned long long pref = 0;
    char line[1024];
    std::vector<Named> named;
    std::vector<Sym> guest;
    while (fgets(line, sizeof line, f)) {
        if (!haveStamp && sscanf(line, " Timestamp is %lx", &stamp) == 1) { haveStamp = true; continue; }
        if (!pref && sscanf(line, " Preferred load address is %llx", &pref) == 1) continue;
        unsigned s, o; char name[512]; unsigned long long va;
        if (!pref || sscanf(line, " %x:%x %511s %llx", &s, &o, name, &va) != 4 || !s || va < pref || va - pref >= imgSize) continue;
        uint64_t host = t.base + (va - pref);
        uint64_t g;
        if (GuestName(name, &g)) guest.push_back({g, host}); else named.push_back({name, host});
    }
    fclose(f);
    if (haveStamp && stamp != nt->FileHeader.TimeDateStamp) { t.why = std::string(mapName) + " is from another build of the exe (timestamp)"; return false; }
    if (!haveStamp || !stamp) {   // no link timestamp to compare: the map must be written with the exe
        WIN32_FILE_ATTRIBUTE_DATA a, b;
        if (!GetFileAttributesExA(exe, GetFileExInfoStandard, &a) || !GetFileAttributesExA(map.c_str(), GetFileExInfoStandard, &b)) return false;
        auto u = [](FILETIME ft) { return (static_cast<int64_t>(ft.dwHighDateTime) << 32 | ft.dwLowDateTime) / 10000000; };
        int64_t d = u(b.ftLastWriteTime) - u(a.ftLastWriteTime);
        if (d < -5 || d > 3600) { t.why = std::string(mapName) + " is not from this build of the exe (file times)"; return false; }
    }
    if (guest.empty()) { t.why = std::string(mapName) + " has no f_ functions"; return false; }
    std::sort(named.begin(), named.end(), [](const Named& a, const Named& b) { return a.name < b.name; });
    t.named.swap(named); t.guest.swap(guest);
    t.source = mapName;
    return true;
}

// base: the exe mapped as an image (the running exe, or LoadLibraryEx(..., LOAD_LIBRARY_AS_IMAGE_RESOURCE) & ~3)
inline bool Load(Table& t, const char* exe, uint64_t base) {
    t = Table();
    t.base = base;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    t.sec = IMAGE_FIRST_SECTION(nt); t.nSec = nt->FileHeader.NumberOfSections;
    bool ok = FromCoff(t, exe);
    if (!ok) {
        std::string coffWhy = t.why;
        t.guest.clear(); t.coff.clear(); t.strs.clear();
        ok = FromMap(t, exe);
        if (!ok) t.why = coffWhy + (t.why.empty() || t.why == coffWhy ? ", and no matching .map beside it" : "; " + t.why);
    }
    std::sort(t.guest.begin(), t.guest.end(), [](const Sym& a, const Sym& b) { return a.guest < b.guest; });
    return ok;
}

}  // namespace syms
