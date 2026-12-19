// HSML core, Linux: static TLS for loaded PE images (tls.hpp), ported from the user's own hsml-linux loader.
#include "tls.hpp"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "winabi.hpp"

namespace pe {
namespace {

struct Slot {
    bool used = false;
    bool active = false;
    uint64_t serial = 0;   // unique per registration, so a reused slot is told apart
    std::vector<uint8_t> tmpl;
    size_t zeroFill = 0, align = 16;
    std::vector<uint64_t> callbacks;
    uint64_t imageBase = 0;
    uint64_t entry = 0;   // the DLL's entry point (DllMain), 0 without one: called after the callbacks for thread attach and detach
    bool noThreadCalls = false;   // DisableThreadLibraryCalls: no DllMain thread notifications (the TLS callbacks still run, as on Windows)
    unsigned attachedOthers = 0;   // threads that got DLL_THREAD_ATTACH from a sync (not the loading thread, which gets PROCESS_ATTACH)
};

std::mutex g_mu;
Slot g_slots[kTlsMaxSlots];
uint64_t g_serial = 0;
std::atomic<uint64_t> g_gen{1};   // bumped by every change of the registry; a thread compares its own with it

// Trivially destructible, so it stays readable while thread-exit destructors run: a destructor that reaches a shim after
// t_tls is gone must not rebuild blocks nobody will free.
thread_local bool t_dead = false;

struct ThreadTls {
    uint64_t gen = 0;
    bool syncing = false;
    uint64_t serial[kTlsMaxSlots] = {};   // serial of the slot this thread's block and attach are for
    bool attached[kTlsMaxSlots] = {};
    void* block[kTlsMaxSlots] = {};
    ~ThreadTls() {
        t_dead = true;
        // (t_teb is still mapped here: its own destructor runs after this one. The array must not keep dangling pointers.)
        uint8_t* teb = teb_current();
        for (unsigned i = 0; i < kTlsMaxSlots; i++) {
            free(block[i]);
            block[i] = nullptr;
            if (teb) memset(teb + kTebTlsArray + 8 * i, 0, 8);
        }
    }
};
thread_local ThreadTls t_tls;

// A block: the template, then the zero fill, rounded up to its alignment (nullptr: no memory).
void* make_block(const Slot& s) {
    size_t n = s.tmpl.size() + s.zeroFill;
    size_t a = s.align < 16 ? 16 : s.align;
    size_t sz = (n + a - 1) / a * a;
    if (sz == 0) sz = a;
    void* b = aligned_alloc(a, sz);
    if (!b) return nullptr;
    memset(b, 0, sz);
    if (!s.tmpl.empty()) memcpy(b, s.tmpl.data(), s.tmpl.size());
    return b;
}

}  // namespace

int tls_register(const uint8_t* tmpl, size_t tmplSize, size_t zeroFill, size_t align,
                 const std::vector<uint64_t>& callbacks, uint64_t imageBase, std::string& err) {
    if (tmplSize > kTlsMaxBlock || zeroFill > kTlsMaxBlock - tmplSize) { err = "thread-local data is too large"; return -1; }
    if (callbacks.size() > kTlsMaxCallbacks) { err = "too many TLS callbacks"; return -1; }
    if (align == 0 || (align & (align - 1)) || align > 8192) { err = "bad TLS alignment"; return -1; }
    std::lock_guard<std::mutex> g(g_mu);
    for (unsigned i = 0; i < kTlsMaxSlots; i++) {
        Slot& s = g_slots[i];
        if (s.used) continue;
        s = Slot{};
        s.used = true;
        s.serial = ++g_serial;
        s.tmpl.assign(tmpl, tmpl + tmplSize);
        s.zeroFill = zeroFill;
        s.align = align;
        s.callbacks = callbacks;
        s.imageBase = imageBase;
        g_gen.fetch_add(1);
        return static_cast<int>(i);
    }
    err = "no free TLS slot";
    return -1;
}

void tls_set_entry(int slot, uint64_t entry) {
    if (slot < 0 || slot >= static_cast<int>(kTlsMaxSlots)) return;
    std::lock_guard<std::mutex> g(g_mu);
    if (g_slots[slot].used) g_slots[slot].entry = entry;
}

bool tls_disable_thread_calls(uint64_t imageBase) {
    std::lock_guard<std::mutex> g(g_mu);
    for (unsigned i = 0; i < kTlsMaxSlots; i++)
        if (g_slots[i].used && g_slots[i].imageBase == imageBase) { g_slots[i].noThreadCalls = true; return true; }
    return false;
}

void tls_process_attach(int slot) {
    if (slot < 0 || slot >= static_cast<int>(kTlsMaxSlots)) return;
    teb_ensure();   // this thread's block for the slot (DllMain and the callbacks read it)
    std::vector<uint64_t> cbs;
    uint64_t base = 0;
    {
        std::lock_guard<std::mutex> g(g_mu);
        Slot& s = g_slots[slot];
        if (!s.used) return;
        cbs = s.callbacks;
        base = s.imageBase;
        // this thread gets PROCESS_ATTACH, never THREAD_ATTACH as well
        t_tls.serial[slot] = s.serial;
        t_tls.attached[slot] = true;
    }
    for (uint64_t cb : cbs) win_callv(reinterpret_cast<const void*>(cb), base, 1ull, 0ull);
}

void tls_activate(int slot) {
    if (slot < 0 || slot >= static_cast<int>(kTlsMaxSlots)) return;
    std::lock_guard<std::mutex> g(g_mu);
    if (g_slots[slot].used) g_slots[slot].active = true;
    g_gen.fetch_add(1);
}

void tls_release(int slot) {
    if (slot < 0 || slot >= static_cast<int>(kTlsMaxSlots)) return;
    std::lock_guard<std::mutex> g(g_mu);
    g_slots[slot] = Slot{};
    g_gen.fetch_add(1);
}

bool tls_refuse(int slot) {
    if (slot < 0 || slot >= static_cast<int>(kTlsMaxSlots)) return false;
    std::lock_guard<std::mutex> g(g_mu);
    Slot& s = g_slots[slot];
    if (s.used && s.attachedOthers > 0) {
        // Another thread (one HsmlInit started) runs with this image's blocks and may touch its thread_local data at any time:
        // freeing them would be a use-after-free. The slot stays used (so the registry keeps those blocks and never reuses the
        // slot), but inactive: no more attach or detach callbacks. The image stays mapped for the process's life anyway.
        s.active = false;
        g_gen.fetch_add(1);
        return true;
    }
    g_slots[slot] = Slot{};
    g_gen.fetch_add(1);
    return false;
}

bool tls_thread_current() { return t_dead || t_tls.syncing || t_tls.gen == g_gen.load(std::memory_order_acquire); }

void tls_sync_thread(uint8_t* arr) {
    if (t_dead || t_tls.syncing) return;   // (defense in depth: tls_thread_current() already says "current" while syncing, so teb_ensure never gets here)
    t_tls.syncing = true;   // (the callbacks below enter win_call, which comes back here through teb_ensure)
    for (;;) {
        uint64_t gen = g_gen.load(std::memory_order_acquire);
        struct Call { uint64_t cb, base; bool main; };
        std::vector<Call> calls;
        {
            std::lock_guard<std::mutex> g(g_mu);
            for (unsigned i = 0; i < kTlsMaxSlots; i++) {
                Slot& s = g_slots[i];
                if (!s.used || t_tls.serial[i] != s.serial) {   // released, or a new registration in this slot
                    free(t_tls.block[i]);
                    t_tls.block[i] = nullptr;
                    t_tls.attached[i] = false;
                    t_tls.serial[i] = s.used ? s.serial : 0;
                }
                if (s.used && !t_tls.block[i]) t_tls.block[i] = make_block(s);   // (nullptr: no memory; the entry stays 0)
                uint64_t p = reinterpret_cast<uint64_t>(t_tls.block[i]);
                memcpy(arr + 8 * i, &p, 8);
                if (s.used && s.active && !t_tls.attached[i] && t_tls.block[i]) {
                    t_tls.attached[i] = true;
                    s.attachedOthers++;
                    for (uint64_t cb : s.callbacks) calls.push_back({cb, s.imageBase, false});
                    if (s.entry && !s.noThreadCalls) calls.push_back({s.entry, s.imageBase, true});   // DllMain(DLL_THREAD_ATTACH) after the TLS callbacks, as Windows does
                }
            }
        }
        t_tls.gen = gen;
        // outside the lock: a callback may load nothing here, but it may enter other shims
        for (auto& c : calls) win_callv(reinterpret_cast<const void*>(c.cb), c.base, 2ull, 0ull);
        if (g_gen.load(std::memory_order_acquire) == gen) break;
    }
    t_tls.syncing = false;
}

void tls_thread_detach() {
    if (t_dead || t_tls.syncing) return;
    struct Call { uint64_t cb, base; bool main; };
    std::vector<Call> calls;
    {
        std::lock_guard<std::mutex> g(g_mu);
        for (unsigned i = 0; i < kTlsMaxSlots; i++) {
            Slot& s = g_slots[i];
            // only a DLL this thread was attached to (it got its DLL_THREAD_ATTACH or DLL_PROCESS_ATTACH) is detached from it
            if (!s.used || !s.active || t_tls.serial[i] != s.serial || !t_tls.attached[i] || !t_tls.block[i]) continue;
            t_tls.attached[i] = false;
            for (uint64_t cb : s.callbacks) calls.push_back({cb, s.imageBase, false});
            if (s.entry && !s.noThreadCalls) calls.push_back({s.entry, s.imageBase, true});   // DllMain(DLL_THREAD_DETACH) after the TLS callbacks
        }
    }
    for (auto& c : calls) win_callv(reinterpret_cast<const void*>(c.cb), c.base, 3ull, 0ull);
}

}  // namespace pe
