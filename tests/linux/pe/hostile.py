# Writes the hostile DLLs of test-pe: one byte-patched copy of a good test DLL per case, and cases.tsv (case name, TAB,
# the exact refusal text, or "notmod" for a DLL that maps but has no usable HsmlInit export).
#   python3 -I hostile.py <bad.dll> <out folder>
# Every case changes one thing; the rest of the file stays valid, so the refusal that comes back is that case's own.
import os, struct, sys

src, out = sys.argv[1], sys.argv[2]
orig = open(src, 'rb').read()
os.makedirs(out, exist_ok=True)
cases = []


def rup(v, a=4096):
    return (v + a - 1) // a * a


class Dll:
    def __init__(self):
        self.d = bytearray(orig)
        self.L = struct.unpack_from('<I', self.d, 60)[0]
        self.O = self.L + 24
        self.ns = struct.unpack_from('<H', self.d, self.L + 6)[0]
        self.so = struct.unpack_from('<H', self.d, self.L + 20)[0]
        self.soi = self.u32(self.O + 56)

    def u32(self, o): return struct.unpack_from('<I', self.d, o)[0]
    def p32(self, o, v): struct.pack_into('<I', self.d, o, v & 0xffffffff)
    def p64(self, o, v): struct.pack_into('<Q', self.d, o, v)
    def p16(self, o, v): struct.pack_into('<H', self.d, o, v)
    def sec(self, i): return self.O + self.so + 40 * i       # file offset of section header i (0 .text ... 5 .reloc)
    def dirent(self, i): return self.O + 112 + 8 * i
    def off(self, rva):
        for i in range(self.ns):
            s = self.sec(i)
            vs, va, rs, rp = struct.unpack_from('<IIII', self.d, s + 8)
            if va <= rva < va + max(vs, rs): return rp + rva - va
        raise SystemExit('rva 0x%x not in a section' % rva)
    def setsoi(self, v):
        self.p32(self.O + 56, v); self.soi = v

    def grow(self, size):
        """Extends the last section (.reloc) behind its first page: returns the RVA of `size` fresh bytes (zero, page
        padded; the image ends at the end of that area), SizeOfImage grown to match, and the file cut after the section."""
        s = self.sec(5)
        va, rp = self.u32(s + 12), self.u32(s + 20)
        area = rup(size)
        del self.d[rp + 512:]                       # (the section's own 512 bytes of raw data stay)
        self.d += bytes(0x1000 - 512) + bytes(area)
        self.p32(s + 8, 0x1000 + area); self.p32(s + 16, 0x1000 + area)
        self.setsoi(va + 0x1000 + area)
        return va + 0x1000, area

    def put(self, rva, data):
        o = self.off(rva); self.d[o:o + len(data)] = data


def add(name, text, fn):
    x = Dll()
    r = fn(x)
    data = r if isinstance(r, (bytes, bytearray)) else x.d
    assert '/' not in name and name[0] not in '_-.'
    open(os.path.join(out, name + '.dll'), 'wb').write(bytes(data))
    cases.append((name, text))


