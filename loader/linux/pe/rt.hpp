// HSML core, Linux: the C runtime and KERNEL32 pieces that C++ runtimes need while they load (rt.cpp): the extra rows of the
// import table that shims.cpp searches after its own, plus the UTF-16 helpers the wide functions share. Same rules as
// shims.hpp: each function keeps the Windows contract it is documented with; an import that is in no table refuses the DLL.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace pe {

enum Cls { CRT, K32, BCR };
struct RtEntry { const char* name; const void* fn; Cls cls; void* thunk; };
RtEntry* rt_table(size_t& n);

// Runs the Fls callbacks of the calling thread's own non-null values (a callback may set new ones: up to 4 rounds). Part of
// the thread-exit sequence of a thread started by DLL code.
void fls_thread_exit();

// UTF-16 to UTF-8; a lone surrogate (either half) becomes U+FFFD (EF BF BD), deterministically. Never throws beyond bad_alloc.
std::string utf16_to_utf8(const uint16_t* s, size_t n);
// UTF-8 to UTF-16; an invalid sequence becomes one U+FFFD per bad byte (overlongs, surrogates and > U+10FFFF included).
std::u16string utf8_to_utf16(const char* s, size_t n);

// shims.cpp's printf engine on a Win64 va_list: wide=true is the wprintf family (fmt is UTF-8 here, a plain %s / %c are wide).
std::string format_win_ext(const char* fmt, const char* va, bool wide);

}  // namespace pe
