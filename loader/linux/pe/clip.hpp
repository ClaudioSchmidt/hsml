// HSML core, Linux: the clipboard and the shell, for mods that copy text out and open a link (clip.cpp): USER32's
// OpenClipboard, CloseClipboard, EmptyClipboard, SetClipboardData and GetClipboardData on a store inside this process, and
// SHELL32's ShellExecuteW, which is always refused. Same rules as shims.hpp: each function keeps the Windows contract it is
// documented with; an import that is in no table refuses the DLL by name.
//
// The clipboard is this process's own: nothing is read from or written to the desktop. Text only (CF_TEXT, CF_UNICODETEXT);
// every other format is refused with ERROR_NOT_SUPPORTED.
#pragma once
#include <cstddef>
#include <cstdint>

#include "rt.hpp"

namespace pe {

// The USER32 and SHELL32 rows, searched by the import resolver with the other tables.
RtEntry* clip_table(size_t& n);

// A thread has ended (its Linux thread id): if it held the clipboard open, the clipboard is closed.
void clip_thread_exit(uint32_t tid);

}  // namespace pe
