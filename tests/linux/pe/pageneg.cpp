// sh build.sh linux test-pe: a mod DLL that registers pages the bridge must refuse or trim (no ImGui: the pages are built by
// hand, as a hostile or broken DLL could). Every result is logged "[pgneg] <case> = <result>"; the stand-in menu (pageui.cpp)
// logs "HsmlUiRegister called for ..." for each page that does reach it, so a refused page leaves no such line.
#include <cstddef>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <windows.h>
#include "../../../hsml.h"

static const HsmlApi* g_api;
static void Say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void Say(const char* fmt, ...) {
    char t[400];
    va_list ap; va_start(ap, fmt); vsnprintf(t, sizeof t, fmt, ap); va_end(ap);
    g_api->Log("pgneg", t);
}
static void D(void*, const HsmlMenuFrame*) {}

static HsmlMenuPage Good() {
    HsmlMenuPage p; std::memset(&p, 0, sizeof p);
    p.size = sizeof p; p.imguiVersion = "1.91.9"; p.Draw = D;
    return p;
}

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char*) {
    g_api = api;
    int total = 0;   // (the table is one for the whole process: every accepted page counts)
    auto Reg = [&](const char* n, const HsmlMenuPage* p) { int r = api->MenuRegister(n, p); total += r != 0; return r; };
    // the menu declines these: each must give its table slot back, or 256 of them would shut every later page out
    { int accepted = 0; for (int i = 0; i < 300; i++) { HsmlMenuPage p = Good(); accepted += api->MenuRegister("pgneg-refuse", &p) != 0; }
      Say("300 menu-refused registrations: accepted = %d", accepted);
      HsmlMenuPage p = Good(); Say("a good page after them = %d", Reg("pgneg-afterrefuse", &p)); }
    Say("null page = %d", Reg("pgneg-null", nullptr));
    { HsmlMenuPage p = Good(); p.Draw = nullptr; Say("null Draw = %d", Reg("pgneg-nodraw", &p)); }
    { HsmlMenuPage p = Good(); p.size = offsetof(HsmlMenuPage, Overlay) - 4; Say("size below the old layout = %d", Reg("pgneg-small", &p)); }
    { HsmlMenuPage p = Good(); p.size = 0; Say("size 0 = %d", Reg("pgneg-zero", &p)); }
    { char name[300]; std::memset(name, 'n', sizeof name - 1); name[sizeof name - 1] = 0;
      HsmlMenuPage p = Good(); Say("mod name of 299 characters = %d", Reg(name, &p)); }
    { char ver[300]; std::memset(ver, '9', sizeof ver - 1); ver[sizeof ver - 1] = 0;
      HsmlMenuPage p = Good(); p.imguiVersion = ver; Say("ImGui version text of 299 characters = %d", Reg("pgneg-longver", &p)); }
    { HsmlMenuPage p = Good(); p.imguiVersion = nullptr; Say("null ImGui version = %d", Reg("pgneg-nover", &p)); }
    // an older page: `size` ends where Overlay starts, and the memory after it is not readable at all
    {
        SYSTEM_INFO si; GetSystemInfo(&si);
        size_t pg = si.dwPageSize;
        char* m = static_cast<char*>(VirtualAlloc(nullptr, 2 * pg, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        DWORD old;
        if (!m || !VirtualProtect(m + pg, pg, PAGE_NOACCESS, &old)) { Say("old page: no guard page (setup failed)"); }
        else {
            size_t n = offsetof(HsmlMenuPage, Overlay);
            HsmlMenuPage* p = reinterpret_cast<HsmlMenuPage*>(m + pg - n);
            HsmlMenuPage g = Good();
            std::memcpy(p, &g, n);
            p->size = static_cast<uint32_t>(n);
            Say("old page at the end of readable memory = %d", Reg("pgneg-old", p));
        }
    }
    // the table: one page per registration, the bridge stops at a bound
    { HsmlMenuPage p = Good(); for (int i = 0; i < 300; i++) Reg("pgneg-many", &p); Say("300 more registrations, accepted pages in all = %d", total); }
    return 1;
}