# ---- the headers -----------------------------------------------------------------------------------------------------
add('nomz', 'missing MZ signature', lambda x: x.d.__setitem__(slice(0, 2), b'XX'))
add('machine', 'not an x86-64 PE (machine type)', lambda x: x.p16(x.L + 4, 0x014c))
add('nopesig', 'missing PE signature', lambda x: x.d.__setitem__(slice(x.L, x.L + 2), b'PX'))
add('lf_small', 'e_lfanew outside the file', lambda x: x.p32(60, 32))
add('lf_edge', 'e_lfanew outside the file', lambda x: x.p32(60, len(x.d) - 10))
add('lf_wrap', 'e_lfanew outside the file', lambda x: x.p32(60, 0xfffffff0))
add('cut_coff', 'e_lfanew outside the file', lambda x: x.d[:x.L + 20])
add('notdll', 'not a DLL', lambda x: x.p16(x.L + 22, 0x0022))
add('nsec0', 'no sections', lambda x: x.p16(x.L + 6, 0))
add('nsec97', 'too many sections', lambda x: x.p16(x.L + 6, 97))
add('opt_small', 'optional header outside the file', lambda x: x.p16(x.L + 20, 100))
add('opt_big', 'optional header outside the file', lambda x: x.p16(x.L + 20, 0xffff))
add('cut_opt', 'optional header outside the file', lambda x: x.d[:x.O + 50])
add('pe32', 'not PE32+ (optional header magic)', lambda x: x.p16(x.O, 0x10b))
add('salign_odd', 'bad SectionAlignment', lambda x: x.p32(x.O + 32, 0x1800))
add('salign_small', 'bad SectionAlignment', lambda x: x.p32(x.O + 32, 0x200))
add('salign_zero', 'bad SectionAlignment', lambda x: x.p32(x.O + 32, 0))
add('falign', 'bad FileAlignment', lambda x: x.p32(x.O + 36, 100))
add('soi_zero', 'SizeOfImage is zero', lambda x: x.setsoi(0))
add('soi_cap', 'SizeOfImage over the 64 MB cap', lambda x: x.setsoi(64 * 1024 * 1024 + 4096))
add('soi_4g', 'SizeOfImage over the 64 MB cap', lambda x: x.setsoi(0xfffff000))
add('soi_unal', 'SizeOfImage not a multiple of SectionAlignment', lambda x: x.setsoi(x.soi + 1))
add('base_unal', 'ImageBase not 64 KB aligned', lambda x: x.p64(x.O + 24, 0x10001000))
add('base_high', 'ImageBase outside user space', lambda x: x.p64(x.O + 24, 0x7fffffff0000))
add('base_top', 'ImageBase outside user space', lambda x: x.p64(x.O + 24, 0xffffffffffff0000))
add('ndirs17', 'too many data directories', lambda x: x.p32(x.O + 108, 17))
add('ndirs_huge', 'too many data directories', lambda x: x.p32(x.O + 108, 0xffffffff))
add('dirs_out', 'data directories outside optional header', lambda x: x.p16(x.L + 20, 120))
add('cut_table', 'section table outside the file', lambda x: x.d[:x.O + 240 + 80])
add('soh_small', 'SizeOfHeaders inconsistent with the file', lambda x: x.p32(x.O + 60, 16))
add('soh_big', 'SizeOfHeaders inconsistent with the file', lambda x: x.p32(x.O + 60, 0x100000))
add('cut_hdrs', 'SizeOfHeaders inconsistent with the file', lambda x: x.d[:1000])
add('entry_out', 'entry point outside the image', lambda x: x.p32(x.O + 16, x.soi))
add('entry_wrap', 'entry point outside the image', lambda x: x.p32(x.O + 16, 0xffffffff))
add('entry_data', 'entry point not in an executable section', lambda x: x.p32(x.O + 16, 0x3000))
add('entry_gap', 'entry point not in an executable section', lambda x: x.p32(x.O + 16, 0x1000 + 912))

# ---- the sections (0 .text, 1 .data, 2 .rdata, 3 .edata, 4 .idata, 5 .reloc) --------------------------------------------
add('sec_unal', 'section VirtualAddress not aligned', lambda x: x.p32(x.sec(0) + 12, 0x1001))
add('sec_hdr', 'section overlaps the headers', lambda x: x.p32(x.sec(0) + 12, 0))
add('sec_out', 'section VirtualAddress outside the image', lambda x: x.p32(x.sec(5) + 12, x.soi))
add('sec_vwrap', 'section VirtualSize runs past the image', lambda x: x.p32(x.sec(5) + 8, 0xffffffff))
add('sec_vawrap', 'section VirtualAddress outside the image', lambda x: x.p32(x.sec(5) + 12, 0xfffff000))
add('sec_rawwrap', 'section SizeOfRawData (VirtualSize 0) runs past the image', lambda x: (x.p32(x.sec(5) + 8, 0), x.p32(x.sec(5) + 16, 0xffffffff)))
add('sec_raw_end', 'section raw data beyond the file', lambda x: x.p32(x.sec(0) + 20, len(x.d) - 4))
add('sec_raw_wrap', 'section raw data beyond the file', lambda x: x.p32(x.sec(0) + 20, 0xffffff00))
add('cut_raw', 'section raw data beyond the file', lambda x: x.d[:3000])
add('sec_same', 'overlapping sections', lambda x: x.p32(x.sec(2) + 12, 0x2000))
add('sec_long', 'overlapping sections', lambda x: x.p32(x.sec(0) + 8, 0x3000))

