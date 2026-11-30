// HSML core, Linux: the PE back end (pe.hpp). The mapper, imports and the Win64 bridges come in later; until then every
// .dll is refused, with the same texts as any other load failure, so the core's refusal path is the one that runs.
#include "pe.hpp"
#include <cstdio>

namespace pe {

void* Load(const char*, char* log, size_t logCap, char* reason, size_t reasonCap, char* how, size_t howCap) {
    const char* why = "the PE loader is not built yet";
    snprintf(log, logCap, "%s", why);
    snprintf(reason, reasonCap, "%s", why);
    if (how && howCap) how[0] = 0;
    return nullptr;
}

}  // namespace pe
