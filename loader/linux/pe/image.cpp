// HSML core, Linux: the PE image mapper (image.hpp), ported from the user's own hsml-linux loader.
#include "image.hpp"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

#include "tls.hpp"

namespace pe {
namespace {

constexpr uint64_t kPage = 4096;
constexpr uint16_t kMachineAmd64 = 0x8664;
constexpr uint16_t kMagicPe32Plus = 0x20b;
constexpr uint16_t kFileDll = 0x2000;
constexpr uint32_t kMaxSections = 96;
constexpr uint32_t kMaxDescriptors = 1024;
constexpr uint32_t kMaxThunks = 4096;
constexpr size_t kMaxImports = 16384;
constexpr size_t kMaxRelocs = 1u << 20;
constexpr size_t kMaxNameLen = 256;
constexpr uint32_t kMaxExportNames = 1u << 16;
constexpr int kDirExport = 0, kDirImport = 1, kDirReloc = 5, kDirTls = 9, kDirDelay = 13, kDirClr = 14;
constexpr uint32_t kScnExec = 0x20000000, kScnWrite = 0x80000000;

template <typename T> T rdp(const uint8_t* p, size_t off) { T v; memcpy(&v, p + off, sizeof v); return v; }
template <typename T> void wrp(uint8_t* p, size_t off, T v) { memcpy(p + off, &v, sizeof v); }

bool in_range(uint64_t off, uint64_t len, uint64_t total) { return off <= total && len <= total - off; }
uint64_t round_up(uint64_t v, uint64_t a) { return (v + a - 1) / a * a; }
bool pow2(uint32_t v) { return v && !(v & (v - 1)); }

// Bounds-checked access to the mapped image.
struct View {
    const uint8_t* b;
    uint64_t size;
    bool ok(uint64_t rva, uint64_t len) const { return in_range(rva, len, size); }
    // A NUL-terminated, printable-ASCII name of 1..kMaxNameLen bytes (so log lines stay clean)
    bool cstr(uint64_t rva, std::string& out) const {
        if (rva >= size) return false;
        uint64_t lim = std::min<uint64_t>(size - rva, kMaxNameLen + 1);
        const void* nul = memchr(b + rva, 0, lim);
        if (!nul) return false;
        size_t len = static_cast<size_t>(static_cast<const uint8_t*>(nul) - (b + rva));
        if (len == 0) return false;
        for (size_t i = 0; i < len; i++)
            if (b[rva + i] < 0x21 || b[rva + i] > 0x7e) return false;
        out.assign(reinterpret_cast<const char*>(b) + rva, len);
        return true;
    }
};

// Header and section validation, then a copy into a fresh mapping.
bool map_image(const uint8_t* d, size_t n, Mapped& m, std::string& err) {
    auto fail = [&](const char* why) { err = why; return false; };
    if (!d || n < 64) return fail("file too small for a DOS header");
    if (d[0] != 'M' || d[1] != 'Z') return fail("missing MZ signature");
    uint32_t lf = rdp<uint32_t>(d, 0x3c);
    if (lf < 64 || !in_range(lf, 24, n)) return fail("e_lfanew outside the file");
    if (memcmp(d + lf, "PE\0\0", 4) != 0) return fail("missing PE signature");
    const uint8_t* coff = d + lf + 4;
    uint16_t machine = rdp<uint16_t>(coff, 0), nsec = rdp<uint16_t>(coff, 2);
    uint16_t optSize = rdp<uint16_t>(coff, 16), fchars = rdp<uint16_t>(coff, 18);
    if (machine != kMachineAmd64) return fail("not an x86-64 PE (machine type)");
    if (!(fchars & kFileDll)) return fail("not a DLL");
    if (nsec == 0) return fail("no sections");
    if (nsec > kMaxSections) return fail("too many sections");
    uint64_t optOff = static_cast<uint64_t>(lf) + 24;
    if (optSize < 112 || !in_range(optOff, optSize, n)) return fail("optional header outside the file");
    const uint8_t* oh = d + optOff;
    if (rdp<uint16_t>(oh, 0) != kMagicPe32Plus) return fail("not PE32+ (optional header magic)");
    uint32_t entry = rdp<uint32_t>(oh, 16);
    uint64_t imageBase = rdp<uint64_t>(oh, 24);
    uint32_t secAlign = rdp<uint32_t>(oh, 32), fileAlign = rdp<uint32_t>(oh, 36);
    uint32_t sizeOfImage = rdp<uint32_t>(oh, 56), sizeOfHeaders = rdp<uint32_t>(oh, 60);
    uint32_t ndirs = rdp<uint32_t>(oh, 108);
    if (!pow2(secAlign) || secAlign < kPage || secAlign > (1u << 20)) return fail("bad SectionAlignment");
    if (!pow2(fileAlign) || fileAlign < 512 || fileAlign > 65536) return fail("bad FileAlignment");
    if (sizeOfImage == 0) return fail("SizeOfImage is zero");
    if (sizeOfImage > kMaxImage) return fail("SizeOfImage over the 64 MB cap");
    if (sizeOfImage % secAlign) return fail("SizeOfImage not a multiple of SectionAlignment");
    if (imageBase % 65536) return fail("ImageBase not 64 KB aligned");
    if (imageBase > 0x7ffffffeffffull - sizeOfImage) return fail("ImageBase outside user space");
    if (ndirs > 16) return fail("too many data directories");
    if (112 + static_cast<uint64_t>(ndirs) * 8 > optSize) return fail("data directories outside optional header");
    uint64_t secOff = optOff + optSize;
    if (!in_range(secOff, static_cast<uint64_t>(nsec) * 40, n)) return fail("section table outside the file");
    uint64_t tableEnd = secOff + static_cast<uint64_t>(nsec) * 40;
    if (sizeOfHeaders < tableEnd || sizeOfHeaders > n || sizeOfHeaders > sizeOfImage)
        return fail("SizeOfHeaders inconsistent with the file");
    uint64_t firstVa = round_up(sizeOfHeaders, secAlign);
    if (entry >= sizeOfImage) return fail("entry point outside the image");
    // (the export directory is read later, for HsmlInit; one that does not lie in the image is refused here, not
    // mistaken for a DLL that is just not a mod)
    if (ndirs > kDirExport && rdp<uint32_t>(oh, 112 + kDirExport * 8) &&
        !in_range(rdp<uint32_t>(oh, 112 + kDirExport * 8), rdp<uint32_t>(oh, 116 + kDirExport * 8), sizeOfImage))
        return fail("export directory outside the image");

    m.imageBase = imageBase; m.entry = entry; m.size = sizeOfImage; m.sizeOfHeaders = sizeOfHeaders;
    for (uint32_t i = 0; i < ndirs; i++) {
        m.dirRva[i] = rdp<uint32_t>(oh, 112 + i * 8);
        m.dirSize[i] = rdp<uint32_t>(oh, 116 + i * 8);
    }
    for (uint32_t i = 0; i < nsec; i++) {
        const uint8_t* s = d + secOff + static_cast<uint64_t>(i) * 40;
        Section sc;
        sc.vsize = rdp<uint32_t>(s, 8); sc.va = rdp<uint32_t>(s, 12);
        sc.rawSize = rdp<uint32_t>(s, 16); sc.rawPtr = rdp<uint32_t>(s, 20); sc.chars = rdp<uint32_t>(s, 36);
        for (int k = 0; k < 8; k++) sc.name[k] = s[k] >= 0x20 && s[k] < 0x7f ? static_cast<char>(s[k]) : (s[k] ? '?' : 0);
        sc.name[8] = 0;
        uint64_t span = sc.vsize ? sc.vsize : sc.rawSize;
        sc.extent = round_up(span, secAlign);
        if (sc.va % secAlign) return fail("section VirtualAddress not aligned");
        if (sc.va < firstVa) return fail("section overlaps the headers");
        if (sc.va >= sizeOfImage) return fail("section VirtualAddress outside the image");
        if (!in_range(sc.va, sc.extent, sizeOfImage)) return fail(sc.vsize ? "section VirtualSize runs past the image" : "section SizeOfRawData (VirtualSize 0) runs past the image");
        if (sc.rawSize && !in_range(sc.rawPtr, sc.rawSize, n)) return fail("section raw data beyond the file");
        m.secs.push_back(sc);
    }
    {
        std::vector<size_t> idx(m.secs.size());
        for (size_t i = 0; i < idx.size(); i++) idx[i] = i;
        std::sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return m.secs[a].va < m.secs[b].va; });
        uint64_t prevEnd = 0;
        for (size_t i : idx) {
            if (m.secs[i].extent == 0) continue;
            if (m.secs[i].va < prevEnd) return fail("overlapping sections");
            prevEnd = static_cast<uint64_t>(m.secs[i].va) + m.secs[i].extent;
        }
    }
    if (entry) {   // (0: no entry point) DllMain must be code: inside a section that is executable
        if (!InCode(m, entry)) return fail("entry point not in an executable section");
    }
    void* p = mmap(nullptr, sizeOfImage, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return fail("no address space for the image");
    uint8_t* base = static_cast<uint8_t*>(p);
    m.base = base;
    memcpy(base, d, sizeOfHeaders);
    for (auto& sc : m.secs) {
        uint64_t span = sc.vsize ? sc.vsize : sc.rawSize;
        uint64_t cp = std::min<uint64_t>(sc.rawSize, span);
        if (cp) memcpy(base + sc.va, d + sc.rawPtr, cp);
    }
    return true;
}

bool walk_imports(Mapped& m, std::string& err) {
    auto fail = [&](const char* why) { err = why; return false; };
    View v{m.base, m.size};
    uint32_t rva = m.dirRva[kDirImport], sz = m.dirSize[kDirImport];
    if (rva == 0) return true;
    if (sz == 0) return fail("import directory has zero size");
    if (!v.ok(rva, sz)) return fail("import directory outside the image");
    for (uint32_t i = 0;; i++) {
        if (i >= kMaxDescriptors) return fail("too many import descriptors");
        uint64_t at = static_cast<uint64_t>(rva) + static_cast<uint64_t>(i) * 20;
        if (!v.ok(at, 20)) return fail("import descriptor outside the image");
        uint32_t oft = rdp<uint32_t>(m.base, at), nameRva = rdp<uint32_t>(m.base, at + 12), ft = rdp<uint32_t>(m.base, at + 16);
        if (!oft && !nameRva && !ft) break;
        if (!nameRva || !ft) return fail("import descriptor with a missing name or IAT");
        std::string dll;
        if (!v.cstr(nameRva, dll)) return fail("import DLL name RVA out of range or unterminated");
        uint32_t look = oft ? oft : ft;
        for (uint32_t k = 0;; k++) {
            if (k >= kMaxThunks) return fail("too many thunks in one import descriptor");
            uint64_t tAt = static_cast<uint64_t>(look) + static_cast<uint64_t>(k) * 8;
            uint64_t slot = static_cast<uint64_t>(ft) + static_cast<uint64_t>(k) * 8;
            if (!v.ok(tAt, 8)) return fail("import lookup table outside the image");
            if (!v.ok(slot, 8)) return fail("import address table outside the image");
            uint64_t t = rdp<uint64_t>(m.base, tAt);
            if (t == 0) break;
            if (m.imports.size() >= kMaxImports) return fail("too many imports");
            Import imp;
            imp.dll = dll;
            imp.iatRva = static_cast<uint32_t>(slot);
            if (t >> 63) {
                if (t & 0x7fffffffffff0000ull) return fail("ordinal import with reserved bits set");
                imp.byOrdinal = true;
                imp.ordinal = static_cast<uint16_t>(t);
                if (imp.ordinal == 0) return fail("ordinal import with ordinal 0");
            } else {
                if (t > 0x7fffffffull) return fail("import name RVA out of range");
                if (!v.ok(t, 2)) return fail("import hint/name RVA out of range");
                if (!v.cstr(t + 2, imp.name)) return fail("import name out of range, empty, unterminated or not printable");
            }
            m.imports.push_back(std::move(imp));
        }
    }
    return true;
}

bool apply_relocs(Mapped& m, std::string& err) {
    auto fail = [&](const char* why) { err = why; return false; };
    View v{m.base, m.size};
    uint32_t rva = m.dirRva[kDirReloc], sz = m.dirSize[kDirReloc];
    uint64_t delta = reinterpret_cast<uint64_t>(m.base) - m.imageBase;
    if (rva == 0 || sz == 0) {
        if (delta != 0) return fail("image has no relocations and was not loaded at its ImageBase");
        return true;
    }
    if (!v.ok(rva, sz)) return fail("relocation directory outside the image");
    uint64_t pos = 0;
    size_t count = 0;
    while (pos < sz) {
        if (sz - pos < 8) return fail("relocation block header overruns the directory");
        uint32_t page = rdp<uint32_t>(m.base, static_cast<uint64_t>(rva) + pos);
        uint32_t bsz = rdp<uint32_t>(m.base, static_cast<uint64_t>(rva) + pos + 4);
        if (bsz < 8 || (bsz & 3) || bsz > sz - pos) return fail("relocation block size invalid or overruns the directory");
        if (page % 4096) return fail("relocation page RVA not page aligned");
        for (uint64_t e = 8; e < bsz; e += 2) {
            uint16_t ent = rdp<uint16_t>(m.base, static_cast<uint64_t>(rva) + pos + e);
            uint32_t type = ent >> 12, off = ent & 0xfff;
            if (type == 0) continue;   // padding
            if (type != 10) return fail("unsupported relocation type (only DIR64)");
            uint64_t target = static_cast<uint64_t>(page) + off;
            if (!v.ok(target, 8)) return fail("relocation target outside the image");
            if (++count > kMaxRelocs) return fail("too many relocations");
            wrp<uint64_t>(m.base, target, rdp<uint64_t>(m.base, target) + delta);
            m.relocRvas.push_back(static_cast<uint32_t>(target));
        }
        pos += bsz;
    }
    return true;
}

bool check_unsupported(const Mapped& m, std::string& err) {
    if (m.dirRva[kDirDelay] || m.dirSize[kDirDelay]) { err = "delay-load imports are not supported"; return false; }
    if (m.dirRva[kDirClr] || m.dirSize[kDirClr]) { err = "managed (CLR) images are not supported"; return false; }
    return true;
}

// The section that holds [rva, rva+n) whole (its extent, page-rounded, as the mapping has it); nullptr: none.
const Section* section_at(const Mapped& m, uint64_t rva, uint64_t n) {
    for (const Section& sc : m.secs)
        if (rva >= sc.va && n <= sc.extent && rva - sc.va <= sc.extent - n) return &sc;
    return nullptr;
}

// The TLS directory (data directory 9, an IMAGE_TLS_DIRECTORY64 of 40 bytes), after the relocations. Its four VAs are
// relocated only when the relocation table names them: otherwise they still hold ImageBase + RVA. Every VA, size and
// count is checked before it is used; the callbacks are only listed here, none runs.
bool parse_tls(Mapped& m, std::string& err) {
    m.tls = Tls{};
    uint32_t t = m.dirRva[kDirTls];
    if (!t && !m.dirSize[kDirTls]) return true;
    View v{m.base, m.size};
    auto fail = [&](const char* why) { err = why; return false; };
    if (m.dirSize[kDirTls] < 40 || !v.ok(t, 40) || !section_at(m, t, 40)) return fail("TLS directory outside the image");
    std::vector<uint32_t> rel(m.relocRvas);
    std::sort(rel.begin(), rel.end());
    // an RVA is below SizeOfImage, or equal to it for an end pointer (one past the last byte)
    auto to_rva = [&](uint64_t fieldRva, uint64_t va, uint32_t& rva, bool inclusive = false) {
        uint64_t b = std::binary_search(rel.begin(), rel.end(), static_cast<uint32_t>(fieldRva)) ? reinterpret_cast<uint64_t>(m.base) : m.imageBase;
        if (va < b || va - b > m.size || (!inclusive && va - b == m.size)) return false;
        rva = static_cast<uint32_t>(va - b);
        return true;
    };
    Tls& td = m.tls;
    uint64_t start = rdp<uint64_t>(m.base, t), end = rdp<uint64_t>(m.base, t + 8);
    uint64_t idx = rdp<uint64_t>(m.base, t + 16), cbs = rdp<uint64_t>(m.base, t + 24);
    td.zeroFill = rdp<uint32_t>(m.base, t + 32);
    uint32_t chars = rdp<uint32_t>(m.base, t + 36);
    uint32_t al = (chars >> 20) & 0xf;   // 0: none, else 1 << (al - 1) bytes; 15 is not defined
    if (al > 14) return fail("bad TLS alignment");
    if (al) td.align = std::max<size_t>(16, static_cast<size_t>(1) << (al - 1));
    if (start || end) {
        uint32_t s = 0, e = 0;
        if (!to_rva(t, start, s) || !to_rva(t + 8, end, e, true)) return fail("TLS data outside the image");
        if (e < s) return fail("TLS data ends before it starts");
        if (e - s > kTlsMaxBlock || td.zeroFill > kTlsMaxBlock - (e - s)) return fail("thread-local data is too large");
        if (e > s && !section_at(m, s, e - s)) return fail("TLS data outside the sections");
        td.dataRva = s;
        td.dataSize = e - s;
    } else if (td.zeroFill > kTlsMaxBlock) {
        return fail("thread-local data is too large");
    }
    if (idx) {
        uint32_t r = 0;
        const Section* sc = nullptr;
        if (!to_rva(t + 16, idx, r) || !(sc = section_at(m, r, 4)) || !(sc->chars & kScnWrite))
            return fail("TLS index outside the writable sections");
        td.indexRva = r;
        td.hasIndex = true;
    }
    if (cbs) {
        uint32_t r = 0;
        if (!to_rva(t + 24, cbs, r)) return fail("TLS callback list outside the image");
        for (unsigned i = 0;; i++) {
            if (i > kTlsMaxCallbacks) return fail("too many TLS callbacks");   // (16 and the terminator are fine)
            uint64_t at = static_cast<uint64_t>(r) + 8ull * i;
            if (!v.ok(at, 8)) return fail("TLS callback list outside the image");
            uint64_t va = rdp<uint64_t>(m.base, at);
            if (!va) break;
            uint32_t c = 0;
            const Section* sc = nullptr;
            if (!to_rva(at, va, c) || !(sc = section_at(m, c, 1)) || !(sc->chars & kScnExec))
                return fail("TLS callback outside the code sections");
            td.callbackRvas.push_back(c);
        }
    }
    if ((td.dataSize || td.zeroFill || !td.callbackRvas.empty()) && !td.hasIndex) return fail("TLS directory without an index field");
    td.present = td.dataSize || td.zeroFill || !td.callbackRvas.empty();
    return true;
}

}  // namespace

