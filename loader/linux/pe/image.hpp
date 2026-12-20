// HSML core, Linux: the PE image mapper. Maps an x86-64 PE32+ DLL, applies its base relocations and lists its imports.
// The file is untrusted input: every offset, RVA and size is checked against the file or the image before it is read,
// and no code from the image runs here. Refusals come back as one short fixed text (err); nothing is logged.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pe {

struct Import {
    std::string dll;        // as written in the import table, e.g. "KERNEL32.dll"
    std::string name;       // function name; empty for an ordinal import
    uint16_t ordinal = 0;   // valid when byOrdinal
    bool byOrdinal = false;
    uint32_t iatRva = 0;    // RVA of the 8-byte slot that receives the address
    std::string display() const;   // "dll!name" or "dll!#ordinal"
};

// The TLS directory, translated to RVAs and checked against the sections (read by Map; present: there is static TLS to set up).
struct Tls {
    bool present = false;
    uint32_t dataRva = 0, dataSize = 0, zeroFill = 0, indexRva = 0;
    bool hasIndex = false;
    size_t align = 16;
    std::vector<uint32_t> callbackRvas;
};

struct Section { uint32_t va, vsize, rawSize, rawPtr, chars; uint64_t extent; char name[9]; };

// A mapped image; unmaps itself unless Release()d.
struct Mapped {
    uint8_t* base = nullptr;
    size_t size = 0;
    uint64_t imageBase = 0;     // the ImageBase the file asks for
    uint32_t entry = 0;         // AddressOfEntryPoint (RVA), 0: none
    uint32_t dirRva[16] = {}, dirSize[16] = {};
    uint32_t sizeOfHeaders = 0;
    std::vector<Section> secs;
    std::vector<Import> imports;
    std::vector<uint32_t> relocRvas;   // the RVAs of the 8-byte fields the relocation table rewrote
    Tls tls;
    Mapped() {}
    Mapped(const Mapped&) = delete;
    Mapped& operator=(const Mapped&) = delete;
    ~Mapped();
    void Release() { base = nullptr; }
};

constexpr size_t kMaxFile = 64u << 20;
constexpr uint32_t kMaxImage = 64u << 20;

// Reads a regular file (opened O_NONBLOCK, fstat S_ISREG, size cap).
bool ReadFile(const char* path, size_t maxSize, std::vector<uint8_t>& out, std::string& err);
// Validates the headers and sections, copies the image into a fresh mapping (anywhere), lists the imports, refuses
// what is not supported (delay-load, CLR), applies the base relocations and checks the TLS directory (m.tls). The mapping stays read-write until
// Protect().
bool Map(const uint8_t* data, size_t n, Mapped& m, std::string& err);
// True when rva lies inside a section that is executable (not in a data section, not in a gap between sections).
bool InCode(const Mapped& m, uint32_t rva);
// The RVA of a named export (false: none, or a forwarder).
bool FindExport(const Mapped& m, const char* name, uint32_t& rva);
// Section protections (headers read-only). False, with err: an mprotect failed. A section both writable and executable
// is mapped as asked; wx then names it (else empty) for the caller to log.
bool Protect(Mapped& m, std::string& err, std::string& wx);
// Names the C++/SEH unwinder imports (not supported).
bool IsUnwinder(const std::string& name);

}  // namespace pe
