// HSML core, Linux: the C runtime and KERNEL32 pieces that C++ runtimes need while they load (rt.cpp): the extra rows of the
// import table that shims.cpp searches after its own, plus the UTF-16 helpers the wide functions share. Same rules as
// shims.hpp: each function keeps the Windows contract it is documented with; an import that is in no table refuses the DLL.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace pe {

enum Cls { CRT, K32, BCR, USR, SHL };   // USR: USER32, SHL: SHELL32 (clip.cpp)
struct RtEntry { const char* name; const void* fn; Cls cls; void* thunk; };
RtEntry* rt_table(size_t& n);

// Runs the Fls callbacks of the calling thread's own non-null values (a callback may set new ones: up to 4 rounds). Part of
// the thread-exit sequence of a thread started by DLL code.
void fls_thread_exit();

// UTF-16 to UTF-8; a lone surrogate (either half) becomes U+FFFD (EF BF BD), deterministically. Never throws beyond bad_alloc.
std::string utf16_to_utf8(const uint16_t* s, size_t n);
// UTF-8 to UTF-16; an invalid sequence becomes one U+FFFD per bad byte (overlongs, surrogates and > U+10FFFF included).
std::u16string utf8_to_utf16(const char* s, size_t n);

// The blocks GlobalAlloc made and has not freed, for the clipboard (clip.cpp). Every call takes the same lock as GlobalAlloc.
// global_size: the requested size of a live block (false: not one of ours, nothing written). global_new: a block that is
// tracked like GlobalAlloc's (nullptr when out of memory; no last error is set). global_release: untracks and frees a live
// block (false: not one of ours).
bool global_size(const void* p, uint64_t& n);
void* global_new(uint64_t n);
bool global_release(void* p);
// The same with the block's generation, unique to each GlobalAlloc: a handle freed by its owner and a new block at the same
// address have different generations. global_info: size and generation of a live block. global_release_gen: frees the block
// only if it is still the one with that generation (false: gone, or another block now sits at that address).
bool global_info(const void* p, uint64_t& n, uint64_t& gen);
bool global_release_gen(void* p, uint64_t gen);

// shims.cpp's printf engine on a Win64 va_list: wide=true is the wprintf family (fmt is UTF-8 here, a plain %s / %c are wide).
std::string format_win_ext(const char* fmt, const char* va, bool wide);

}  // namespace pe