std::string Import::display() const { return dll + "!" + (byOrdinal ? "#" + std::to_string(ordinal) : name); }

Mapped::~Mapped() { if (base) munmap(base, size); }

bool IsUnwinder(const std::string& n) {
    static const char* const pre[] = {"RtlUnwind", "RtlVirtualUnwind", "__C_specific_handler", "_CxxThrowException", "__CxxFrameHandler", "_Unwind_"};
    for (const char* p : pre) if (n.compare(0, strlen(p), p) == 0) return true;
    return false;
}

bool InCode(const Mapped& m, uint32_t rva) {
    for (const Section& sc : m.secs)
        if ((sc.chars & kScnExec) && rva >= sc.va && rva - sc.va < (sc.vsize ? sc.vsize : sc.rawSize)) return true;
    return false;
}

namespace {
// The export directory, read once for the refusal in Map and for the lookup in FindExport, so both use the same checks.
// None: the DLL has no export table (not an error); Bad: it has one that cannot be used (err says why).
enum class Exp { None, Ok, Bad };
struct ExportTab { uint32_t dir, dsz, nfun, nnam, fun, nam, ord; };
Exp read_exports(const Mapped& m, ExportTab& t, std::string& err) {
    View v{m.base, m.size};
    t.dir = m.dirRva[kDirExport]; t.dsz = m.dirSize[kDirExport];
    if (!t.dir || !t.dsz) return Exp::None;
    if (t.dsz < 40 || !v.ok(t.dir, 40)) { err = "export directory too small or outside the image"; return Exp::Bad; }
    t.nfun = rdp<uint32_t>(m.base, t.dir + 20); t.nnam = rdp<uint32_t>(m.base, t.dir + 24);
    t.fun = rdp<uint32_t>(m.base, t.dir + 28); t.nam = rdp<uint32_t>(m.base, t.dir + 32); t.ord = rdp<uint32_t>(m.base, t.dir + 36);
    if (t.nnam > kMaxExportNames || t.nfun > kMaxExportNames) { err = "too many exports"; return Exp::Bad; }
    if (!v.ok(t.nam, static_cast<uint64_t>(t.nnam) * 4)) { err = "export name table outside the image"; return Exp::Bad; }
    if (!v.ok(t.ord, static_cast<uint64_t>(t.nnam) * 2)) { err = "export ordinal table outside the image"; return Exp::Bad; }
    if (!v.ok(t.fun, static_cast<uint64_t>(t.nfun) * 4)) { err = "export function table outside the image"; return Exp::Bad; }
    for (uint32_t i = 0; i < t.nnam; i++) {
        if (rdp<uint32_t>(m.base, static_cast<uint64_t>(t.nam) + i * 4ull) >= m.size) { err = "export name outside the image"; return Exp::Bad; }
        if (rdp<uint16_t>(m.base, static_cast<uint64_t>(t.ord) + i * 2ull) >= t.nfun) { err = "export ordinal past NumberOfFunctions"; return Exp::Bad; }
    }
    for (uint32_t i = 0; i < t.nfun; i++) {
        uint32_t r = rdp<uint32_t>(m.base, static_cast<uint64_t>(t.fun) + i * 4ull);
        bool forwarder = r >= t.dir && r - t.dir < t.dsz;
        if (r && !forwarder && r >= m.size) { err = "export function RVA outside the image"; return Exp::Bad; }
    }
    return Exp::Ok;
}
}  // namespace

