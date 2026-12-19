// HSML core, Linux: the file calls a DLL mod may import, as SysV functions (shims.cpp puts each behind a Win64 thunk). The
// CRT's stdio (fopen, _fseeki64 ...) and KERNEL32's files (CreateFile, ReadFile, WriteFile, the Find calls, file
// attributes). Every path goes through the mapper (winfs.hpp): the game folder and the mod folders, nothing else; a
// refusal is the Windows error (SetLastError) or, for the CRT, errno EACCES. No call here can raise an exception.
// Reads are allowed in the game folder and every loaded mod folder; a write (CreateFile with a write access or a creating or
// truncating disposition, fopen with w, a or +) only in the mod folder of the DLL that made the call, found from the return
// address its call came in with (take_caller, winabi.hpp) and the module registry (pe.hpp). Any other write, and a write
// from a caller that cannot be attributed, is refused: error 5 / errno EACCES.
// A stream and a handle (file or Find) belong to the DLL that opened it: a use from another loaded DLL is refused (errno EBADF /
// error 6, nothing closed or changed). A caller or an owner that cannot be attributed is let through.
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

namespace pe {

// ---- the CRT ----
FILE* sh_fopen(const char* path, const char* mode);
int sh_fclose(FILE* f);
size_t sh_fread(void* buf, size_t size, size_t n, FILE* f);
size_t sh_fwrite(const void* buf, size_t size, size_t n, FILE* f);
char* sh_fgets(char* buf, int n, FILE* f);
int sh_fseeki64(FILE* f, int64_t off, int whence);
int64_t sh_ftelli64(FILE* f);
FILE* sh_wfopen(const uint16_t* path, const uint16_t* mode);
int sh_fflush(FILE* f);
int sh_fputc(int c, FILE* f);
int sh_fputs(const char* s, FILE* f);
int sh_fseek(FILE* f, int32_t off, int32_t whence);
int32_t sh_ftell(FILE* f);
void sh_lock_file(FILE* f);
void sh_unlock_file(FILE* f);
uint32_t sh_fputwc(uint16_t wc, FILE* f);
bool sh_stream_write(FILE* f, const void* p, size_t n, uint64_t caller);   // false: not a stream of ours, another mod's (or short)

// ---- KERNEL32 ----
uint64_t sh_create_file_w(const uint16_t* name, uint32_t access, uint32_t share, void* sa, uint32_t disposition, uint32_t flags, void* tmpl);
uint64_t sh_create_file_a(const char* name, uint32_t access, uint32_t share, void* sa, uint32_t disposition, uint32_t flags, void* tmpl);
uint32_t sh_read_file(void* h, void* buf, uint32_t n, uint32_t* got, void* overlapped);
uint32_t sh_write_file(void* h, const void* buf, uint32_t n, uint32_t* put, void* overlapped);
uint64_t sh_find_first_file_w(const uint16_t* pattern, void* data);
uint64_t sh_find_first_file_a(const char* pattern, void* data);
uint32_t sh_find_next_file_w(void* h, void* data);
uint32_t sh_find_next_file_a(void* h, void* data);
uint32_t sh_find_close(void* h);
uint32_t sh_get_file_attributes_w(const uint16_t* name);
uint32_t sh_get_file_attributes_a(const char* name);

// One slot of the cap (1024) that file handles, Find handles, CRT streams and file mappings (shims.cpp) share. False: the cap
// is reached. slot_release gives one back.
bool slot_reserve();
void slot_release();

// Closes and drops every stream and handle (file and Find) that the module with this base opened. Called when a DLL's load is
// refused, before its image is unmapped (its base can then be given to the next DLL, which must not inherit them). Takes g_mu;
// the caller must not hold it, except that a g_mu left held on this thread by a shim that faulted in DllMain (the crash guard's
// jump skips its unlock) is released first. Returns "" when there was nothing, else a note for the load-failure text ("; it had
// left N stream(s) and M file or Find handle(s) open: closed", and/or "; a file call of it faulted with the file table locked:
// released"): the log's own Say is silent until the first HsmlInit has run, and this can be the first load.
std::string files_forget_owner(uint64_t base);

// CloseHandle for a handle of this file: true when h is one (then `ok` is CloseHandle's result and the error is set).
// `caller` is the return address take_caller gave (0: unknown).
bool file_close_handle(void* h, uint32_t& ok, uint64_t caller);

}  // namespace pe