# ---- the data directories --------------------------------------------------------------------------------------------
add('exp_oob', 'export directory outside the image', lambda x: (x.p32(x.dirent(0), 0xfffffff0), x.p32(x.dirent(0) + 4, 0x100)))
add('exp_size', 'export directory outside the image', lambda x: x.p32(x.dirent(0) + 4, 0xffffffff))
add('imp_size_wrap', 'import directory outside the image', lambda x: x.p32(x.dirent(1) + 4, 0xffffffff))
add('imp_rva_wrap', 'import directory outside the image', lambda x: x.p32(x.dirent(1), 0xfffffff0))
add('imp_size0', 'import directory has zero size', lambda x: x.p32(x.dirent(1) + 4, 0))
add('rel_rva_out', 'relocation directory outside the image', lambda x: x.p32(x.dirent(5), x.soi))
add('rel_size_wrap', 'relocation directory outside the image', lambda x: x.p32(x.dirent(5) + 4, 0xffffffff))


def tls(x, **kw):
    """A TLS directory (40 bytes, data directory 9) in a fresh area at the end of the image, with its VAs unrelocated
    (ImageBase + RVA, no base relocation entries for them): 64 bytes of template at +0x100, a callback list at +0x200
    (one callback: the DLL's own entry point, whose DllMain signature fits), the index in .data+0xc (padding of bad.dll, past its pointer and its value).
    kw overrides: s e i c (the four VA fields), zf, ch, drva, dsize, area (the size of the fresh area), cbs (a list of
    VAs written as the callback list, no NUL unless it ends with 0). Returns (rva of the area, size of the area)."""
    ib = 0x10000000
    rva, area = x.grow(kw.get('area', 4096))
    ent = x.u32(x.O + 16)
    d = dict(s=ib + rva + 0x100, e=ib + rva + 0x140, i=ib + 0x200c, c=ib + rva + 0x200, zf=0, ch=0)
    d.update({k: v for k, v in kw.items() if k in d})
    cbs = kw.get('cbs', [ib + ent, 0])
    for n, v in enumerate(cbs): x.put(rva + 0x200 + 8 * n, struct.pack('<Q', v))
    x.put(rva, struct.pack('<QQQQII', d['s'], d['e'], d['i'], d['c'], d['zf'], d['ch']))
    drva = kw.get('drva', rva)
    x.p32(x.dirent(9), rva + area - 20 if drva == 'end' else drva); x.p32(x.dirent(9) + 4, kw.get('dsize', 40))
    return rva, area