bool Map(const uint8_t* data, size_t n, Mapped& m, std::string& err) {
    if (!map_image(data, n, m, err)) return false;
    if (!walk_imports(m, err)) return false;
    if (!check_unsupported(m, err)) return false;
    if (!apply_relocs(m, err)) return false;
    if (!parse_tls(m, err)) return false;
    ExportTab t;
    return read_exports(m, t, err) != Exp::Bad;   // (before any code of the DLL runs: a corrupt export table is a refusal)
}

bool FindExport(const Mapped& m, const char* name, uint32_t& rva) {
    View v{m.base, m.size};
    ExportTab t;
    std::string err;
    if (read_exports(m, t, err) != Exp::Ok) return false;
    for (uint32_t i = 0; i < t.nnam; i++) {
        std::string s;
        if (!v.cstr(rdp<uint32_t>(m.base, static_cast<uint64_t>(t.nam) + i * 4ull), s) || s != name) continue;
        uint16_t o = rdp<uint16_t>(m.base, static_cast<uint64_t>(t.ord) + i * 2ull);
        uint32_t r = rdp<uint32_t>(m.base, static_cast<uint64_t>(t.fun) + o * 4ull);
        if (r >= t.dir && r - t.dir < t.dsz) return false;   // a forwarder string, not code
        if (r == 0 || r >= m.size) return false;
        rva = r;
        return true;
    }
    return false;
}

