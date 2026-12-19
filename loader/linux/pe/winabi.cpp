// HSML core, Linux: the Win64 bridges (winabi.hpp), ported from the user's own hsml-linux loader.
#include "winabi.hpp"

#include <asm/prctl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "tls.hpp"


extern "C" {
__attribute__((visibility("hidden"))) void hsml_win_entry();
__attribute__((visibility("hidden"))) void hsml_win_entry_f();
__attribute__((visibility("hidden"))) uint64_t hsml_win_call_raw(const void* fn, const uint64_t* args,
                                                                 size_t n);
__attribute__((visibility("hidden"))) void hsml_sysv_entry();
__attribute__((visibility("hidden"))) void hsml_teb_prep(uint32_t id);
}

// hsml_win_entry: reached by `jmp` from a thunk with the SysV target in r11, as
// if the Windows caller had called the thunk. Windows stack at entry: [rsp] return
// address (which is also stored in the TEB at kTebCaller: the code address of the DLL that called, see take_caller()), [rsp+8..0x27] shadow space, [rsp+0x28] fifth argument (rbp+0x30 below).
// hsml_win_call_raw(fn, args, n): SysV callable, calls a Windows function.
__asm__(R"(
.text
.intel_syntax noprefix
.globl hsml_win_entry
.hidden hsml_win_entry
.type hsml_win_entry,@function
hsml_win_entry:
  push rbp
  mov rbp, rsp
  mov rax, [rbp+8]
  mov gs:[0x1700], rax
  push rsi
  push rdi
  sub rsp, 0xa0
  movups [rsp+0x00], xmm6
  movups [rsp+0x10], xmm7
  movups [rsp+0x20], xmm8
  movups [rsp+0x30], xmm9
  movups [rsp+0x40], xmm10
  movups [rsp+0x50], xmm11
  movups [rsp+0x60], xmm12
  movups [rsp+0x70], xmm13
  movups [rsp+0x80], xmm14
  movups [rsp+0x90], xmm15
  and rsp, -16
  push qword ptr [rbp+0x48]
  push qword ptr [rbp+0x40]
  mov rdi, rcx
  mov rsi, rdx
  mov rdx, r8
  mov rcx, r9
  mov r8, [rbp+0x30]
  mov r9, [rbp+0x38]
  cld
  xor eax, eax
  call r11
  lea rsp, [rbp-0xb0]
  movups xmm6, [rsp+0x00]
  movups xmm7, [rsp+0x10]
  movups xmm8, [rsp+0x20]
  movups xmm9, [rsp+0x30]
  movups xmm10, [rsp+0x40]
  movups xmm11, [rsp+0x50]
  movups xmm12, [rsp+0x60]
  movups xmm13, [rsp+0x70]
  movups xmm14, [rsp+0x80]
  movups xmm15, [rsp+0x90]
  add rsp, 0xa0
  pop rdi
  pop rsi
  pop rbp
  ret
.size hsml_win_entry, .-hsml_win_entry

# hsml_win_entry_f: the same for a function whose arguments are all floating point (xmm0-3 on both ABIs, the same
# registers in the same positions): no integer argument is moved and none is read from the stack, xmm0-3 reach the
# SysV function as they came in, and its xmm0 result goes back as it is. rsi, rdi and xmm6-15 (callee-saved on
# Windows only) are saved and restored as in hsml_win_entry, and the caller's address goes to the TEB the same way.
.globl hsml_win_entry_f
.hidden hsml_win_entry_f
.type hsml_win_entry_f,@function
hsml_win_entry_f:
  push rbp
  mov rbp, rsp
  mov rax, [rbp+8]
  mov gs:[0x1700], rax
  push rsi
  push rdi
  sub rsp, 0xa0
  movups [rsp+0x00], xmm6
  movups [rsp+0x10], xmm7
  movups [rsp+0x20], xmm8
  movups [rsp+0x30], xmm9
  movups [rsp+0x40], xmm10
  movups [rsp+0x50], xmm11
  movups [rsp+0x60], xmm12
  movups [rsp+0x70], xmm13
  movups [rsp+0x80], xmm14
  movups [rsp+0x90], xmm15
  and rsp, -16
  cld
  mov eax, 4
  call r11
  lea rsp, [rbp-0xb0]
  movups xmm6, [rsp+0x00]
  movups xmm7, [rsp+0x10]
  movups xmm8, [rsp+0x20]
  movups xmm9, [rsp+0x30]
  movups xmm10, [rsp+0x40]
  movups xmm11, [rsp+0x50]
  movups xmm12, [rsp+0x60]
  movups xmm13, [rsp+0x70]
  movups xmm14, [rsp+0x80]
  movups xmm15, [rsp+0x90]
  add rsp, 0xa0
  pop rdi
  pop rsi
  pop rbp
  ret
.size hsml_win_entry_f, .-hsml_win_entry_f

# hsml_sysv_entry: reached by `jmp` from a stub, as if the System V caller had
# called the stub; r11 = Windows function, r10d = hook id. The detour sees up to
# twelve integer or pointer arguments: rdi, rsi, rdx, rcx go to rcx, rdx, r8, r9, the System V
# r8 and r9 to the Windows stack slots 5 and 6 ([rsp+0x20], [rsp+0x28]), and the
# System V caller's stack arguments (7th on) are copied to [rsp+0x30...] (six
# slots; the unused ones lie in the caller's live frame, so copying them is
# harmless, unless the hooked function is called from within 48 bytes of the top of
# a stack, which no host thread does). The trampoline the detour calls back through
# (hsml_win_entry) passes on 8. Floating-point arguments are not translated. The return value in rax
# is unchanged. Prepares the calling thread (fake TEB, last-hook word) first.
.globl hsml_sysv_entry
.hidden hsml_sysv_entry
.type hsml_sysv_entry,@function
hsml_sysv_entry:
  push rbp
  mov rbp, rsp
  push rdi
  push rsi
  push rdx
  push rcx
  push r8
  push r9
  push r11
  push r10
  mov edi, r10d
  call hsml_teb_prep
  pop r10
  pop r11
  pop r9
  pop r8
  pop rcx
  pop rdx
  pop rsi
  pop rdi
  sub rsp, 96
  mov rax, [rbp+16]
  mov [rsp+0x30], rax
  mov rax, [rbp+24]
  mov [rsp+0x38], rax
  mov rax, [rbp+32]
  mov [rsp+0x40], rax
  mov rax, [rbp+40]
  mov [rsp+0x48], rax
  mov rax, [rbp+48]
  mov [rsp+0x50], rax
  mov rax, [rbp+56]
  mov [rsp+0x58], rax
  mov [rsp+0x20], r8
  mov [rsp+0x28], r9
  mov r9, rcx
  mov r8, rdx
  mov rdx, rsi
  mov rcx, rdi
  call r11
  mov rsp, rbp
  pop rbp
  ret
.size hsml_sysv_entry, .-hsml_sysv_entry

.globl hsml_win_call_raw
.hidden hsml_win_call_raw
.type hsml_win_call_raw,@function
hsml_win_call_raw:
  push rbp
  mov rbp, rsp
  push rbx
  push r12
  mov r10, rdi
  mov r11, rsi
  mov rbx, rdx
  xor eax, eax
  cmp rbx, 4
  jbe 1f
  lea rax, [rbx-4]
1:
  lea r12, [rax*8+32+15]
  and r12, -16
  sub rsp, r12
  mov rcx, 4
2:
  cmp rcx, rbx
  jae 3f
  mov rax, [r11+rcx*8]
  mov [rsp+rcx*8], rax
  inc rcx
  jmp 2b
3:
  mov rcx, [r11]
  mov rdx, [r11+8]
  mov r8, [r11+16]
  mov r9, [r11+24]
  call r10
  lea rsp, [rbp-16]
  pop r12
  pop rbx
  pop rbp
  ret
.size hsml_win_call_raw, .-hsml_win_call_raw
.att_syntax prefix
)");

