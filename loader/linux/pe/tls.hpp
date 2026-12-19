// HSML core, Linux: static TLS for the loaded PE images. The per-thread block a DLL's TLS directory describes hangs off
// the fake TEB's ThreadLocalStoragePointer (TEB+0x58) at the image's _tls_index, and its TLS callbacks run.
//
// Every image with a TLS directory or an entry point registers a slot (a DLL with no TLS gets an empty block: the slot is what
// carries its DllMain thread notifications). Load registers a slot (tls_register), runs the DLL_PROCESS_ATTACH callbacks on the loading thread (tls_process_attach),
// activates the slot before HsmlInit runs (tls_activate: a DLL's TLS is live before its entry point on Windows, so a thread started
// inside HsmlInit gets its attach callbacks) and releases it when the load is refused (tls_refuse: kept, inactive, if another thread attached). Every
// thread syncs from teb_ensure(): it gets a block for each registered slot and, for each active slot, its
// DLL_THREAD_ATTACH callbacks, once, at the thread's first entry into DLL code. A thread started by DLL code runs
// tls_thread_detach() as it ends (DLL_THREAD_DETACH callbacks, threads.cpp); other threads and the process end without
// detach callbacks (calling DLL code while the process winds down is riskier than leaking). Dynamic TLS (TlsAlloc) is
// not part of this.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pe {

constexpr unsigned kTlsMaxSlots = 64;           // below the TEB's 128-entry array
constexpr size_t kTlsMaxBlock = 1u << 20;       // template + zero fill
constexpr unsigned kTlsMaxCallbacks = 16;

// Registers an image's TLS. tmpl is copied. Returns the slot (the value for _tls_index) or -1 with err set.
int tls_register(const uint8_t* tmpl, size_t tmplSize, size_t zeroFill, size_t align,
                 const std::vector<uint64_t>& callbacks, uint64_t imageBase, std::string& err);

// Gives the slot the image's entry point (DllMain): it gets DLL_THREAD_ATTACH / DLL_THREAD_DETACH after the TLS callbacks.
void tls_set_entry(int slot, uint64_t entry);

// DisableThreadLibraryCalls: the image at imageBase gets no more DllMain thread notifications (its TLS callbacks still run).
// False when no image is registered at that base.
bool tls_disable_thread_calls(uint64_t imageBase);

// Runs the slot's DLL_PROCESS_ATTACH callbacks on this thread (which gets its block first). The slot stays inactive, so
// no other thread runs DLL code for it yet.
void tls_process_attach(int slot);

// Makes the slot active (DllMain accepted the load): threads get DLL_THREAD_ATTACH from their next sync on. Never called
// when the load is refused.
void tls_activate(int slot);

// Forgets the slot; the threads' blocks for it are freed at their next sync.
void tls_release(int slot);

// The load is refused (HsmlInit returned 0). If a thread other than the loading one attached to the image, the slot is only
// made inactive and every thread's block for it is kept (returns true: the slot stays in use for good); otherwise it is
// released as tls_release does (returns false).
bool tls_refuse(int slot);

// Called by teb_ensure(): true when this thread already matches the registry.
bool tls_thread_current();
// Brings this thread up to date: its blocks into tebTlsArray, DLL_THREAD_ATTACH callbacks.
void tls_sync_thread(uint8_t* tebTlsArray);

// Runs the DLL_THREAD_DETACH (reason 3) callbacks of every active DLL this thread was attached to, on this thread, once.
// Called by the thread-exit sequence of a thread started by DLL code, after the Fls destructors and before the TEB goes.
void tls_thread_detach();

}  // namespace pe
