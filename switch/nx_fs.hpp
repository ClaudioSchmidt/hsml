// HSML on Switch: text files on the SD card without a file call that can fail, and functions of other modules by name.
// A file call that fails while a module starts ends the game (the sdk calls its result handler, which is not set up
// yet: fritchii, 2026-11-21, nn::fs::OpenFile on a missing file). So nothing here opens or creates blindly: each part
// of a path is looked up in its folder's listing first (There). The sdk's directory functions are found by name, so a
// module needs no import it did not have; without them the calls are made directly.
// Needs exlaunch's lib.hpp and nn/fs.hpp before it. From Immersive First Person's src/host_nx.inc.
#pragma once
namespace nn::fs { Result SetFileSize(FileHandle handle, s64 size); }   // not declared in exlaunch's nn/fs.hpp

namespace hsnx {

// `name` among the symbols module i defines (its dynamic symbol table, read as ELF); 0 = not there
inline uintptr_t SymIn(int i, const char* name) {
    using exl::util::ModuleIndex;
    ModuleIndex idx = static_cast<ModuleIndex>(i);
    if (!exl::util::HasModule(idx)) return 0;
    const auto& info = exl::util::GetModuleInfo(idx);
    if (!info.m_Mod) return 0;
    const Elf_Dyn* dyn = info.m_Mod->GetDynamic();
    if (!dyn) return 0;
    uintptr_t base = info.m_Total.m_Start;
    const Elf_Sym* sym = nullptr; const char* str = nullptr; const u32* hash = nullptr; u64 strSize = 0;
    for (const Elf_Dyn* d = dyn; d->d_tag != DT_NULL; d++) {
        if (d->d_tag == DT_SYMTAB) sym = reinterpret_cast<const Elf_Sym*>(base + d->d_un.d_ptr);
        else if (d->d_tag == DT_STRTAB) str = reinterpret_cast<const char*>(base + d->d_un.d_ptr);
        else if (d->d_tag == DT_STRSZ) strSize = d->d_un.d_val;
        else if (d->d_tag == DT_HASH) hash = reinterpret_cast<const u32*>(base + d->d_un.d_ptr);
    }
    if (!sym || !str || !strSize) return 0;
    // symbol count: the hash table's chain count, else the room between the two tables (the string table follows)
    u64 count = hash ? hash[1] : reinterpret_cast<uintptr_t>(str) > reinterpret_cast<uintptr_t>(sym)
                                     ? (reinterpret_cast<uintptr_t>(str) - reinterpret_cast<uintptr_t>(sym)) / sizeof(Elf_Sym) : 0;
    if (count > 400000) return 0;
    for (u64 k = 1; k < count; k++) {
        const Elf_Sym& s = sym[k];
        if (!s.st_shndx || !s.st_value || s.st_name >= strSize) continue;
        if (__builtin_strcmp(str + s.st_name, name) == 0) return base + s.st_value;
    }
    return 0;
}
constexpr int MODULES = static_cast<int>(exl::util::ModuleIndex::End);
// an sdk function by its mangled name: the first module that defines it
inline uintptr_t Sym(const char* name) {
    for (int i = 0; i < MODULES; i++) if (uintptr_t a = SymIn(i, name)) return a;
    return 0;
}
// a function the game's main module defines (its allocator)
inline uintptr_t MainSym(const char* name) { return SymIn(static_cast<int>(exl::util::ModuleIndex::Main), name); }

struct Dirs {
    u32 (*open)(nn::fs::DirectoryHandle*, const char*, s32);
    u32 (*read)(s64*, nn::fs::DirectoryEntry*, nn::fs::DirectoryHandle, s64);
    void (*close)(nn::fs::DirectoryHandle);
    bool looked;
};
inline Dirs& DirFns() {
    static Dirs d;
    if (!d.looked) {
        d.looked = true;
        d.open = reinterpret_cast<decltype(d.open)>(Sym("_ZN2nn2fs13OpenDirectoryEPNS0_15DirectoryHandleEPKci"));
        d.read = reinterpret_cast<decltype(d.read)>(Sym("_ZN2nn2fs13ReadDirectoryEPlPNS0_14DirectoryEntryENS0_15DirectoryHandleEl"));
        d.close = reinterpret_cast<decltype(d.close)>(Sym("_ZN2nn2fs14CloseDirectoryENS0_15DirectoryHandleE"));
    }
    return d;
}
inline bool DirHas(const char* dir, const char* name, size_t nameLen) {
    Dirs& f = DirFns();
    nn::fs::DirectoryHandle h;
    if (f.open(&h, dir, nn::fs::OpenDirectoryMode_All) != 0) return false;
    static nn::fs::DirectoryEntry e;   // (large: not on a hook's stack)
    bool found = false;
    for (;;) {
        s64 got = 0;
        if (f.read(&got, &e, h, 1) != 0 || got < 1) break;
        if (__builtin_strlen(e.m_Name) != nameLen) continue;
        size_t i = 0;
        while (i < nameLen && (e.m_Name[i] | 0x20) == (name[i] | 0x20)) i++;   // the SD card's names ignore case
        if (i == nameLen) { found = true; break; }
    }
    f.close(h);
    return found;
}
// "mount:/a/b/c.txt": every part is there
inline bool There(const char* path) {
    Dirs& f = DirFns();
    if (!f.open || !f.read || !f.close) return true;
    const char* p = __builtin_strchr(path, '/');
    if (!p) return false;
    char dir[200];
    size_t dl = static_cast<size_t>(p - path) + 1;
    if (dl >= sizeof dir) return false;
    __builtin_memcpy(dir, path, dl); dir[dl] = 0;   // the root, "mount:/"
    for (const char* part = p + 1; *part;) {
        const char* end = __builtin_strchr(part, '/');
        size_t n = end ? static_cast<size_t>(end - part) : __builtin_strlen(part);
        if (!DirHas(dir, part, n)) return false;
        if (dl + n + 2 > sizeof dir) return false;
        if (dir[dl - 1] != '/') dir[dl++] = '/';
        __builtin_memcpy(dir + dl, part, n); dl += n; dir[dl] = 0;
        if (!end) break;
        part = end + 1;
    }
    return true;
}
// a text file into buf (0-terminated, at most cap - 1 bytes); -1 = not there
inline long ReadText(const char* path, char* buf, size_t cap) {
    nn::fs::FileHandle h;
    if (!There(path) || nn::fs::OpenFile(&h, path, nn::fs::OpenMode_Read) != 0) return -1;
    long size = 0; nn::fs::GetFileSize(&size, h);
    if (size > static_cast<long>(cap) - 1) size = static_cast<long>(cap) - 1;
    if (size > 0 && nn::fs::ReadFile(h, 0, buf, static_cast<ulong>(size)) != 0) size = 0;
    nn::fs::CloseFile(h);
    buf[size] = 0;
    return size;
}
// the file's whole content, written in place (created when missing; its folder must be there: MakeDir)
inline bool WriteAt(const char* path, const char* data, size_t n) {
    nn::fs::FileHandle h;
    if (!There(path) && nn::fs::CreateFile(path, 0) != 0) return false;
    if (nn::fs::OpenFile(&h, path, nn::fs::OpenMode_Write) != 0) return false;
    bool ok = nn::fs::SetFileSize(h, static_cast<s64>(n)) == 0;
    ok = ok && nn::fs::WriteFile(h, 0, data, n, nn::fs::WriteOption::CreateOption(nn::fs::WriteOptionFlag_Flush)) == 0;
    nn::fs::FlushFile(h);
    nn::fs::CloseFile(h);
    return ok;
}
inline void MakeDir(const char* dir) { if (!There(dir)) nn::fs::CreateDirectory(dir); }

}  // namespace hsnx