namespace pe {
namespace {

thread_local uint8_t* t_teb = nullptr;
constexpr size_t kTebSize = 0x2000;

}  // namespace

uint8_t* teb_current() { return t_teb; }

uint64_t fake_main_image() {
    static const uint64_t base = [] {
        void* m = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m == MAP_FAILED) return static_cast<uint64_t>(0);
        uint8_t* p = static_cast<uint8_t*>(m);
        auto w16 = [&](size_t o, uint16_t v) { memcpy(p + o, &v, 2); };
        auto w32 = [&](size_t o, uint32_t v) { memcpy(p + o, &v, 4); };
        auto w64 = [&](size_t o, uint64_t v) { memcpy(p + o, &v, 8); };
        p[0] = 'M'; p[1] = 'Z';
        w32(0x3c, 0x80);                 // e_lfanew
        memcpy(p + 0x80, "PE\0\0", 4);
        w16(0x84, 0x8664);               // Machine AMD64
        w16(0x86, 0);                    // no sections
        w32(0x88, 0);                    // TimeDateStamp 0
        w16(0x94, 0x70);                 // SizeOfOptionalHeader (PE32+, no directories)
        w16(0x96, 0x22);                 // executable, large address aware
        w16(0x98, 0x20b);                // PE32+
        w64(0x98 + 24, reinterpret_cast<uint64_t>(m));   // ImageBase
        w32(0x98 + 32, 0x1000);          // SectionAlignment
        w32(0x98 + 36, 0x200);           // FileAlignment
        w32(0x98 + 56, 0x1000);          // SizeOfImage: this page
        w32(0x98 + 60, 0x1000);          // SizeOfHeaders
        w32(0x98 + 108, 0);              // NumberOfRvaAndSizes
        mprotect(m, 4096, PROT_READ);
        return reinterpret_cast<uint64_t>(m);
    }();
    return base;
}

