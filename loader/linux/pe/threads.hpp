// HSML core, Linux: threads started by DLL code, and the kernel objects they wait on (threads.cpp): CreateThread and
// _beginthreadex with their fake TEB, static TLS and exit sequence, thread, event, semaphore and process handles in one
// refcounted table, WaitForSingleObject(Ex) / WaitForMultipleObjects(Ex), DuplicateHandle, process affinity.
//
// Same rules as shims.hpp: each function keeps the Windows contract it is documented with; an import that is in no table
// refuses the DLL by name. Not part of this: thread pools, APCs (a wait is never alertable), fibers, SuspendThread and
// thread contexts (refused with ERROR_ACCESS_DENIED, one log line per mod), CREATE_SUSPENDED (refused with ERROR_NOT_SUPPORTED).
#pragma once
#include <cstdint>

#include "rt.hpp"

namespace pe {

// The KERNEL32 and CRT rows of this file, searched by the import resolver with the other tables.
RtEntry* thr_table(size_t& n);

// CloseHandle: true when h is one of this file's handles (a thread, event, semaphore or process, or the thread pseudo
// handle); ok is then CloseHandle's result (the last error is set when it is 0). False: h is not ours, nothing was done.
bool thr_close_handle(void* h, uint32_t& ok);

}  // namespace pe
