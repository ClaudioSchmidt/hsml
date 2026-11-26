// HSML, Linux: the exe's symbols (header only; core.cpp and the offline test), the same Table as syms.hpp's for
// Windows. Source: the ELF's .symtab, read from the file on disk (the ports keep it: Hookshot's Linux build has its
// 295,270 f_ functions there and none in .dynsym; the .map only exists with HOOKSHOT_KEEP_BUILD_FILES=1, so it is not
// read). Guest functions are STT_FUNC f_<guest hex>; HostSym finds any other defined name, locals included (a
// port's static data such as Hookshot's target_ok). Host address = st_value + the exe's load base.
#pragma once
#include <elf.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <algorithm>

namespace syms {

struct Sym { uint32_t guest; uint64_t host; };
struct Named { std::string name; uint64_t host; };

struct Table {
    std::vector<Sym> guest;         // sorted by guest
    std::vector<Named> named;       // every other defined name, sorted by name (stable: the symbol table's order)
    uint64_t base = 0;
    std::string source, why;        // "ELF symbol table (.symtab)"; why: what failed

    uint64_t HostOf(uint64_t g) const {
        auto it = std::lower_bound(guest.begin(), guest.end(), g, [](const Sym& s, uint64_t v) { return s.guest < v; });
        return it != guest.end() && it->guest == g ? it->host : 0;
    }
    uint64_t Find(const char* want) const {
        auto it = std::lower_bound(named.begin(), named.end(), want, [](const Named& n, const char* w) { return strcmp(n.name.c_str(), w) < 0; });
        return it != named.end() && it->name == want ? it->host : 0;
    }
};

inline bool GuestName(const char* name, uint32_t* g) {
    if (name[0] != 'f' || name[1] != '_') return false;
    char* end = nullptr;
    uint64_t v = strtoull(name + 2, &end, 16);
    if (!end || *end || end == name + 2 || v < 0x80000000ull || v >= 0x100000000ull) return false;
    *g = static_cast<uint32_t>(v);
    return true;
}

// base: where the exe's vaddr 0 is (the running exe: its load bias; the offline test: os::MapImage)
inline bool Load(Table& t, const char* exe, uint64_t base) {
    t = Table();
    t.base = base;
    int fd = open(exe, O_RDONLY | O_CLOEXEC);
    if (fd < 0) { t.why = "cannot open the exe"; return false; }
    struct stat st;
    if (fstat(fd, &st) || st.st_size < static_cast<off_t>(sizeof(Elf64_Ehdr))) { close(fd); t.why = "cannot read the exe"; return false; }
    size_t size = static_cast<size_t>(st.st_size);
    void* map = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) { t.why = "cannot map the exe"; return false; }
    const uint8_t* f = static_cast<const uint8_t*>(map);
    auto* eh = reinterpret_cast<const Elf64_Ehdr*>(f);
    bool ok = false;
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) || eh->e_ident[EI_CLASS] != ELFCLASS64) t.why = "the exe is not a 64-bit ELF file";
    else if (!eh->e_shoff || eh->e_shoff + static_cast<uint64_t>(eh->e_shnum) * sizeof(Elf64_Shdr) > size) t.why = "the exe has no section headers";
    else {
        auto* sh = reinterpret_cast<const Elf64_Shdr*>(f + eh->e_shoff);
        const Elf64_Shdr* symtab = nullptr;
        for (int i = 0; i < eh->e_shnum; i++) if (sh[i].sh_type == SHT_SYMTAB) symtab = &sh[i];
        if (!symtab) t.why = "the exe has no symbol table (.symtab: stripped)";
        else if (symtab->sh_link >= eh->e_shnum || symtab->sh_offset + symtab->sh_size > size ||
                 sh[symtab->sh_link].sh_offset + sh[symtab->sh_link].sh_size > size) t.why = "reading the symbol table failed";
        else {
            const char* str = reinterpret_cast<const char*>(f + sh[symtab->sh_link].sh_offset);
            size_t strSize = sh[symtab->sh_link].sh_size;
            auto* sy = reinterpret_cast<const Elf64_Sym*>(f + symtab->sh_offset);
            size_t n = symtab->sh_size / sizeof(Elf64_Sym);
            for (size_t i = 0; i < n; i++) {
                if (sy[i].st_shndx == SHN_UNDEF || !sy[i].st_name || sy[i].st_name >= strSize) continue;
                int type = ELF64_ST_TYPE(sy[i].st_info);
                if (type == STT_SECTION || type == STT_FILE) continue;
                const char* name = str + sy[i].st_name;
                uint64_t host = sy[i].st_shndx == SHN_ABS ? sy[i].st_value : base + sy[i].st_value;
                uint32_t g;
                if (type == STT_FUNC && GuestName(name, &g)) t.guest.push_back({g, host});
                else t.named.push_back({name, host});
            }
            if (t.guest.empty()) t.why = "the symbol table has no f_ functions";
            else { t.source = "ELF symbol table (.symtab)"; ok = true; }
        }
    }
    munmap(map, size);
    if (!ok) { t.guest.clear(); t.named.clear(); return false; }
    std::sort(t.guest.begin(), t.guest.end(), [](const Sym& a, const Sym& b) { return a.guest < b.guest; });
    std::stable_sort(t.named.begin(), t.named.end(), [](const Named& a, const Named& b) { return a.name < b.name; });
    return true;
}

}  // namespace syms
