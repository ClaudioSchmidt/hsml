// HSML core, Linux: the menu pages of Windows mods, see pages.hpp.
#include "pages.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>


#include "imgui.h"
#include "imgui_internal.h"
#include "winabi.hpp"
#include "../../../sdk/hsml_kit.hpp"   // (ProbeHook: the layout probe's hook, see "the layout probe's hook" below)

namespace pe {
namespace {

constexpr uint32_t kMagic = 0x50474353;   // "PGCS"
constexpr size_t kMaxPages = 256;         // a mod has one page; a DLL that registers more than this is refused (each costs a small block)
constexpr size_t kMaxText = 128;          // the longest mod name or ImGui version read from a DLL (bytes, NUL included)

struct AllocCtx {   // what the Windows-callable allocator thunks forward to: the menu's own functions and their user data
    void* (*alloc)(size_t, void*) = nullptr;
    void (*free)(void*, void*) = nullptr;
    void* user = nullptr;
};

struct PageCtx {
    uint32_t magic = kMagic;
    void* dllUser = nullptr;
    const void *draw = nullptr, *dirty = nullptr, *save = nullptr, *overlay = nullptr, *overlayWanted = nullptr, *input = nullptr;
    char name[kMaxText] = {};
    char version[kMaxText] = {};
    AllocCtx alloc;
    HsmlMenuPage page;                         // what the menu got (it keeps its own copy)
};

PageCtx* g_pages[kMaxPages];
std::atomic<size_t> g_npages{0};
std::mutex g_mu;

// ---- the platform functions of ImGuiPlatformIO -----------------------------------------------------------------------
// What the menu had in them while a DLL page runs: the Windows-callable entries below call these. One record per swap
// on this thread's stack (a page inside a page restores in order).
struct Saved {
    const char* (*get)(ImGuiContext*);
    void (*set)(ImGuiContext*, const char*);
    bool (*open)(ImGuiContext*, const char*);
    void (*ime)(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData*);
    Saved* prev;
};
thread_local Saved* t_saved = nullptr;

const char* PfGet(ImGuiContext* c) { Saved* s = t_saved; return s && s->get ? s->get(c) : ""; }
void PfSet(ImGuiContext* c, const char* t) { Saved* s = t_saved; if (s && s->set) s->set(c, t); }
bool PfOpen(ImGuiContext* c, const char* p) { Saved* s = t_saved; return s && s->open ? s->open(c, p) : false; }
void PfIme(ImGuiContext* c, ImGuiViewport* v, ImGuiPlatformImeData* d) { Saved* s = t_saved; if (s && s->ime) s->ime(c, v, d); }

// ---- the allocator of the frame ---------------------------------------------------------------------------------------
void* AllocBr(size_t n, void* u) { AllocCtx* a = static_cast<AllocCtx*>(u); return a && a->alloc ? a->alloc(n, a->user) : nullptr; }
void FreeBr(void* p, void* u) { AllocCtx* a = static_cast<AllocCtx*>(u); if (a && a->free) a->free(p, a->user); }

// the Windows-callable entries, made once for the process (the pool never gives a thunk back)
struct Thunks { void *get, *set, *open, *ime, *alloc, *free; };
Thunks g_th;
bool g_thOk = false;
bool ThunksReady() {
    static std::once_flag once;
    std::call_once(once, [] {
        if (thunk_room() < 6) return;
        g_th.get = make_win_thunk(reinterpret_cast<const void*>(&PfGet));
        g_th.set = make_win_thunk(reinterpret_cast<const void*>(&PfSet));
        g_th.open = make_win_thunk(reinterpret_cast<const void*>(&PfOpen));
        g_th.ime = make_win_thunk(reinterpret_cast<const void*>(&PfIme));
        g_th.alloc = make_win_thunk(reinterpret_cast<const void*>(&AllocBr));
        g_th.free = make_win_thunk(reinterpret_cast<const void*>(&FreeBr));
        g_thOk = g_th.get && g_th.set && g_th.open && g_th.ime && g_th.alloc && g_th.free;
    });
    return g_thOk;
}

// ---- the layout probe's hook ------------------------------------------------------------------------------------------
// The preview's checks (sh build.sh ui-check-mod) set ImGui's io.UserData to a kit ProbeHook whose functions are System V
// ones, and the kit in the DLL calls them with the Windows ABI. For the length of the call into the DLL they are replaced
// by ms_abi forwarders (the compiler keeps rsi, rdi and xmm6-15 and passes the floats the way a Windows caller does). The
// hosts never set io.UserData, so in the game this does nothing.
thread_local const hsk::ProbeHook* t_hook = nullptr;
#define MS __attribute__((ms_abi))
MS void HkItem(void* u, const char* s, int l) { t_hook->item(u, s, l); }
MS void HkRect(void* u, float a, float b, float c, float d, int k, int sh, unsigned col, float c0, float c1, const char* s, int l) { t_hook->rect(u, a, b, c, d, k, sh, col, c0, c1, s, l); }
MS void HkLine(void* u, unsigned id, float a, float b, float c, float d, const char* s, int l) { t_hook->lineText(u, id, a, b, c, d, s, l); }
MS void HkTool(void* u, unsigned id, const char* s, int l) { t_hook->tool(u, id, s, l); }
MS void HkTree(void* u, const char* s, int l) { t_hook->tree(u, s, l); }
#undef MS

// the swap, for the length of one call into the DLL
struct Swap {
    ImGuiPlatformIO* pio = nullptr;
    Saved saved{};
    ImGuiIO* io = nullptr;
    const hsk::ProbeHook* realHook = nullptr;
    hsk::ProbeHook winHook{};
    explicit Swap(ImGuiContext* ctx) {
        // (a swap already stands on this thread, a page called from inside a page's call: its thunks are not the menu's
        // entries and must never be saved as such, so the inner call runs under the outer swap)
        if (!ctx || !g_thOk || t_saved) return;
        pio = &ctx->PlatformIO;
        saved = {pio->Platform_GetClipboardTextFn, pio->Platform_SetClipboardTextFn, pio->Platform_OpenInShellFn,
                 pio->Platform_SetImeDataFn, t_saved};
        t_saved = &saved;
        // a field the menu left empty stays empty: the DLL's ImGui then does what it does without one
        if (saved.get) pio->Platform_GetClipboardTextFn = reinterpret_cast<decltype(saved.get)>(g_th.get);
        if (saved.set) pio->Platform_SetClipboardTextFn = reinterpret_cast<decltype(saved.set)>(g_th.set);
        if (saved.open) pio->Platform_OpenInShellFn = reinterpret_cast<decltype(saved.open)>(g_th.open);
        if (saved.ime) pio->Platform_SetImeDataFn = reinterpret_cast<decltype(saved.ime)>(g_th.ime);
        if (const hsk::ProbeHook* h = static_cast<const hsk::ProbeHook*>(ctx->IO.UserData);
            h && h->magic == hsk::PROBE_MAGIC2 && h->item && h->rect && h->lineText && h->tool && h->tree) {
            io = &ctx->IO;
            realHook = h;
            t_hook = h;
            winHook = *h;
            winHook.item = reinterpret_cast<decltype(winHook.item)>(&HkItem);
            winHook.rect = reinterpret_cast<decltype(winHook.rect)>(&HkRect);
            winHook.lineText = reinterpret_cast<decltype(winHook.lineText)>(&HkLine);
            winHook.tool = reinterpret_cast<decltype(winHook.tool)>(&HkTool);
            winHook.tree = reinterpret_cast<decltype(winHook.tree)>(&HkTree);
            io->UserData = &winHook;
        }
    }
    ~Swap() {
        if (!pio) return;
        if (io) { io->UserData = const_cast<hsk::ProbeHook*>(realHook); t_hook = nullptr; }
        pio->Platform_GetClipboardTextFn = saved.get;
        pio->Platform_SetClipboardTextFn = saved.set;
        pio->Platform_OpenInShellFn = saved.open;
        pio->Platform_SetImeDataFn = saved.ime;
        t_saved = saved.prev;
    }
    Swap(const Swap&) = delete;
    Swap& operator=(const Swap&) = delete;
};

// The frame the DLL gets: the menu's, as far as its `size` goes, with an allocator a Windows caller can use.
bool MakeFrame(PageCtx* c, const HsmlMenuFrame* f, HsmlMenuFrame& out) {
    out = {};
    size_t n = f->size < sizeof out ? f->size : sizeof out;
    if (n < offsetof(HsmlMenuFrame, imguiContext) + sizeof out.imguiContext) return false;
    std::memcpy(&out, f, n);
    out.size = static_cast<uint32_t>(n);
    if (n >= offsetof(HsmlMenuFrame, imguiAllocUser) + sizeof out.imguiAllocUser) {
        c->alloc.alloc = f->imguiAlloc; c->alloc.free = f->imguiFree; c->alloc.user = f->imguiAllocUser;
        out.imguiAlloc = reinterpret_cast<decltype(out.imguiAlloc)>(g_th.alloc);
        out.imguiFree = reinterpret_cast<decltype(out.imguiFree)>(g_th.free);
        out.imguiAllocUser = &c->alloc;
    } else {
        // (a frame that ends before the allocator's user data: the raw System V entries are not handed on, the DLL's ImGui keeps its own)
        out.imguiAlloc = nullptr; out.imguiFree = nullptr; out.imguiAllocUser = nullptr;
    }
    return true;
}

PageCtx* Ctx(void* user) {
    PageCtx* c = static_cast<PageCtx*>(user);
    return c && c->magic == kMagic ? c : nullptr;
}

// ---- the System V entries the menu calls ------------------------------------------------------------------------------
void PgDraw(void* user, const HsmlMenuFrame* f) {
    PageCtx* c = Ctx(user);
    HsmlMenuFrame fr;
    if (!c || !f || !MakeFrame(c, f, fr)) return;
    ImGuiContext* ctx = static_cast<ImGuiContext*>(fr.imguiContext);
    Swap sw(ctx);
    win_callv(c->draw, c->dllUser, &fr);
}
void PgOverlay(void* user, const HsmlMenuFrame* f) {
    PageCtx* c = Ctx(user);
    HsmlMenuFrame fr;
    if (!c || !c->overlay || !f || !MakeFrame(c, f, fr)) return;
    ImGuiContext* ctx = static_cast<ImGuiContext*>(fr.imguiContext);
    Swap sw(ctx);
    win_callv(c->overlay, c->dllUser, &fr);
}
// Save and Dirty are called by the menu inside its frame but without the context (the frame carries it to Draw and Overlay
// only), and a context kept from an earlier Draw can be gone by then (the menu makes a new one when its device is made
// again): nothing here may write into it. So they run unswapped, except inside a Draw or Overlay of this thread, where the
// outer swap stands. A DLL's Save or Dirty must not use the platform functions (clipboard, shell open) of ImGui.
int PgDirty(void* user) {
    PageCtx* c = Ctx(user);
    if (!c || !c->dirty) return 0;
    return static_cast<int>(win_callv(c->dirty, c->dllUser));
}
void PgSave(void* user) {
    PageCtx* c = Ctx(user);
    if (!c || !c->save) return;
    win_callv(c->save, c->dllUser);
}
int PgOverlayWanted(void* user) {
    PageCtx* c = Ctx(user);
    return c && c->overlayWanted ? static_cast<int>(win_callv(c->overlayWanted, c->dllUser)) : 0;
}
int PgInput(void* user, int kind, int a, int b) {
    PageCtx* c = Ctx(user);
    return c && c->input ? static_cast<int>(win_callv(c->input, c->dllUser, kind, a, b)) : 0;
}

// a field of the DLL's page is there only when `size` covers it
bool Covers(size_t size, size_t off, size_t len) { return off <= size && len <= size - off; }
bool CopyText(char* dst, const char* src) {   // a bounded, NUL-terminated copy; false: too long
    size_t n = 0;
    while (n < kMaxText - 1 && src[n]) n++;
    if (src[n]) return false;
    std::memcpy(dst, src, n); dst[n] = 0;
    return true;
}

}  // namespace

int PageRegister(const HsmlApi* core, const char* mod, const HsmlMenuPage* wp) {
    if (!core || !core->MenuRegister || !mod || !wp) return 0;
    uint32_t size = wp->size;   // (the first read: 4 bytes the DLL promised)
    if (size < offsetof(HsmlMenuPage, Overlay) || !wp->Draw) return 0;
    {   // (the count is read under the lock that guards it, as the later checks do)
      std::lock_guard<std::mutex> g(g_mu);
      if (g_npages.load() >= kMaxPages) return 0;
    }
    if (!ThunksReady()) return 0;
    size_t n = size < sizeof(HsmlMenuPage) ? size : sizeof(HsmlMenuPage);
    HsmlMenuPage d = {};
    std::memcpy(&d, wp, n);   // (nothing past `size`)
    PageCtx* c = new PageCtx();
    if (!CopyText(c->name, mod)) { delete c; return 0; }
    c->dllUser = d.user;
    c->draw = reinterpret_cast<const void*>(d.Draw);
    c->dirty = reinterpret_cast<const void*>(d.Dirty);
    c->save = reinterpret_cast<const void*>(d.Save);
    c->overlay = Covers(n, offsetof(HsmlMenuPage, Overlay), sizeof d.Overlay) ? reinterpret_cast<const void*>(d.Overlay) : nullptr;
    c->overlayWanted = Covers(n, offsetof(HsmlMenuPage, OverlayWanted), sizeof d.OverlayWanted) ? reinterpret_cast<const void*>(d.OverlayWanted) : nullptr;
    c->input = Covers(n, offsetof(HsmlMenuPage, Input), sizeof d.Input) ? reinterpret_cast<const void*>(d.Input) : nullptr;
    // the DLL's ImGui version text: copied (the DLL keeps its page, the menu reads this later), too long = not the menu's
    const char* ver = nullptr;
    if (d.imguiVersion) {
        if (CopyText(c->version, d.imguiVersion)) ver = c->version;
        else { std::memcpy(c->version, "?", 2); ver = c->version; }
    }
    HsmlMenuPage& p = c->page;
    p.size = static_cast<uint32_t>(sizeof p);
    p.imguiVersion = ver;
    std::memcpy(p.imguiSizes, d.imguiSizes, sizeof p.imguiSizes);
    p.Draw = &PgDraw;
    p.Dirty = c->dirty ? &PgDirty : nullptr;
    p.Save = c->save ? &PgSave : nullptr;
    p.user = c;
    p.Overlay = c->overlay ? &PgOverlay : nullptr;
    p.OverlayWanted = c->overlayWanted ? &PgOverlayWanted : nullptr;
    p.Input = c->input ? &PgInput : nullptr;
    // (a DLL page older than Overlay: the menu is told so by its size, as for a .so page of that build)
    if (n < offsetof(HsmlMenuPage, Overlay) + sizeof p.Overlay) p.size = static_cast<uint32_t>(offsetof(HsmlMenuPage, Overlay));
    {
        std::lock_guard<std::mutex> g(g_mu);
        g_pages[g_npages.load()] = c;   // (kept for the life of the process: the menu holds its pointer)
        g_npages.store(g_npages.load() + 1);
    }
    int r = core->MenuRegister(c->name, &p);
    if (!r) {   // refused by the menu: it keeps nothing of it, so the block and its slot go (they must not count toward the bound)
        {
            std::lock_guard<std::mutex> g(g_mu);
            size_t cnt = g_npages.load();
            for (size_t i = 0; i < cnt; i++)
                if (g_pages[i] == c) { g_pages[i] = g_pages[cnt - 1]; g_pages[cnt - 1] = nullptr; g_npages.store(cnt - 1); break; }
        }
        delete c;
    }
    return r;
}

void PageOpen(const HsmlApi* core, const char* mod) {
    if (!core || !core->MenuOpenPage || !mod) return;
    char name[kMaxText];
    if (!CopyText(name, mod)) return;
    core->MenuOpenPage(name);
}

}  // namespace pe
