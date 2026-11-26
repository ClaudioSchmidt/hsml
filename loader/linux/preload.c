// HSML stage 0 on Linux: <game>/hsml/libhsml_preload.so, what the proxy DLL (mfplat.dll) is on Windows: small and
// stable, it only finds the port and starts the core, <game>/hsml/libhsml.so (loader/core.cpp), which does the rest.
// Loaded with LD_PRELOAD (hsml/hsml-start.sh, or the launcher line in README.md) into the port and into every process
// started with that LD_PRELOAD. Its constructor runs before the exe's own static constructors and before main, so the
// mods start before any game code, as on Windows at the exe's entry point.
//
// It starts the core only in a port: an exe whose .symtab has f_ guest functions (read from /proc/self/exe; a shell, a
// launcher script's interpreter or another program gets nothing from HSML and keeps LD_PRELOAD for its children), and
// not for the port's own helper runs (`--crash-watch` / `--crash-show`: Hookshot's crash helper, the same exe;
// `--prepare-shaders` / `--compile-shaders`: a build's last step, no game). In a port it takes its own path out of
// LD_PRELOAD before the core starts, so the processes the game starts (its crash helper, xdg-open) get no HSML. The
// port's Restart re-executes itself with the environment it started with (/proc/self/environ), so a restarted game
// gets HSML again.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <elf.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

// 1 = /proc/self/exe's .symtab has an STT_FUNC f_<hex> (stops at the first)
static int HasGuestFunctions(void) {
    int fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) || st.st_size < (off_t)sizeof(Elf64_Ehdr)) { close(fd); return 0; }
    size_t size = (size_t)st.st_size;
    const unsigned char* f = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (f == MAP_FAILED) return 0;
    int found = 0;
    const Elf64_Ehdr* eh = (const Elf64_Ehdr*)f;
    if (!memcmp(eh->e_ident, ELFMAG, SELFMAG) && eh->e_ident[EI_CLASS] == ELFCLASS64 && eh->e_shoff &&
        eh->e_shoff + (uint64_t)eh->e_shnum * sizeof(Elf64_Shdr) <= size) {
        const Elf64_Shdr* sh = (const Elf64_Shdr*)(f + eh->e_shoff);
        for (int i = 0; i < eh->e_shnum && !found; i++) {
            if (sh[i].sh_type != SHT_SYMTAB || sh[i].sh_link >= eh->e_shnum) continue;
            const Elf64_Shdr* ss = &sh[sh[i].sh_link];
            if (sh[i].sh_offset + sh[i].sh_size > size || ss->sh_offset + ss->sh_size > size) continue;
            const Elf64_Sym* sy = (const Elf64_Sym*)(f + sh[i].sh_offset);
            const char* str = (const char*)(f + ss->sh_offset);
            size_t n = sh[i].sh_size / sizeof(Elf64_Sym);
            for (size_t k = 0; k < n && !found; k++) {
                if (ELF64_ST_TYPE(sy[k].st_info) != STT_FUNC || sy[k].st_shndx == SHN_UNDEF || sy[k].st_name + 3 >= ss->sh_size) continue;
                const char* nm = str + sy[k].st_name;
                found = nm[0] == 'f' && nm[1] == '_' && ((nm[2] >= '0' && nm[2] <= '9') || (nm[2] >= 'a' && nm[2] <= 'f'));
            }
        }
    }
    munmap((void*)f, size);
    return found;
}

// 1 = a helper run of the port (its arguments, from /proc/self/cmdline)
static int HelperRun(void) {
    char b[4096];
    int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0) return 0;
    b[n] = 0;
    int i = 0;
    for (ssize_t at = 0; at < n; at += (ssize_t)strlen(b + at) + 1, i++) {
        const char* a = b + at;
        if (i == 1 && !strncmp(a, "--crash-", 8)) return 1;
        if (i >= 1 && (!strcmp(a, "--prepare-shaders") || !strcmp(a, "--compile-shaders"))) return 1;
    }
    return 0;
}

// LD_PRELOAD without this file's path (the other entries, a Steam overlay's say, stay as they are)
static void LeavePreload(const char* self) {
    const char* lp = getenv("LD_PRELOAD");
    if (!lp) return;
    const char* base = strrchr(self, '/') ? strrchr(self, '/') + 1 : self;
    char* out = malloc(strlen(lp) + 1);
    if (!out) return;
    out[0] = 0;
    char* copy = strdup(lp);
    if (!copy) { free(out); return; }
    for (char* save = NULL, *e = strtok_r(copy, ": ", &save); e; e = strtok_r(NULL, ": ", &save)) {
        const char* eb = strrchr(e, '/') ? strrchr(e, '/') + 1 : e;
        if (!strcmp(e, self) || !strcmp(eb, base)) continue;   // (by its full path, or as its name alone)
        if (out[0]) strcat(out, ":");
        strcat(out, e);
    }
    if (out[0]) setenv("LD_PRELOAD", out, 1); else unsetenv("LD_PRELOAD");
    free(copy); free(out);
}

__attribute__((constructor)) static void HsmlStage0(void) {
    if (HelperRun() || !HasGuestFunctions()) return;
    Dl_info di;
    if (!dladdr((void*)HsmlStage0, &di) || !di.dli_fname || !strchr(di.dli_fname, '/')) return;
    char self[4096], core[4096];
    LeavePreload(di.dli_fname);
    // (LD_PRELOAD may name it relative to the folder the game starts in: a game folder with a space in its path can't
    // be named whole, LD_PRELOAD splits at spaces. From here on its full path)
    if (!realpath(di.dli_fname, self)) snprintf(self, sizeof self, "%s", di.dli_fname);
    snprintf(core, sizeof core, "%s", self);
    strcpy(strrchr(core, '/') + 1, "libhsml.so");   // the core beside this file: <game>/hsml/
    void* h = dlopen(core, RTLD_NOW | RTLD_LOCAL);
    if (!h) { fprintf(stderr, "[hsml] %s did not load: %s\n", core, dlerror()); return; }   // (no hsml.log without the core)
    int (*start)(const char*, const char*) = (int (*)(const char*, const char*))dlsym(h, "HsmlCoreStartFrom");
    if (!start) { fprintf(stderr, "[hsml] %s: no HsmlCoreStartFrom: not this HSML's core\n", core); return; }
    start("libhsml_preload.so", "in the preload constructor, before main");
}
