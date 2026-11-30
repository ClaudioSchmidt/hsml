// The path mapper alone (loader/linux/pe/winfs.cpp): a tree made in a temporary folder, hostile paths, and the claims
// the file shims rest on. Prints one "ok"/"FAIL" line per check and a last line "N checks, M failed"; exit 1 on a failure.
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "../../../loader/linux/pe/winfs.hpp"

static int g_n, g_bad;
static void check(bool c, const char* what) {
  g_n++;
  if (!c) g_bad++;
  printf("%s: %s\n", c ? "ok" : "FAIL", what);
}
static void touch(const std::string& p, const char* text = "x") {
  FILE* f = fopen(p.c_str(), "w");
  if (f) { fputs(text, f); fclose(f); }
}
static bool exists(const std::string& p) { struct stat st; return lstat(p.c_str(), &st) == 0; }

// maps `w`; true with the host path in `out`
static bool M(const std::string& w, std::string& out, uint32_t& err) { return pe::fs_map(w, out, err); }
static bool refused(const std::string& w, uint32_t want) {
  std::string o; uint32_t e = 0;
  return !M(w, o, e) && e == want;
}

int main() {
  std::string base = getenv("TMPDIR") && *getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";   // (check.sh points it at its own folder)
  std::string tmpl = base + "/winfstest.XXXXXX";
  if (!mkdtemp(&tmpl[0])) { puts("FAIL: mkdtemp"); return 1; }
  std::string T = tmpl;
  std::string game = T + "/game", mod = T + "/mods/a", mod2 = T + "/mods/b", out = T + "/outside";
  for (const std::string& d : {T + "/mods", game, mod, mod2, out, mod + "/Sub", mod + "/hsml"}) mkdir(d.c_str(), 0755);
  touch(mod + "/config.ini"); touch(out + "/secret"); touch(game + "/Game.TXT"); touch(mod + "/Sub/Deep.dat");
  symlink(out.c_str(), (mod + "/linkdir").c_str());
  symlink((out + "/secret").c_str(), (mod + "/linkfile").c_str());
  symlink((out + "/new-file").c_str(), (mod + "/dangling").c_str());
  symlink((mod + "/config.ini").c_str(), (mod + "/linkin").c_str());
  std::string rgame = realpath(game.c_str(), nullptr), rmod = realpath(mod.c_str(), nullptr), rout = realpath(out.c_str(), nullptr),
              rmod2 = realpath(mod2.c_str(), nullptr);

  pe::fs_set_game_root(game);
  std::string o; uint32_t e = 0;

  // before a mod folder is a root the mod folder is outside
  check(refused("..\\mods\\a\\config.ini", 5), "a mod folder that is not a root yet is refused");
  pe::fs_add_root(rmod);   // (roots are canonical strings: the loader realpaths a folder once)
  check(M("..\\mods\\a\\Config.INI", o, e) && o == rmod + "/config.ini", "backslashes and case: ..\\mods\\a\\Config.INI is config.ini on disk");
  check(M("game.txt", o, e) && o == rgame + "/Game.TXT", "a relative name is the game folder's, matched without regard to case");
  check(M("..\\mods\\A\\SUB\\deep.DAT", o, e) && o == rmod + "/Sub/Deep.dat", "case-insensitive at every component (the mod folder name too is matched)");
  check(M("..\\mods\\a\\new\\x.ini", o, e) && o == rmod + "/new/x.ini", "a path that does not exist yet maps as given, below the resolved existing part");
  check(M("./..\\game\\.\\Game.TXT", o, e) && o == rgame + "/Game.TXT", "'.' and '..' are folded");
  check(M(rmod + "/config.ini", o, e) && o == rmod + "/config.ini", "an absolute host path inside a root is allowed");

  // hostile paths: each is refused with the Windows error and nothing outside is looked at
  check(refused("..\\..\\x", 5), "..\\..\\x leaves the game folder: access denied");
  check(refused("..\\..\\..\\..\\..\\..\\..\\..\\..\\..\\etc\\passwd", 5), "climbing past the file system root stays outside: access denied");
  check(refused("/etc/passwd", 5), "/etc/passwd: access denied");
  check(refused("\\etc\\passwd", 5), "\\etc\\passwd: access denied");
  check(refused("C:\\Windows\\x", 5), "a drive path: access denied");
  check(refused("c:x", 5), "a drive-relative path: access denied");
  check(refused("\\\\server\\share\\x", 5), "a UNC path: access denied");
  check(refused("\\\\?\\C:\\x", 5), "a \\\\?\\ path: access denied");
  check(refused("\\\\.\\PhysicalDrive0", 5), "a device path: access denied");
  check(refused("//x", 5), "a double slash: access denied");
  check(refused("", 3), "an empty path: path not found");
  check(refused("..\\mods\\a\\linkdir\\secret", 5), "a symlink to a folder outside, then a file in it: access denied");
  check(refused("..\\mods\\a\\linkdir", 5), "the symlink to a folder outside itself: access denied");
  check(refused("..\\mods\\a\\linkfile", 5), "a symlink to a file outside: access denied");
  check(refused("..\\mods\\a\\dangling", 5), "a dangling symlink that would create a file outside: access denied");
  check(refused("..\\mods\\a\\linkdir\\new-dir\\x", 5), "a missing tail below a symlink that leads out: access denied");
  check(M("..\\mods\\a\\linkin", o, e) && o == rmod + "/config.ini", "a symlink that stays inside the roots is followed, and resolved");
  check(M("..\\mods\\a\\linkdir\\..\\config.ini", o, e) && o == rmod + "/config.ini",
        "\"link\\..\" is folded before lookup (the folder that holds the link, as on Windows), not followed out");
  check(!exists(out + "/new-file") && !exists(out + "/new-dir"), "nothing was created outside by any of them");
  check(refused("a*b", 123) && refused("a?b", 123) && refused("a<b", 123) && refused("a>b", 123) && refused("a\"b", 123) && refused("a|b", 123),
        "wildcards and < > \" | are invalid names");
  check(refused("data:stream", 123), "an alternate data stream name is an invalid name");
  check(refused(std::string("a\x01" "b"), 123), "a control character is an invalid name");
  check(refused(std::string(5000, 'a'), 206), "a path over 4095 bytes: name too long");
  { std::string deep; for (int i = 0; i < 1500; i++) deep += "a\\..\\"; deep += "..\\..\\x"; check(refused(deep, 5) || refused(deep, 206), "thousands of ..: refused, no crash"); }

  // the roots are counted
  pe::fs_add_root(rmod2);
  pe::fs_add_root(rmod2);   // (a second DLL of the same folder)
  check(M("..\\mods\\b\\x", o, e), "a second mod folder is a root");
  pe::fs_remove_root(rmod2);
  check(M("..\\mods\\b\\x", o, e), "two DLLs of one folder: after one is given back the folder is still a root");
  pe::fs_remove_root(rmod2);
  check(refused("..\\mods\\b\\x", 5), "after both are given back the folder is outside again (the guard bites)");
  pe::fs_remove_root(rmod2);   // (more removals than adds: harmless)
  pe::fs_add_root("/");
  check(refused("/etc/passwd", 5), "\"/\" is never made a root");
  pe::fs_add_root(T + "/does-not-exist");
  check(refused("..\\does-not-exist\\x", 5), "a folder that does not resolve is not made a root");

  // a root is pinned: the folder renamed away and a symlink put at its name does not redirect an open
  {
    std::string R = rgame + "/pinned";
    mkdir(R.c_str(), 0755);
    pe::fs_add_root(R);
    std::string moved = R + ".moved";
    bool swapped = rename(R.c_str(), moved.c_str()) == 0 && symlink(rout.c_str(), R.c_str()) == 0;
    check(swapped, "pinned root: the folder is renamed away and a symlink to a folder outside put at its name");
    int fd = pe::fs_open(R + "/created.txt", O_WRONLY | O_CREAT | O_EXCL, 0644);
    check(fd >= 0, "pinned root: an open below the swapped name still works (in the folder the root was made from)");
    if (fd >= 0) close(fd);
    check(!exists(rout + "/created.txt"), "pinned root: nothing was created outside through the swapped symlink");
    check(exists(moved + "/created.txt"), "pinned root: the file went into the folder the root was pinned to");
    pe::fs_remove_root(R);
  }
  // removal is by the exact string, not by looking the folder up again: a folder renamed away is still given back
  {
    std::string R = T + "/removable";
    mkdir(R.c_str(), 0755);
    std::string rR = realpath(R.c_str(), nullptr);
    pe::fs_add_root(rR);
    check(M("..\\removable\\x", o, e), "add: a folder outside the game folder becomes a root");
    rename(R.c_str(), (R + ".away").c_str());
    pe::fs_remove_root(rR);
    mkdir(R.c_str(), 0755);
    check(refused("..\\removable\\x", 5), "add, rename the folder away, remove, mkdir at the old name: not mappable (the guard bites)");
  }

  // the walk fallback (no openat2) refuses what openat2 refuses, with the same error: an intermediate symlink gives EACCES
  for (int pass = 0; pass < 2; pass++) {
    if (pass) setenv("HSML_PE_TEST_NO_OPENAT2", "1", 1);
    std::string who = pass ? "walk fallback" : "openat2";
    errno = 0;
    int fd = pe::fs_open(rmod + "/linkdir/secret", O_RDONLY, 0);
    check(fd < 0 && errno == EACCES, (who + ": a symlink to a folder outside in the middle of the path: EACCES").c_str());
    if (fd >= 0) close(fd);
    errno = 0;
    fd = pe::fs_open(rmod + "/linkfile", O_RDONLY, 0);
    check(fd < 0 && errno == EACCES, (who + ": a symlink as the last component: EACCES").c_str());
    if (fd >= 0) close(fd);
    fd = pe::fs_open(rmod + "/Sub/Deep.dat", O_RDONLY, 0);
    check(fd >= 0, (who + ": a plain file below a plain folder opens").c_str());
    if (fd >= 0) close(fd);
  }
  unsetenv("HSML_PE_TEST_NO_OPENAT2");

  // the check after open()
  int fd = open((mod + "/config.ini").c_str(), O_RDONLY);
  check(fd >= 0 && pe::fs_fd_inside(fd), "fs_fd_inside: a file in a root");
  if (fd >= 0) close(fd);
  fd = open((out + "/secret").c_str(), O_RDONLY);
  check(fd >= 0 && !pe::fs_fd_inside(fd), "fs_fd_inside: a file outside the roots is not (the guard bites)");
  if (fd >= 0) close(fd);
  check(!pe::fs_fd_inside(-1) && !pe::fs_fd_inside(99999), "fs_fd_inside: a bad descriptor is not inside");

  // which root a host path is in (the write rule's test): the root itself, below it, a nested root's own tree, never a prefix-sibling
  check(pe::fs_within("/a/mods/m", "/a/mods/m") && pe::fs_within("/a/mods/m/x/y.txt", "/a/mods/m"), "fs_within: the root and what is below it");
  check(!pe::fs_within("/a/mods/m2/x", "/a/mods/m") && !pe::fs_within("/a/mods", "/a/mods/m") && !pe::fs_within("/a/mods/m/x", ""),
        "fs_within: a prefix-sibling, the parent and an empty root are not inside (the guard bites)");
  check(pe::fs_within("/a/mods/m/n/x", "/a/mods/m/n") && !pe::fs_within("/a/mods/m/x", "/a/mods/m/n"),
        "fs_within: a nested root: its own tree is inside it, the outer folder's other files are not");

  printf("%d checks, %d failed\n", g_n, g_bad);
  std::string rm = "rm -rf '" + T + "'";
  if (system(rm.c_str()) != 0) puts("(could not remove the temporary folder)");
  return g_bad ? 1 : 0;
}
