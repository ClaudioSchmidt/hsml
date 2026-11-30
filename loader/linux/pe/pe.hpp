// HSML core, Linux: the back end for Windows mods (*.dll), behind os::LoadLib (os_linux.hpp). The core never sees it:
// a path ending in .dll goes here, anything else to dlopen. Compiled into libhsml.so from loader/linux/pe/*.cpp.
#pragma once
#include <cstddef>

namespace pe {

// Maps the PE image at path and returns its handle, or 0 with why in log (the hsml.log text in "load failed (<log>)")
// and reason (the player's text in "<file> did not load (<reason>)"). On success, how = what the core says about the
// file: "loaded through the PE loader". Refuses everything until the mapper is in.
void* Load(const char* path, char* log, size_t logCap, char* reason, size_t reasonCap, char* how, size_t howCap);

}  // namespace pe