IB = 0x10000000
add('tls_out', 'TLS directory outside the image', lambda x: (x.p32(x.dirent(9), 0xfffffff0), x.p32(x.dirent(9) + 4, 0xffffffff)))
add('tls_size', 'TLS directory outside the image', lambda x: x.p32(x.dirent(9) + 4, 0x28))   # (RVA 0: the headers)
add('tls_small', 'TLS directory outside the image', lambda x: tls(x, dsize=0x10))
add('tls_dir_end', 'TLS directory outside the image', lambda x: tls(x, drva='end'))   # (its last 20 bytes lie past the image)
add('tls_data_out', 'TLS data outside the image', lambda x: tls(x, e=IB + 0x1000000))
add('tls_data_start_end', 'TLS data outside the image', lambda x: tls(x, s=IB + x.soi + 0x1000, e=IB + x.soi + 0x1000))   # (a start pointer one past the grown image)
add('tls_data_below', 'TLS data outside the image', lambda x: tls(x, s=IB - 0x1000))
add('tls_data_wrap', 'TLS data outside the image', lambda x: tls(x, e=0xffffffffffffffff))
add('tls_end_before', 'TLS data ends before it starts', lambda x: tls(x, s=IB + 0x7140, e=IB + 0x7100))
add('tls_zf_big', 'thread-local data is too large', lambda x: tls(x, zf=0x200000))
add('tls_zf_max', 'thread-local data is too large', lambda x: tls(x, zf=0xffffffff))
add('tls_zf_nodata', 'thread-local data is too large', lambda x: tls(x, s=0, e=0, zf=0x100001))   # (no template at all, only a zero fill)
add('tls_zf_edge', 'thread-local data is too large', lambda x: tls(x, zf=0x100000 - 0x40 + 1))   # (64 + zf = 1 MiB + 1)
add('tls_data_big', 'thread-local data is too large', lambda x: tls(x, area=0x200000 + 0x1000, e=IB + 0x7100 + 0x200000))
add('tls_data_unsec', 'TLS data outside the sections', lambda x: tls(x, s=IB + 0x10, e=IB + 0x50))
add('tls_data_span', 'TLS data outside the sections', lambda x: tls(x, s=IB + 0x2008, e=IB + 0x3008))   # (.data into .rdata)
add('tls_align', 'bad TLS alignment', lambda x: tls(x, ch=15 << 20))
add('tls_idx_out', 'TLS index outside the writable sections', lambda x: tls(x, i=IB + 0x1000000))
add('tls_idx_ro', 'TLS index outside the writable sections', lambda x: tls(x, i=IB + 0x1000))
add('tls_idx_edge', 'TLS index outside the writable sections', lambda x: tls(x, i=IB + 0x3000 - 2))   # (4 bytes across the end of .data)
add('tls_idx_none', 'TLS directory without an index field', lambda x: tls(x, i=0))
add('tls_cb_out', 'TLS callback list outside the image', lambda x: tls(x, c=IB + 0x1000000))
add('tls_cb_many', 'too many TLS callbacks', lambda x: tls(x, cbs=[IB + x.u32(x.O + 16)] * 17 + [0]))
add('tls_cb_data', 'TLS callback outside the code sections', lambda x: tls(x, cbs=[IB + 0x2000, 0]))
add('tls_cb_wrap', 'TLS callback outside the code sections', lambda x: tls(x, cbs=[0xffffffffffffffff, 0]))


def tls_cb_unterm(x):                   # 8 valid callbacks in the last 64 bytes of the image, no NUL after them
    rva, area = tls(x)
    ent = IB + x.u32(x.O + 16)
    at = rva + area - 64
    for n in range(8): x.put(at + 8 * n, struct.pack('<Q', ent))
    x.put(rva + 0x18, struct.pack('<Q', IB + at))


add('tls_cb_unterm', 'TLS callback list outside the image', tls_cb_unterm)
add('delay', 'delay-load imports are not supported', lambda x: (x.p32(x.dirent(13), 0x1000), x.p32(x.dirent(13) + 4, 8)))
add('clr', 'managed (CLR) images are not supported', lambda x: (x.p32(x.dirent(14), 0x1000), x.p32(x.dirent(14) + 4, 8)))
add('ndirs0', 'image has no relocations and was not loaded at its ImageBase', lambda x: x.p32(x.O + 108, 0))

