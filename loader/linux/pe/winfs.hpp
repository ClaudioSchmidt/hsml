// HSML core, Linux: the path mapper of the PE back end. A DLL mod hands the file shims (files.cpp) Windows path strings;
// this turns one into a host path, or refuses it. A mod may touch the game folder (the folder of the running exe) and
// the folders of the mods that are loaded (a mod's folder is the grandparent of its DLL: mods/<name>/hsml/<x>.dll), and
// nothing else. Nothing here opens or creates anything: a refused path never reaches the file system beyond lstat,
// readdir and realpath of folders inside the roots' reach.
#pragma once
#include <cstdint>
#include <string>

namespace pe {

// A mod folder becomes a root (canonicalised with realpath; a folder that does not resolve, or "/", is not made one).
// Counted: two DLLs of one mod folder add it twice, and it stays a root until both are given back.
void fs_add_root(const std::string& dir);
void fs_remove_root(const std::string& dir);
// The game folder: the folder of /proc/self/exe, read at the first use. The setter is for tests.
void fs_set_game_root(const std::string& dir);

// Maps a Windows path to a host path. '\' is '/'; a relative path is relative to the game folder; "." and ".." are
// folded in the string first (as Windows does), each component is then matched exactly, else without regard to case;
// the deepest part that exists is resolved with realpath (so a symlink cannot lead out) and must lie inside a root;
// the part that does not exist yet is appended as given (it holds no ".."). Refused (false): an empty path, a drive path
// ("C:\..."), a UNC or "\\?\" path, characters Windows does not allow in a name (<>"|:*? and control characters), a path
// longer than 4095 bytes, a path outside the roots, a symlink that does not resolve. `err` is then the Windows error
// (5 access denied, 3 path not found, 123 invalid name, 206 name too long); `why` is the reason for the log.
bool fs_map(const std::string& win, std::string& out, uint32_t& err, const char** why = nullptr);

// True when the open descriptor refers to a file inside a root (read back from /proc/self/fd): the check after open()
// that closes the window between fs_map and the open (a symlink swapped in between).
bool fs_fd_inside(int fd);

}  // namespace pe
