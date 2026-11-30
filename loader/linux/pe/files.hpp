// HSML core, Linux: the file calls a DLL mod may import, as SysV functions (shims.cpp puts each behind a Win64 thunk). The
// CRT's stdio (fopen, _fseeki64 ...) and KERNEL32's files (CreateFile, ReadFile, WriteFile, the Find calls, file
// attributes). Every path goes through the mapper (winfs.hpp): the game folder and the mod folders, nothing else; a
// refusal is the Windows error (SetLastError) or, for the CRT, errno EACCES. No call here can raise an exception.
#pragma once
#include <cstdint>
#include <cstdio>

namespace pe {

// ---- the CRT ----
FILE* sh_fopen(const char* path, const char* mode);
int sh_fclose(FILE* f);
size_t sh_fread(void* buf, size_t size, size_t n, FILE* f);
char* sh_fgets(char* buf, int n, FILE* f);
int sh_fseeki64(FILE* f, int64_t off, int whence);
int64_t sh_ftelli64(FILE* f);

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

// CloseHandle for a handle of this file: true when h is one (then `ok` is CloseHandle's result and the error is set).
bool file_close_handle(void* h, uint32_t& ok);

}  // namespace pe