bool teb_ensure() {
    if (t_teb) {
        if (!tls_thread_current()) tls_sync_thread(t_teb + kTebTlsArray);   // a DLL was registered or released since
        return true;
    }
    // Not a GET_GS == 0 check: a new thread inherits its creator's gs base, so it would share that TEB.
    // t_teb (per thread) is the only record of "this thread set up its own".
    void* m = mmap(nullptr, kTebSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) return false;
    uint8_t* t = static_cast<uint8_t*>(m);
    auto put = [&](size_t off, uint64_t v) { memcpy(t + off, &v, 8); };
    uint64_t lo = 0, hi = 0;
    pthread_attr_t at;
    if (pthread_getattr_np(pthread_self(), &at) == 0) {
        void* addr = nullptr;
        size_t sz = 0;
        pthread_attr_getstack(&at, &addr, &sz);
        lo = reinterpret_cast<uint64_t>(addr);
        hi = lo + sz;
        pthread_attr_destroy(&at);
    }
    put(kTebStackBase, hi);
    put(kTebStackLimit, lo);
    put(kTebSelf, reinterpret_cast<uint64_t>(t));
    put(kTebPid, static_cast<uint64_t>(getpid()));
    put(kTebTid, static_cast<uint64_t>(syscall(SYS_gettid)));
    put(kTebTlsPtr, reinterpret_cast<uint64_t>(t + kTebTlsArray));   // the static TLS blocks by _tls_index (tls.cpp)
    put(kTebPeb, reinterpret_cast<uint64_t>(t + 0x1c00));      // zeroed stand-in PEB ...
    put(0x1c10, fake_main_image());                            // ... whose ImageBaseAddress (+0x10) is the fake header
    if (syscall(SYS_arch_prctl, ARCH_SET_GS, reinterpret_cast<unsigned long>(t)) != 0) {
        munmap(m, kTebSize);
        return false;
    }
    t_teb = t;
    static thread_local struct Free {
        ~Free() { if (t_teb) { munmap(t_teb, kTebSize); t_teb = nullptr; } }
    } freeAtExit;
    (void)freeAtExit;
    tls_sync_thread(t + kTebTlsArray);   // this thread's blocks, and DLL_THREAD_ATTACH for the active DLLs
    return true;
}

uint64_t take_caller() {
    // (t_teb is this thread's own TEB, the one gs points at once teb_ensure ran; a thread without one has no caller to name)
    if (!t_teb) return 0;
    uint64_t c;
    __asm__ volatile("movq %%gs:0x1700, %0\n\tmovq $0, %%gs:0x1700" : "=r"(c) : : "memory");
    return c;
}

void set_last_error(uint32_t e) {
    teb_ensure();
    if (t_teb) memcpy(t_teb + kTebLastError, &e, 4);
}
uint32_t get_last_error() {
    uint32_t e = 0;
    teb_ensure();
    if (t_teb) memcpy(&e, t_teb + kTebLastError, 4);
    return e;
}

