// sh build.sh test-log (T15): the SDK's HsLog writes plain text as written and makes only a conversion's single l
// 64-bit (%lx as on the Switch). Built with -Wformat: no format warning. Argument: a folder for the log file.
#ifdef _WIN32
#include <windows.h>
#define SEP "\\"
#else   // (Linux: build.sh linux test-log)
#define MAX_PATH 4096
#define SEP "/"
#endif
#include <cstdio>
#include <cstring>
#include "../sdk/hsml_mod.hpp"

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : ".";
    HsmlApi api{};
    api.version = HSML_VERSION; api.size = sizeof api; api.memBase = HS_MEM; api.mainBase = HS_MAIN; api.gameDir = dir;
    if (!HsmlModStart(&api, "test-log", "test-log.log")) { printf("FAIL HsmlModStart\n"); return 1; }
    u64 v = 0x1234567890abull;
    HsLog("could not write old build %lx", v);
    HsLog("shield held, world field %lu old%%ld %-8lx|%5ld|%llx", v, v, static_cast<s64>(-5), v);
    HsLog("%lxl %ld%%", v, static_cast<s64>(-7));
    HsLog("50%% done, %s", "all");
    const char* want[] = {
        "could not write old build 1234567890ab",
        "shield held, world field 20015998341291 old%ld 1234567890ab|   -5|1234567890ab",
        "1234567890abl -7%",
        "50% done, all",
    };
    char path[MAX_PATH]; snprintf(path, sizeof path, "%s" SEP "test-log.log", dir);
    FILE* f = fopen(path, "r");
    char line[512]; int i = 0, bad = 0;
    while (f && fgets(line, sizeof line, f) && i < 4) {
        line[strcspn(line, "\r\n")] = 0;
        const char* text = strlen(line) > 13 ? line + 13 : "";   // after "hh:mm:ss.mmm "
        bool ok = !strcmp(text, want[i]);
        printf("%s \"%s\"%s%s%s\n", ok ? "ok  " : "FAIL", text, ok ? "" : " (want \"", ok ? "" : want[i], ok ? "" : "\")");
        bad += !ok; i++;
    }
    if (f) fclose(f);
    bad += i != 4;
    printf("test-log: %s\n", bad ? "FAILED" : "ok");
    return bad ? 1 : 0;
}
