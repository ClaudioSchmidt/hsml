// HSML core, Linux: the sized function symbols of an ELF (funcsyms.hpp).
#include "funcsyms.hpp"
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <algorithm>
#include <cstring>

namespace pe {
namespace {

// ELF64 layouts spelled out: fields are copied out with memcpy after a range check, never read through a cast.
constexpr size_t kEhdrSize = 64, kShdrSize = 64, kSymSize = 24;
constexpr uint32_t kShtSymtab = 2, kShtStrtab = 3;
constexpr uint16_t kEmX8664 = 62, kShnUndef = 0, kShnLoReserve = 0xff00;
constexpr uint8_t kSttFunc = 2;
constexpr uint64_t kMaxFile = 1ull << 32;   // (the game's ELF is a few hundred MB: the cap only keeps a size_t cast honest)

bool in_range(uint64_t off, uint64_t len, uint64_t total) { return off <= total && len <= total - off; }

template <typename T>
T rd(const uint8_t* p, uint64_t off) { T v; memcpy(&v, p + off, sizeof v); return v; }

}  // namespace

bool FuncSyms::LoadImage(const uint8_t* d, size_t n, std::string& err) {
    funcs_.clear();
    reach_.clear();
    auto fail = [&](const char* why) { err = why; funcs_.clear(); reach_.clear(); return false; };
    if (!d || n < kEhdrSize) return fail("too small for an ELF header");
    if (memcmp(d, "\x7f""ELF", 4) != 0) return fail("not an ELF file");
    if (d[4] != 2 || d[5] != 1) return fail("not a little-endian ELF64 file");
    if (rd<uint16_t>(d, 18) != kEmX8664) return fail("not an x86-64 file");
    uint64_t shoff = rd<uint64_t>(d, 40);
    uint16_t shentsize = rd<uint16_t>(d, 58), shnum = rd<uint16_t>(d, 60);
    if (shentsize != kShdrSize) return fail("unexpected section header size");
    if (shnum == 0) return fail("no section headers");
    if (!in_range(shoff, static_cast<uint64_t>(shnum) * kShdrSize, n)) return fail("section header table outside the file");
    auto sh = [&](uint32_t i) { return d + shoff + static_cast<uint64_t>(i) * kShdrSize; };
    uint32_t symIdx = shnum;
    for (uint32_t i = 0; i < shnum; i++)
        if (rd<uint32_t>(sh(i), 4) == kShtSymtab) { symIdx = i; break; }
    if (symIdx == shnum) return fail("no .symtab section");
    const uint8_t* s = sh(symIdx);
    uint64_t symOff = rd<uint64_t>(s, 24), symSize = rd<uint64_t>(s, 32), entsize = rd<uint64_t>(s, 56);
    uint32_t link = rd<uint32_t>(s, 40);
    if (entsize != kSymSize) return fail(".symtab entry size is not 24");
    if (!in_range(symOff, symSize, n)) return fail(".symtab outside the file");
    if (link >= shnum) return fail(".symtab string table index out of range");
    if (rd<uint32_t>(sh(link), 4) != kShtStrtab) return fail(".symtab link is not a string table");
    // (names are not needed: only the sizes are read, so the string table is not touched)
    uint64_t count = symSize / kSymSize;
    for (uint64_t i = 1; i < count; i++) {   // entry 0 is the null symbol
        const uint8_t* e = d + symOff + i * kSymSize;
        uint8_t info = e[4];
        uint16_t shndx = rd<uint16_t>(e, 6);
        uint64_t value = rd<uint64_t>(e, 8), size = rd<uint64_t>(e, 16);
        if ((info & 15) != kSttFunc || shndx == kShnUndef || shndx >= kShnLoReserve) continue;   // undefined, ABS, COMMON
        if (size == 0 || value == 0 || size > UINT64_MAX - value) continue;                       // (a size-0 label is no function)
        funcs_.push_back({value, size});
    }
    std::sort(funcs_.begin(), funcs_.end(), [](const Func& a, const Func& b) { return a.value != b.value ? a.value < b.value : a.size > b.size; });
    funcs_.erase(std::unique(funcs_.begin(), funcs_.end(), [](const Func& a, const Func& b) { return a.value == b.value; }), funcs_.end());
    funcs_.shrink_to_fit();
    // reach_[i]: of the functions 0..i, the one that ends last (an inner symbol must not hide the outer one past its end)
    reach_.resize(funcs_.size());
    for (size_t i = 0; i < funcs_.size(); i++)
        reach_[i] = (i && funcs_[reach_[i - 1]].value + funcs_[reach_[i - 1]].size >= funcs_[i].value + funcs_[i].size) ? reach_[i - 1] : static_cast<uint32_t>(i);
    return true;
}

bool FuncSyms::LoadFile(const char* path, std::string& err) {
    funcs_.clear();
    reach_.clear();
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);   // a FIFO must not block the open
    if (fd < 0) { err = "cannot open the file"; return false; }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || static_cast<uint64_t>(st.st_size) > kMaxFile) {
        close(fd);
        err = "not a non-empty regular file";
        return false;
    }
    size_t len = static_cast<size_t>(st.st_size);
    void* m = mmap(nullptr, len, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (m == MAP_FAILED) { err = "cannot map the file"; return false; }
    bool ok = LoadImage(static_cast<const uint8_t*>(m), len, err);
    munmap(m, len);
    return ok;
}

bool FuncSyms::Find(uint64_t addr, uint64_t& begin, uint64_t& size) const {
    auto it = std::upper_bound(funcs_.begin(), funcs_.end(), addr, [](uint64_t a, const Func& f) { return a < f.value; });
    if (it == funcs_.begin()) return false;
    --it;
    if (addr - it->value >= it->size) it = funcs_.begin() + reach_[static_cast<size_t>(it - funcs_.begin())];   // (the one that reaches furthest)
    if (addr < it->value || addr - it->value >= it->size) return false;
    begin = it->value; size = it->size;
    return true;
}

}  // namespace pe