uint64_t win_call(const void* fn, const uint64_t* args, size_t n) {
    uint64_t v[16] = {0};
    if (n > 16) n = 16;
    for (size_t i = 0; i < n; i++) v[i] = args[i];
    if (!teb_ensure()) return 0;
    return hsml_win_call_raw(fn, v, n);
}

namespace {

// Thunks live in a memfd mapped twice (writable and executable views), so a new thunk never makes executable pages
// writable under running threads. Stub layout (30 of 32 bytes): mov r10d, id; movabs r11, target; jmp [rip+0]; <entry>.
struct Pool {
    uint8_t* rw = nullptr;
    uint8_t* rx = nullptr;
    size_t used = 0;
    static constexpr size_t kSize = 256 * 1024;
    static constexpr size_t kThunk = 32;
};

thread_local char t_failure[160];   // why the last make_thunk of this thread returned nullptr
void* thunk_fail(const char* what, int err) {
    if (err) snprintf(t_failure, sizeof t_failure, "call bridges unavailable (could not %s: %s)", what, strerror(err));
    else snprintf(t_failure, sizeof t_failure, "out of call bridges (the thunk pool is full)");
    return nullptr;
}

bool map_pool(Pool& pool) {
    if (!pool.rw) {
        int fd = memfd_create("hsml-thunks", MFD_CLOEXEC);
        if (fd < 0) { thunk_fail("map the thunk pool", errno); return false; }
        if (ftruncate(fd, Pool::kSize) != 0) {
            int e = errno;
            close(fd);
            thunk_fail("map the thunk pool", e);
            return false;
        }
        void* a = mmap(nullptr, Pool::kSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        void* b = mmap(nullptr, Pool::kSize, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
        int e = errno;
        close(fd);
        if (a == MAP_FAILED || b == MAP_FAILED) {
            if (a != MAP_FAILED) munmap(a, Pool::kSize);
            if (b != MAP_FAILED) munmap(b, Pool::kSize);
            thunk_fail("map the thunk pool", e);
            return false;
        }
        pool.rw = static_cast<uint8_t*>(a);
        pool.rx = static_cast<uint8_t*>(b);
    }
    return true;
}

std::mutex g_poolMu;
Pool g_pool;

void* make_thunk(const void* target, const void* entryFn) {
    std::lock_guard<std::mutex> g(g_poolMu);
    Pool& pool = g_pool;
    if (!pool.rw && !map_pool(pool)) return nullptr;
    if (pool.used + Pool::kThunk > Pool::kSize) return thunk_fail(nullptr, 0);
    uint8_t* p = pool.rw + pool.used;
    uint64_t t = reinterpret_cast<uint64_t>(target), entry = reinterpret_cast<uint64_t>(entryFn);
    uint32_t id = 0;
    p[0] = 0x41; p[1] = 0xba;               // mov r10d, imm32
    memcpy(p + 2, &id, 4);
    p[6] = 0x49; p[7] = 0xbb;               // movabs r11, target
    memcpy(p + 8, &t, 8);
    p[16] = 0xff; p[17] = 0x25;             // jmp [rip+0]
    memset(p + 18, 0, 4);
    memcpy(p + 22, &entry, 8);
    void* r = pool.rx + pool.used;
    pool.used += Pool::kThunk;
    return r;
}

}  // namespace

size_t thunk_room() {
    std::lock_guard<std::mutex> g(g_poolMu);
    if (!g_pool.rw && !map_pool(g_pool)) return 0;
    size_t room = (Pool::kSize - g_pool.used) / Pool::kThunk;
    if (room < 2) thunk_fail(nullptr, 0);   // (a caller that needs two thunks and is told so reports the pool as full, not "unavailable")
    return room;
}
const char* thunk_failure() { return t_failure[0] ? t_failure : "call bridges unavailable"; }
void* make_win_thunk(const void* fn) { return make_thunk(fn, reinterpret_cast<const void*>(&hsml_win_entry)); }
void* make_win_thunk_float(const void* fn) { return make_thunk(fn, reinterpret_cast<const void*>(&hsml_win_entry_f)); }
void* make_sysv_thunk(const void* winFn) { return make_thunk(winFn, reinterpret_cast<const void*>(&hsml_sysv_entry)); }

}  // namespace pe

extern "C" void hsml_teb_prep(uint32_t) { pe::teb_ensure(); }
