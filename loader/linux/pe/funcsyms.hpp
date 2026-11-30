// HSML core, Linux: the sized function symbols of the game's ELF (.symtab), for RtlLookupFunctionEntry: which host
// function contains an address, from where to where. The file is untrusted input (a game build the core was not made
// for): every offset is range-checked before it is read, and a file that does not parse gives an empty table.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pe {

class FuncSyms {
public:
    // Reads the file's .symtab: defined STT_FUNC symbols with a size and an address, nothing else. false (and err) when
    // it is not a little-endian x86-64 ELF64 with a section table and a symbol table; the table is then empty.
    bool LoadFile(const char* path, std::string& err);
    bool LoadImage(const uint8_t* data, size_t n, std::string& err);

    // The function containing addr (an address as in the ELF: st_value), by its start and size. With nested symbols, an address past the inner one's end
    // but inside the outer one finds the outer one.
    bool Find(uint64_t addr, uint64_t& begin, uint64_t& size) const;

    size_t Count() const { return funcs_.size(); }

private:
    struct Func { uint64_t value, size; };
    std::vector<Func> funcs_;   // by value, no two with the same value
    std::vector<uint32_t> reach_;   // per index: the function among 0..i that ends last (nested symbols)
};

}  // namespace pe
