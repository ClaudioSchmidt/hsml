// The PE mapper (loader/linux/pe/image.cpp) on its own, with every file read into a buffer that ends exactly at a PROT_NONE
// page: a read one byte past the file faults at once (this machine has no ASan, UBSan or valgrind). The mapped image gets the
// same: image.cpp's one mmap (the image) is intercepted here, in this test program only, and a PROT_NONE page is put right
// behind the SizeOfImage bytes, so a read past the mapped image faults too. No code of a DLL runs.
//   pemap <dll> ...        each file: "<name>: refused (<text>)" or "<name>: mapped"; exit 0 when none faulted
//   pemap --guard          the guard itself: a read past the end must die of SIGSEGV (the negative case), one inside must not
//   pemap --fuzz <n> <seed> <dll>   n mutated copies of the DLL (fixed seed): each is refused with a text or mapped
#include "../../../loader/linux/pe/image.hpp"

#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// The image guard: while armed, an anonymous mmap (image.cpp makes exactly one per Map, the image) is made one page longer and
// that last page is PROT_NONE; munmap of it releases the page too. The executable's own definitions win over libc's for the
// calls in image.cpp (linked into this program), and they go to the kernel directly.
namespace { bool g_armed = false; void* g_img = nullptr; size_t g_imglen = 0; }
extern "C" void* mmap(void* a, size_t len, int prot, int flags, int fd, off_t off) noexcept {
    bool img = g_armed && !a && fd == -1 && (flags & MAP_ANONYMOUS);
    size_t l = img ? len + 4096 : len;
    long r = syscall(SYS_mmap, a, l, prot, flags, fd, off);
    if (r < 0 && r > -4096) { errno = static_cast<int>(-r); return MAP_FAILED; }
    if (img) {
        syscall(SYS_mprotect, reinterpret_cast<char*>(r) + len, 4096, PROT_NONE);
        g_img = reinterpret_cast<void*>(r); g_imglen = len; g_armed = false;
    }
    return reinterpret_cast<void*>(r);
}
extern "C" int munmap(void* a, size_t len) noexcept {
    if (a && a == g_img && len == g_imglen) { len += 4096; g_img = nullptr; }
    long r = syscall(SYS_munmap, a, len);
    if (r < 0 && r > -4096) { errno = static_cast<int>(-r); return -1; }
    return 0;
}

namespace {
constexpr size_t kRegion = pe::kMaxFile;   // data is placed so that it ends at the guard page behind this region (never smaller than a file)
uint8_t* g_region = nullptr;

void init() {
    void* p = mmap(nullptr, kRegion + 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED || mprotect(static_cast<uint8_t*>(p) + kRegion, 4096, PROT_NONE) != 0) { perror("mmap"); exit(2); }
    g_region = static_cast<uint8_t*>(p);
}
// copies d to the end of the region: d[n] is the first byte of the PROT_NONE page
const uint8_t* guarded(const uint8_t* d, size_t n) {
    if (n > kRegion) { fprintf(stderr, "pemap: file over %zu bytes\n", kRegion); exit(2); }
    uint8_t* at = g_region + kRegion - n;
    memcpy(at, d, n);
    return at;
}
// Map, then what the loader does with a mapped image that runs no code: the export lookup and the protections
bool run(const uint8_t* d, size_t n, std::string& err) {
    pe::Mapped m;
    g_armed = true;
    bool ok = pe::Map(guarded(d, n), n, m, err);
    g_armed = false;
    if (!ok) return false;
    uint32_t rva;
    pe::FindExport(m, "HsmlInit", rva);
    std::string e2, wx;
    pe::Protect(m, e2, wx);
    return true;
}
bool slurp(const char* path, std::vector<uint8_t>& out) {
    std::string err;
    return pe::ReadFile(path, pe::kMaxFile, out, err);
}
uint64_t g_s;
uint32_t rnd() { g_s ^= g_s << 13; g_s ^= g_s >> 7; g_s ^= g_s << 17; return static_cast<uint32_t>(g_s >> 16); }
}  // namespace