# ---- relocations (the one block at .reloc: page, size, then 16-bit entries) -----------------------------------------------
R = 0x6000
add('rel_none', 'image has no relocations and was not loaded at its ImageBase', lambda x: (x.p32(x.dirent(5), 0), x.p32(x.dirent(5) + 4, 0)))
add('rel_hdr', 'relocation block header overruns the directory', lambda x: x.p32(x.dirent(5) + 4, 4))
add('rel_bsz_small', 'relocation block size invalid or overruns the directory', lambda x: x.p32(x.off(R) + 4, 4))
add('rel_bsz_odd', 'relocation block size invalid or overruns the directory', lambda x: x.p32(x.off(R) + 4, 10))
add('rel_bsz_big', 'relocation block size invalid or overruns the directory', lambda x: x.p32(x.off(R) + 4, 0x1000))
add('rel_bsz_wrap', 'relocation block size invalid or overruns the directory', lambda x: x.p32(x.off(R) + 4, 0xfffffffc))
add('rel_page', 'relocation page RVA not page aligned', lambda x: x.p32(x.off(R), 0x1001))
add('rel_fix_edge', 'relocation target outside the image', lambda x: (x.p32(x.off(R), x.soi - 4096), x.p16(x.off(R) + 8, 0xaffc)))
add('rel_fix_wrap', 'relocation target outside the image', lambda x: (x.p32(x.off(R), 0xfffff000), x.p16(x.off(R) + 8, 0xaffc)))
add('rel_type', 'unsupported relocation type (only DIR64)', lambda x: x.p16(x.off(R) + 8, 0x3000 | (struct.unpack_from('<H', x.d, x.off(R) + 8)[0] & 0xfff)))


def rel_many(x):
    n = 1100000                                       # entries: over kMaxRelocs (1 << 20), all valid fixups of page 0
    rva, area = x.grow(8 + 2 * n)
    x.put(rva, struct.pack('<II', 0, 8 + 2 * n) + struct.pack('<H', 0xa000) * n)
    x.p32(x.dirent(5), rva); x.p32(x.dirent(5) + 4, 8 + 2 * n)


add('rel_many', 'too many relocations', rel_many)

# ---- imports (one descriptor at .idata: OFT, time, fwd, name, FT; 2 thunks) -----------------------------------------------
IDIR = 20480


def idesc(x): return x.off(IDIR)
def thunk0(x): return x.off(x.u32(idesc(x)))


add('imp_noname', 'import descriptor with a missing name or IAT', lambda x: x.p32(idesc(x) + 12, 0))
add('imp_noiat', 'import descriptor with a missing name or IAT', lambda x: x.p32(idesc(x) + 16, 0))
add('imp_name_oob', 'import DLL name RVA out of range or unterminated', lambda x: x.p32(idesc(x) + 12, 0xfffffff0))
add('imp_oft_oob', 'import lookup table outside the image', lambda x: x.p32(idesc(x), x.soi - 4))
add('imp_ft_oob', 'import address table outside the image', lambda x: x.p32(idesc(x) + 16, x.soi - 4))
add('imp_thunk_big', 'import name RVA out of range', lambda x: x.p64(thunk0(x), 0x80000000))
add('imp_thunk_oob', 'import hint/name RVA out of range', lambda x: x.p64(thunk0(x), x.soi - 1))
add('imp_ord_res', 'ordinal import with reserved bits set', lambda x: x.p64(thunk0(x), (1 << 63) | (1 << 32) | 5))
add('imp_ord_0', 'ordinal import with ordinal 0', lambda x: x.p64(thunk0(x), 1 << 63))


def blob_at_end(x, content, point):
    """content at the very end of the image (nothing after it, no NUL unless it has one); point(rva_of_content) patches"""
    rva, area = x.grow(len(content))
    at = rva + area - len(content)
    x.put(at, content)
    point(at)


def name_in_dll(x, content): blob_at_end(x, content, lambda at: x.p32(idesc(x) + 12, at))
def name_in_thunk(x, content): blob_at_end(x, content, lambda at: x.p64(thunk0(x), at))   # (2 bytes of hint, then the name)


add('imp_dll_unterm', 'import DLL name RVA out of range or unterminated', lambda x: name_in_dll(x, b'A' * 64))
add('imp_dll_long', 'import DLL name RVA out of range or unterminated', lambda x: name_in_dll(x, b'B' * 300 + b'\0' + b'C' * 8))
add('imp_dll_ctrl', 'import DLL name RVA out of range or unterminated', lambda x: name_in_dll(x, b'KERNEL\x01\x02.dll\0'))
add('imp_dll_empty', 'import DLL name RVA out of range or unterminated', lambda x: name_in_dll(x, b'\0\0\0\0'))
add('imp_fn_unterm', 'import name out of range, empty, unterminated or not printable', lambda x: name_in_thunk(x, b'HH' + b'A' * 64))
add('imp_fn_long', 'import name out of range, empty, unterminated or not printable', lambda x: name_in_thunk(x, b'HH' + b'B' * 300 + b'\0'))
add('imp_fn_ctrl', 'import name out of range, empty, unterminated or not printable', lambda x: name_in_thunk(x, b'HHGet\x07Err\0'))
add('imp_fn_empty', 'import name out of range, empty, unterminated or not printable', lambda x: name_in_thunk(x, b'HH\0\0\0\0'))


