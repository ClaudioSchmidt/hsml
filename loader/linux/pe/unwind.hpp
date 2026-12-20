// Windows x64 exception dispatch for code in loaded DLL images: .pdata/.xdata unwinding (RtlVirtualUnwind), two-phase
// dispatch (RaiseException, RtlUnwindEx) and the context calls, written from Microsoft's x64 exception-handling
// documentation. Language handlers (__gxx_personality_seh0, __C_specific_handler, ...) are the DLL's own code and are
// called with Windows' DISPATCHER_CONTEXT; only the OS side is here. Only frames inside loaded DLL images are walked: the
// first frame outside them (a bridge return into Linux, a shim) ends the walk, and an exception nobody accepted ends
// the process the way the crash guard ends a fault, after one flushed hsml.log line (Behaviour 3 of the spec).
#pragma once
#include <cstdint>

#include "image.hpp"

namespace pe {

// Registers the image of the DLL loaded into `slot` (its .pdata and sections). Never refuses the load: a malformed
// table is remembered with its reason, and a walk that needs it ends as an unhandled exception with that reason.
void unwind_publish(int slot, const Mapped& m, const char* path);
void unwind_withdraw(int slot);

// RtlLookupFunctionEntry for an address in a DLL image: true when pc lies in a registered image (rf is then the
// RUNTIME_FUNCTION or 0, base the image base); false for any other address.
bool unwind_lookup(uint64_t pc, uint64_t* imageBase, uint64_t* rf);

// The raw Win64 entry of RtlCaptureContext, RtlRestoreContext, RaiseException or RtlUnwindEx (used directly as the
// import address: they must see the caller's own frame), nullptr for any other name.
void* unwind_raw(const char* name);
void* setjmp_raw(const char* name);

// Win64-called through make_win_thunk.
uint64_t sh_rtl_virtual_unwind(uint64_t handlerType, uint64_t imageBase, uint64_t controlPc, uint64_t functionEntry,
                               uint64_t context, uint64_t handlerData, uint64_t establisher, uint64_t contextPointers);
uint64_t sh_rtl_pc_to_file_header(uint64_t pc, uint64_t* baseOfImage);

// Gives back the calling thread's SEH dispatch records (made at its first handler call). Part of the thread-exit sequence.
void unwind_thread_exit();

}  // namespace pe