int main(int argc, char** argv) {
    init();
    if (argc == 2 && !strcmp(argv[1], "--guard")) {
        uint8_t v[16] = {1};
        const uint8_t* g = guarded(v, sizeof v);
        volatile uint8_t last = g[sizeof v - 1];   // inside: fine
        (void)last;
        pid_t c = fork();
        if (c == 0) { volatile uint8_t past = g[sizeof v]; (void)past; _exit(0); }
        int st = 0;
        waitpid(c, &st, 0);
        bool bites = WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV;
        printf("guard: a read one byte past the data %s\n", bites ? "faults (SIGSEGV)" : "DID NOT FAULT");
        // the image guard: an image-sized anonymous mapping made while armed has a PROT_NONE page right behind it
        g_armed = true;
        uint8_t* img = static_cast<uint8_t*>(mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        volatile uint8_t in = img[8191];   // inside: fine
        (void)in;
        c = fork();
        if (c == 0) { volatile uint8_t past = img[8192]; (void)past; _exit(0); }
        waitpid(c, &st, 0);
        bool ibites = WIFSIGNALED(st) && WTERMSIG(st) == SIGSEGV;
        printf("guard: a read one byte past the mapped image %s\n", ibites ? "faults (SIGSEGV)" : "DID NOT FAULT");
        munmap(img, 8192);
        return (bites && ibites) ? 0 : 1;
    }
    if (argc == 5 && !strcmp(argv[1], "--fuzz")) {
        long n = atol(argv[2]);
        g_s = strtoull(argv[3], nullptr, 10) * 2654435761u + 88172645463325252ull;
        std::vector<uint8_t> base;
        if (!slurp(argv[4], base)) { fprintf(stderr, "cannot read %s\n", argv[4]); return 2; }
        static const uint32_t special[] = {0, 1, 0x7fffffff, 0x80000000, 0xffffffff, 0x1000, 0xfff, 0x40000000, 0xfffff000};
        long mapped = 0, refused = 0, empty = 0;
        for (long i = 0; i < n; i++) {
            std::vector<uint8_t> d = base;
            int edits = 1 + rnd() % 4;
            for (int k = 0; k < edits; k++) {
                // two thirds in the headers and the first bytes of the section data, the rest anywhere
                size_t lim = (rnd() % 3) ? std::min<size_t>(d.size(), 0x300) : d.size();
                size_t at = rnd() % lim;
                switch (rnd() % 3) {
                case 0: d[at] = static_cast<uint8_t>(rnd()); break;
                case 1: if (at + 4 <= d.size()) { uint32_t s = special[rnd() % (sizeof special / sizeof *special)]; memcpy(&d[at], &s, 4); } break;
                default: d[at] ^= static_cast<uint8_t>(1u << (rnd() % 8)); break;
                }
            }
            if (rnd() % 10 == 0) d.resize(1 + rnd() % d.size());   // a cut file
            std::string err;
            if (run(d.data(), d.size(), err)) mapped++;
            else { refused++; if (err.empty()) empty++; }
        }
        printf("fuzz: %ld mutated copies, %ld refused with a text, %ld mapped, %ld refused without a text\n", n, refused - empty, mapped, empty);
        return empty ? 1 : 0;
    }
    int bad = 0;
    for (int i = 1; i < argc; i++) {
        std::vector<uint8_t> d;
        const char* name = strrchr(argv[i], '/') ? strrchr(argv[i], '/') + 1 : argv[i];
        if (!slurp(argv[i], d)) { printf("%s: unreadable\n", name); bad = 1; continue; }
        std::string err;
        if (run(d.data(), d.size(), err)) printf("%s: mapped\n", name);
        else printf("%s: refused (%s)\n", name, err.c_str());
    }
    return bad;
}