def desc_unterminated(x):                              # valid descriptors up to the last byte of the image, no terminator
    d = bytes(x.d[idesc(x):idesc(x) + 20])
    rva, area = x.grow(4000)
    x.put(rva + area - 4000, d * 200)
    x.p32(x.dirent(1), rva + area - 4000); x.p32(x.dirent(1) + 4, 4000)


def desc_many(x):                                       # 1025 valid descriptors (kMaxDescriptors is 1024)
    d = bytes(x.d[idesc(x):idesc(x) + 20])
    rva, area = x.grow(1025 * 20 + 20)
    x.put(rva, d * 1025)
    x.p32(x.dirent(1), rva); x.p32(x.dirent(1) + 4, 1025 * 20 + 20)


def tables(x, nthunks, ndesc):                          # ndesc descriptors that share one lookup table and one IAT of nthunks
    hn = x.u32(thunk0(x)); name = x.u32(idesc(x) + 12)
    rva, area = x.grow((nthunks + 1) * 16 + (ndesc + 1) * 20)
    look, iat, dirs = rva, rva + (nthunks + 1) * 8, rva + (nthunks + 1) * 16
    x.put(look, struct.pack('<Q', hn) * nthunks)
    x.put(dirs, struct.pack('<IIIII', look, 0, 0, name, iat) * ndesc)
    x.p32(x.dirent(1), dirs); x.p32(x.dirent(1) + 4, (ndesc + 1) * 20)


add('imp_desc_end', 'import descriptor outside the image', desc_unterminated)
add('imp_desc_many', 'too many import descriptors', desc_many)
add('imp_thunk_many', 'too many thunks in one import descriptor', lambda x: tables(x, 4097, 1))
add('imp_many', 'too many imports', lambda x: tables(x, 4000, 5))

# ---- the export table ------------------------------------------------------------------------------------------------------
# A table that cannot be used is refused when the image is mapped (so before any DllMain); a well-formed one without a
# HsmlInit name, or with a forwarder for it, maps and the DLL is then "notmod" (the one text for that, same as a .so).
EDIR = 16384
def ed(x, o): return x.off(EDIR) + o
def names(x): return [x.off(x.u32(ed(x, 32))) + 4 * i for i in range(x.u32(ed(x, 24)))]
def ords(x): return [x.off(x.u32(ed(x, 36))) + 2 * i for i in range(x.u32(ed(x, 24)))]


add('exp_dir_small', 'export directory too small or outside the image', lambda x: x.p32(x.dirent(0) + 4, 20))
add('exp_names_oob', 'export name table outside the image', lambda x: x.p32(ed(x, 32), 0xfffffff0))
add('exp_ord_oob', 'export ordinal table outside the image', lambda x: x.p32(ed(x, 36), 0xfffffff0))
add('exp_fun_oob', 'export function table outside the image', lambda x: x.p32(ed(x, 28), 0xfffffff0))
add('exp_nnames', 'too many exports', lambda x: x.p32(ed(x, 24), 0xffffffff))
add('exp_nfun', 'too many exports', lambda x: x.p32(ed(x, 20), 0xffffffff))
add('exp_name_out', 'export name outside the image', lambda x: [x.p32(o, 0x7ffff000) for o in names(x)])
add('exp_name_end', 'export name outside the image', lambda x: [x.p32(o, x.soi) for o in names(x)])   # one past the last byte
add('exp_ord_past', 'export ordinal past NumberOfFunctions', lambda x: x.p16(ords(x)[0], x.u32(ed(x, 20))))   # == nfun
add('exp_ord_ffff', 'export ordinal past NumberOfFunctions', lambda x: [x.p16(o, 0xffff) for o in ords(x)])


