// The sized function symbols reader (loader/linux/pe/funcsyms.cpp) on its own, on crafted ELF files: what it keeps (defined
// STT_FUNC symbols with a size), what it drops (size 0, objects, undefined, overflowing), the lookup edges, and a hostile or
// cut-short file: every image is read from a buffer that ends exactly at a PROT_NONE page, so a read one byte past the file
// faults at once (this machine has no ASan, UBSan or valgrind). Prints "ok ..." per check and "FAIL ..." per failure; exit 0
// when none failed.
#include "../../../loader/linux/pe/funcsyms.hpp"

#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using pe::FuncSyms;
namespace {

int g_fail = 0, g_ok = 0;
void check(bool c, const char* what) {
    if (c) { g_ok++; printf("ok %s\n", what); } else { g_fail++; printf("FAIL %s\n", what); }
}

struct Sym { uint8_t info; uint16_t shndx; uint64_t value, size; };
constexpr uint8_t kFunc = 0x12, kObject = 0x11, kLocalFunc = 0x02;   // GLOBAL|FUNC, GLOBAL|OBJECT, LOCAL|FUNC

template <typename T> void put(std::vector<uint8_t>& v, size_t off, T x) { memcpy(v.data() + off, &x, sizeof x); }

// An ELF64 x86-64 file: header, section table (null, .symtab, .strtab), the symbols (entry 0 is the null symbol), one string.
std::vector<uint8_t> make_elf(const std::vector<Sym>& syms) {
    size_t symOff = 64, symSize = (syms.size() + 1) * 24, strOff = symOff + symSize, shOff = (strOff + 8 + 7) & ~size_t(7);
    std::vector<uint8_t> f(shOff + 3 * 64, 0);
    memcpy(f.data(), "\x7f""ELF", 4);
    f[4] = 2; f[5] = 1; f[6] = 1;
    put<uint16_t>(f, 16, 3); put<uint16_t>(f, 18, 62);
    put<uint64_t>(f, 40, shOff); put<uint16_t>(f, 52, 64); put<uint16_t>(f, 58, 64); put<uint16_t>(f, 60, 3); put<uint16_t>(f, 62, 2);
    for (size_t i = 0; i < syms.size(); i++) {
        size_t e = symOff + (i + 1) * 24;
        f[e + 4] = syms[i].info; put<uint16_t>(f, e + 6, syms[i].shndx);
        put<uint64_t>(f, e + 8, syms[i].value); put<uint64_t>(f, e + 16, syms[i].size);
    }
    size_t s1 = shOff + 64, s2 = shOff + 128;
    put<uint32_t>(f, s1 + 4, 2); put<uint64_t>(f, s1 + 24, symOff); put<uint64_t>(f, s1 + 32, symSize);
    put<uint32_t>(f, s1 + 40, 2); put<uint64_t>(f, s1 + 56, 24);
    put<uint32_t>(f, s2 + 4, 3); put<uint64_t>(f, s2 + 24, strOff); put<uint64_t>(f, s2 + 32, 8);
    return f;
}

// A copy of the file at the end of a mapping whose next page is PROT_NONE.
struct Guarded {
    uint8_t* map = nullptr; uint8_t* data = nullptr; size_t len = 0;
    Guarded(const uint8_t* src, size_t n) : len(n) {
        map = static_cast<uint8_t*>(mmap(nullptr, 3 * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        mprotect(map + 2 * 4096, 4096, PROT_NONE);
        data = map + 2 * 4096 - n;
        if (n) memcpy(data, src, n);
    }
    ~Guarded() { munmap(map, 3 * 4096); }
};

bool find(const FuncSyms& s, uint64_t a, uint64_t* b = nullptr, uint64_t* z = nullptr) {
    uint64_t bb = 0, zz = 0;
    bool r = s.Find(a, bb, zz);
    if (b) *b = bb;
    if (z) *z = zz;
    return r;
}

bool load(FuncSyms& s, const std::vector<uint8_t>& f, std::string* err = nullptr) {
    Guarded g(f.data(), f.size());
    std::string e;
    bool r = s.LoadImage(g.data, g.len, e);
    if (err) *err = e;
    return r;
}

}  // namespace

int main() {
    {   // what is kept and dropped
        FuncSyms s;
        std::vector<Sym> syms = {
            {kFunc, 1, 0x1000, 0x100},       // kept
            {kLocalFunc, 1, 0x2000, 0x20},   // kept (a local function is a function)
            {kFunc, 1, 0x3000, 0},           // a size-0 label: no function
            {kObject, 1, 0x4000, 0x40},      // data
            {kFunc, 0, 0x5000, 0x50},        // undefined
            {kFunc, 0xfff1, 0x6000, 0x60},   // absolute
            {kFunc, 1, 0xfffffffffffffff0ull, 0x100},   // start + size wraps: dropped
            {kFunc, 1, 0, 0x10},             // value 0
        };
        std::string err;
        check(load(s, make_elf(syms), &err), "a well-formed file loads");
        check(s.Count() == 2, "only the two sized, defined functions are kept");
        uint64_t b = 0, z = 0;
        check(find(s, 0x1000, &b, &z) && b == 0x1000 && z == 0x100, "the first byte finds the function with its start and size");
        check(find(s, 0x1080, &b, &z) && b == 0x1000 && z == 0x100, "an address in the middle finds it");
        check(find(s, 0x10ff, &b, &z) && b == 0x1000, "the last byte finds it");
        check(!find(s, 0x1100), "begin + size is outside it");
        check(!find(s, 0xfff), "one before the start finds nothing");
        check(find(s, 0x2010, &b, &z) && b == 0x2000 && z == 0x20, "the second function is found on its own");
        check(!find(s, 0x3000) && !find(s, 0x3008), "a size-0 symbol matches nothing");
        check(!find(s, 0x4000) && !find(s, 0x4010), "an object symbol matches nothing");
        check(!find(s, 0x5000) && !find(s, 0x5010), "an undefined symbol matches nothing");
        check(!find(s, 0x6000) && !find(s, 0x6010), "an absolute symbol matches nothing");
        check(!find(s, 0xfffffffffffffff8ull) && !find(s, 0), "a wrapping size and value 0 match nothing");
    }
    {   // two symbols at one address: the larger one
        FuncSyms s;
        load(s, make_elf({{kFunc, 1, 0x1000, 0x10}, {kFunc, 1, 0x1000, 0x80}, {kFunc, 1, 0x1100, 0x10}}));
        uint64_t b = 0, z = 0;
        check(s.Count() == 2 && find(s, 0x1050, &b, &z) && z == 0x80, "an alias at the same address keeps the larger size");
    }
    {   // a function that ends where the next begins, and an overlap: the nearest start before the address decides
        FuncSyms s;
        load(s, make_elf({{kFunc, 1, 0x1000, 0x100}, {kFunc, 1, 0x1100, 0x100}}));
        uint64_t b = 0;
        check(find(s, 0x10ff, &b) && b == 0x1000 && find(s, 0x1100, &b) && b == 0x1100, "neighbours: the boundary belongs to the next");
    }
    {   // nested symbols: an inner function (a cold part, a local alias) must not hide the outer one past its end
        FuncSyms s;
        load(s, make_elf({{kFunc, 1, 0x1000, 64}, {kFunc, 1, 0x1010, 8}, {kFunc, 1, 0x2000, 16}, {kFunc, 1, 0x2004, 4}, {kFunc, 1, 0x2008, 4}}));
        uint64_t b = 0, z = 0;
        check(find(s, 0x1010, &b, &z) && b == 0x1010 && z == 8, "nested: inside the inner function the inner one is found");
        check(find(s, 0x1018, &b, &z) && b == 0x1000 && z == 64, "nested: just after the inner one the outer one is found again");
        check(find(s, 0x103f, &b, &z) && b == 0x1000 && z == 64, "nested: the outer one's last byte finds the outer one");
        check(!find(s, 0x1040), "nested: past the outer one nothing is found");
        check(find(s, 0x200c, &b, &z) && b == 0x2000 && z == 16, "nested: after two inner ones the outer one is found");
        check(find(s, 0x2008, &b, &z) && b == 0x2008, "nested: the later inner one is found inside itself");
    }
    {   // an empty symbol table, and the file's own bounds
        FuncSyms s;
        check(load(s, make_elf({})) && s.Count() == 0 && !find(s, 0x1000), "a table with no symbols loads empty and finds nothing");
    }
    {   // refusals: each gives a reason and an empty table
        std::string err;
        auto good = make_elf({{kFunc, 1, 0x1000, 0x100}});
        struct Bad { const char* what; size_t off; uint8_t v; } bads[] = {
            {"bad magic", 0, 'X'}, {"32-bit class", 4, 1}, {"big endian", 5, 2},
            {"another machine", 18, 40}, {"section entry size 63", 58, 63}, {"no sections", 60, 0},
        };
        for (auto& b : bads) {
            auto f = good; f[b.off] = b.v;
            FuncSyms s;
            std::string what = std::string(b.what) + " is refused with a reason and nothing kept";
            check(!load(s, f, &err) && !err.empty() && s.Count() == 0, what.c_str());
        }
        {   // symbol entry size 16, strtab link out of range, link to a non-string section, shoff far outside, symtab outside
            auto f = good; put<uint64_t>(f, f.size() - 128 + 56, 16);
            FuncSyms s; check(!load(s, f, &err) && s.Count() == 0, "a symbol entry size of 16 is refused");
            f = good; put<uint32_t>(f, f.size() - 128 + 40, 9);
            check(!load(s, f, &err), "a string table index out of range is refused");
            f = good; put<uint32_t>(f, f.size() - 128 + 40, 1);
            check(!load(s, f, &err), "a link to a section that is not a string table is refused");
            f = good; put<uint64_t>(f, 40, 0xffffffffffffff00ull);
            check(!load(s, f, &err), "a section table far outside the file is refused");
            f = good; put<uint64_t>(f, f.size() - 128 + 24, 0xfffffffffffffff0ull);
            check(!load(s, f, &err), "a symbol table offset that wraps is refused");
            f = good; put<uint64_t>(f, f.size() - 128 + 32, 0xffffffffffffff00ull);
            check(!load(s, f, &err), "a symbol table size far outside the file is refused");
        }
        FuncSyms s;
        check(!s.LoadImage(nullptr, 0, err) && !s.LoadImage(good.data(), 10, err), "no data and a cut header are refused");
    }
    {   // every cut of a file, one byte at a time, read at the end of a guard page: a clean refusal or a sane table, never a fault
        auto good = make_elf({{kFunc, 1, 0x1000, 0x100}, {kFunc, 1, 0x2000, 0x20}, {kObject, 1, 0x3000, 8}});
        int refused = 0, loaded = 0, insane = 0;
        for (size_t n = 0; n <= good.size(); n++) {
            FuncSyms s;
            std::string err;
            bool r = load(s, std::vector<uint8_t>(good.begin(), good.begin() + n), &err);
            if (!r) { refused++; if (s.Count() != 0) insane++; }
            else { loaded++; if (s.Count() != 2) insane++; }
        }
        check(refused > 0 && loaded > 0 && insane == 0, "every cut of the file is refused or loads the same two functions (no fault)");
    }
    {   // every single-byte corruption of the header, section table and symbols: no fault
        auto good = make_elf({{kFunc, 1, 0x1000, 0x100}, {kFunc, 1, 0x2000, 0x20}});
        int n = 0;
        for (size_t i = 0; i < good.size(); i++)
            for (uint8_t v : {uint8_t(0), uint8_t(0xff), uint8_t(0x80)}) {
                auto f = good; f[i] = v;
                FuncSyms s;
                load(s, f);
                uint64_t b, z;
                s.Find(0x1000, b, z); s.Find(0x2010, b, z); s.Find(~0ull, b, z);
                n++;
            }
        check(n > 0, "every one-byte corruption (0, 0xff, 0x80) was read without a fault");
    }
    {   // the guard bites: a read one byte past the buffer must kill a child, one inside must not
        auto good = make_elf({{kFunc, 1, 0x1000, 0x100}});
        Guarded g(good.data(), good.size());
        volatile uint8_t sink = g.data[good.size() - 1];   // (inside: fine)
        (void)sink;
        pid_t p = fork();
        if (p == 0) { volatile uint8_t x = g.data[good.size()]; (void)x; _exit(0); }
        int st = 0; waitpid(p, &st, 0);
        check(WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV, "negative case: a read one byte past the buffer faults (the guard bites)");
    }
    {   // LoadFile: a missing path, a directory, an empty file, and a real file
        FuncSyms s; std::string err;
        check(!s.LoadFile("/nonexistent/hsml-funcsyms", err) && !err.empty(), "LoadFile: a missing file is refused");
        check(!s.LoadFile("/", err), "LoadFile: a directory is refused");
        char path[] = "/tmp/hsml-funcsyms-XXXXXX";
        int fd = mkstemp(path);
        check(fd >= 0 && !s.LoadFile(path, err), "LoadFile: an empty file is refused");
        auto good = make_elf({{kFunc, 1, 0x1000, 0x100}});
        if (fd >= 0) { (void)!write(fd, good.data(), good.size()); close(fd); }
        check(s.LoadFile(path, err) && find(s, 0x1050), "LoadFile: a real file loads and finds");
        unlink(path);
    }
    printf("funcsymtest: %d ok, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
