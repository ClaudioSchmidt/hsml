// HSML core, Linux: the Windows functions a DLL mod may import, as SysV functions behind Win64 thunks. The table
// holds what the surveyed DLL mods import (the file calls are files.hpp's) and nothing else: an import that is not in it refuses the
// DLL by name (pe.cpp), before any of its code runs.
#pragma once
#include "image.hpp"

namespace pe {

// Writes text to the core's log (hsml.log) as a "pe:" line; nothing before the core has handed over its API.
void NoteToLog(const char* text);
// One log line as given (no "pe:" prefix).
void LogRaw(const char* text);

// The Win64 entry for an import (cached per function), or nullptr: not in the table (or an import by ordinal, which
// the table has no names for), or no bridge could be made for a known import (then bridgeFail is true, and
// thunk_failure() says why), else false.
void* Resolve(const Import& imp, bool& bridgeFail);

}  // namespace pe