def exp_rva(x, v):
    fun = x.u32(ed(x, 28))
    for i in range(x.u32(ed(x, 20))): x.p32(x.off(fun) + 4 * i, v)


add('exp_rva_out', 'export function RVA outside the image', lambda x: exp_rva(x, 0x7ffff000))
add('exp_rva_end', 'export function RVA outside the image', lambda x: exp_rva(x, x.soi))
add('exp_rva_fwd', 'notmod', lambda x: exp_rva(x, EDIR + 8))      # inside the export directory: a forwarder string, well formed


def exp_tiny_end(x):                    # a 40-byte directory in the very last bytes of the image, empty tables: well formed
    rva, area = x.grow(64)
    at = rva + area - 40
    x.put(at, struct.pack('<IIHHIIIIIII', 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0)[:40])
    x.p32(x.dirent(0), at); x.p32(x.dirent(0) + 4, 40)


def exp_tiny_end_names(x):              # the same, claiming one name whose tables lie past the image
    rva, area = x.grow(64)
    at = rva + area - 40
    x.put(at, struct.pack('<IIHHIIIIIII', 0, 0, 0, 0, 0, 1, 1, 1, rva + area, rva + area, rva + area)[:40])
    x.p32(x.dirent(0), at); x.p32(x.dirent(0) + 4, 40)


def exp_dir_last8(x):                   # an 8-byte export directory in the last 8 bytes of the image: its fields lie past the end
    rva, area = x.grow(64)
    at = rva + area - 8
    x.p32(x.dirent(0), at); x.p32(x.dirent(0) + 4, 8)


def exp_ord_at_end(x):                  # a well formed table whose only function slot is the last 4 bytes; the ordinal says 1
    rva, area = x.grow(128)
    end = rva + area
    d, nm, nam, ordt, fun = end - 100, end - 60, end - 24, end - 16, end - 4
    x.put(nm, b'HsmlInit\0')
    x.put(d, struct.pack('<IIHHIIIIIII', 0, 0, 0, 0, 0, 1, 1, 1, fun, nam, ordt))
    x.put(nam, struct.pack('<I', nm)); x.put(ordt, struct.pack('<H', 1)); x.put(fun, struct.pack('<I', 0x1000))
    x.p32(x.dirent(0), d); x.p32(x.dirent(0) + 4, 40)


add('exp_dir_last8', 'export directory too small or outside the image', exp_dir_last8)
add('exp_ord_at_end', 'export ordinal past NumberOfFunctions', exp_ord_at_end)
add('exp_tiny_end', 'notmod', exp_tiny_end)
add('exp_tiny_end_tabs', 'export name table outside the image', exp_tiny_end_names)
add('exp_name_last', 'notmod', lambda x: blob_at_end(x, b'H', lambda at: [x.p32(o, at) for o in names(x)]))   # unterminated: no match

# the same directory made valid, for the loader to take (not cases of cases.tsv, which are all refusals): a DLL with a
# well formed TLS directory the loader must not refuse, VAs left at ImageBase + RVA as no base relocation names them
# (the other half of the VA rule: a mutation that always read them as relocated would refuse these)
for name, cbs in (('tlsok', None), ('tlsok16', 16)):
    x = Dll()
    ent = IB + x.u32(x.O + 16)
    tls(x, **({} if cbs is None else {'cbs': [ent] * cbs + [0]}))
    open(os.path.join(out, name + '.dll'), 'wb').write(bytes(x.d))

x = Dll()                               # an end pointer one past the last byte of the image is valid (it is inclusive)
tls(x, s=IB + x.soi + 0x1000 - 64, e=IB + x.soi + 0x1000)   # (the area tls() adds is one page)
open(os.path.join(out, 'tlsend.dll'), 'wb').write(bytes(x.d))

with open(os.path.join(out, 'cases.tsv'), 'w') as f:
    for n, t in cases: f.write('%s\t%s\n' % (n, t))
print(len(cases), 'hostile DLLs')
