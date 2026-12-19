// HSML core, Linux: the back end for Windows mods (*.dll), behind os::LoadLib, LibSym, FreeLib and ModuleOf
// (os_linux.hpp). The core never sees it: a path ending in .dll goes here, anything else to dlopen. Compiled into
// libhsml.so from loader/linux/pe/*.cpp.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace pe {

// The os layer's crash guard (os::CrashGuardOn and CrashGuardOff, os_linux.hpp), handed in by LoadLib: while it is on,
// a fatal fault calls report(what, address, module file, offset) in the signal handler.
struct Guard {
    void* (*on)(void (*report)(const char* what, uint64_t at, const char* file, uint64_t off));
    void (*off)(void* guard);
};

// Maps the PE image at path, relocates it, binds its imports, runs its DllMain (process attach) and returns its
// handle, or 0 with why in log (the hsml.log text in "load failed (<log>)") and reason (the player's text in
// "<file> did not load (<reason>)"). On success, how = what the core says about the file: "loaded through the PE
// loader" (with what was allowed but is worth a line, e.g. a section that is both writable and executable). A DLL
// whose import is not supported is refused by name before any of its code runs. A fault inside its DllMain is caught
// with guard, named as <dll>+0x<offset> in log and reason, and refuses the DLL (the process goes on).
void* Load(const char* path, char* log, size_t logCap, char* reason, size_t reasonCap, char* how, size_t howCap, const Guard& guard);

// A handle Load returned (so LibSym and FreeLib send it here, not to dlsym and dlclose).
bool IsHandle(const void* h);
// The core turned the module down (no HsmlInit): its TLS slot is given back, so no thread-attach callback of it runs
// again and the slot can be used again. The image stays mapped.
void Unload(void* h);
// "HsmlInit" gives a System V entry that runs the DLL's HsmlInit (nullptr: it has none); nothing else is looked up.
void* Sym(void* h, const char* name);
// The loaded DLL that holds addr: its path and base (the crash guard names <dll>+0x<offset>). Lock-free and without
// allocation: it runs in a signal handler.
bool ModuleOf(const void* addr, char* path, size_t cap, uint64_t* base);
// The mod folder (canonical) of the loaded DLL that holds the code address `addr`: the one place its files may be written.
// False when the address is in no DLL, or the DLL has been given back or turned down (no root): the caller denies.
bool ModuleRootOf(uint64_t addr, std::string& root);

// The loaded DLL whose file name is `name` (case-insensitive, ".dll" optional): its base, which is its HMODULE. KERNEL32's
// GetModuleHandleA/W.
bool ModuleByName(const char* name, uint64_t& base);
// True when base is the base of a loaded DLL (not given back by a refused load).
bool ModuleLoaded(uint64_t base);
// The address of the named export (not a forwarder, not an ordinal) of the loaded DLL with this base: GetProcAddress.
bool ModuleExport(uint64_t base, const char* name, uint64_t& addr);

}  // namespace pe