bool Protect(Mapped& m, std::string& err, std::string& wx) {
    size_t pages = m.size / kPage;
    std::vector<int> prot(pages, PROT_NONE);
    for (uint64_t p = 0; p < round_up(m.sizeOfHeaders, kPage) / kPage && p < pages; p++) prot[p] = PROT_READ;
    wx.clear();
    for (auto& sc : m.secs) {
        int pr = PROT_READ;
        if (sc.chars & kScnWrite) pr |= PROT_WRITE;
        if (sc.chars & kScnExec) pr |= PROT_EXEC;
        if ((sc.chars & kScnWrite) && (sc.chars & kScnExec)) wx += (wx.empty() ? "" : ", ") + std::string(sc.name);
        for (uint64_t p = sc.va / kPage; p < (sc.va + sc.extent) / kPage && p < pages; p++)
            prot[p] = (prot[p] == PROT_NONE ? 0 : prot[p]) | pr;
    }
    for (size_t i = 0; i < pages;) {
        size_t j = i;
        while (j < pages && prot[j] == prot[i]) j++;
        if (mprotect(m.base + i * kPage, (j - i) * kPage, prot[i]) != 0) {
            err = std::string("mprotect of the image failed: ") + strerror(errno);
            return false;
        }
        i = j;
    }
    return true;
}

bool ReadFile(const char* path, size_t maxSize, std::vector<uint8_t>& out, std::string& err) {
    out.clear();
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) { err = "cannot open the file"; return false; }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) { close(fd); err = "not a regular file"; return false; }
    if (st.st_size <= 0 || static_cast<uint64_t>(st.st_size) > maxSize) { close(fd); err = "file empty or too large"; return false; }
    out.resize(static_cast<size_t>(st.st_size));
    size_t got = 0;
    while (got < out.size()) {
        ssize_t r = read(fd, out.data() + got, out.size() - got);
        if (r <= 0) break;
        got += static_cast<size_t>(r);
    }
    close(fd);
    if (got != out.size()) { out.clear(); err = "short read"; return false; }
    return true;
}

}  // namespace pe
