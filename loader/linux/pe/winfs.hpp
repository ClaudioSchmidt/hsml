// HSML core, Linux: the path mapper of the PE back end. A DLL mod hands the file shims (files.cpp) Windows path strings;
// this turns one into a host path, or refuses it. A mod may touch the game folder (the folder of the running exe) and
// the folders of the mods that are loaded (a mod's folder is the grandparent of its DLL: mods/<name>/hsml/<x>.dll), and
// nothing else. Nothing here opens or creates anything: a refused path never reaches the file system beyond lstat,
// readdir and realpath of folders inside the roots' reach.
#pragma once
#include <cstdint>
#include <string>

namespace pe {

// A mod folder becomes a root. The string must already be canonical (realpath'd by the caller, once): it is not resolved
// again here. The folder is opened once, with O_PATH|O_DIRECTORY|O_NOFOLLOW, and that descriptor is held: every later open
// is relative to it, so renaming the folder or putting a symlink at its name afterwards changes nothing. "/", a relative
// string, and a folder that cannot be opened are not made roots. Counted: two DLLs of one folder add it twice, and it stays
// a root until both are given back. Removal is by the same exact string.
void fs_add_root(const std::string& canonical_dir);
void fs_remove_root(const std::string& canonical_dir);
// True when the host path is the folder `root` (canonical) or below it, by string (the write rule of the file shims).
bool fs_within(const std::string& host, const std::string& root);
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

// Opens a path fs_map gave, confined: relative to a descriptor of the root that holds it, with nothing allowed to lead out
// (openat2 RESOLVE_BENEATH|RESOLVE_NO_MAGICLINKS; where the kernel has no openat2, the components are walked with
// openat(O_NOFOLLOW|O_DIRECTORY) and the last one is opened with O_NOFOLLOW; never a plain open). The walk is stricter than
// openat2: it refuses every symlink on the way, also one that stays inside the root, and every ".." (fs_map has folded them
// already), always with EACCES; it fails closed, and that is accepted. So a symlink swapped in after
// fs_map can neither read nor create anything outside. -1 with errno: EACCES for a path that leads out (or is no longer in a
// root), else open's own.
int fs_open(const std::string& host, int flags, unsigned mode);

}  // namespace pe
