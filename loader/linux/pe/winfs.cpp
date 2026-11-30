// HSML core, Linux: the path mapper (winfs.hpp).
#include "winfs.hpp"

#include <dirent.h>
#include <limits.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

namespace pe {
namespace {

constexpr size_t kMaxPath = 4095;

std::mutex g_mu;
std::string g_game;                    // the game folder (realpath), "" until known
bool g_gameSet = false;
std::map<std::string, int> g_mods;     // mod folder (realpath) -> how many DLLs hold it

std::string real(const std::string& p) {
  char buf[PATH_MAX];
  return realpath(p.c_str(), buf) ? std::string(buf) : std::string();
}

bool inside(const std::string& path, const std::string& root) {
  if (path == root) return true;
  return path.size() > root.size() && path.compare(0, root.size(), root) == 0 && path[root.size()] == '/';
}

// The roots now: the game folder first (read from /proc/self/exe the first time), then the mod folders.
std::vector<std::string> roots_now() {
  std::lock_guard<std::mutex> g(g_mu);
  if (!g_gameSet) {
    char buf[PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n > 0) {
      buf[n] = 0;
      std::string exe = buf;
      size_t k = exe.rfind('/');
      std::string dir = k == std::string::npos ? std::string(".") : (k == 0 ? std::string("/") : exe.substr(0, k));
      g_game = real(dir);
    }
    g_gameSet = true;
  }
  std::vector<std::string> r;
  if (!g_game.empty() && g_game != "/") r.push_back(g_game);
  for (auto& m : g_mods) r.push_back(m.first);
  return r;
}

// The entry of dir named name: exactly, else without regard to case (ASCII). False: none.
bool match_entry(const std::string& dir, const std::string& name, std::string& found) {
  std::string full = dir == "/" ? "/" + name : dir + "/" + name;
  struct stat st;
  if (lstat(full.c_str(), &st) == 0) { found = name; return true; }
  DIR* d = opendir(dir.c_str());
  if (!d) return false;
  bool ok = false;
  while (dirent* e = readdir(d)) {
    if (strcasecmp(e->d_name, name.c_str()) == 0) { found = e->d_name; ok = true; break; }
  }
  closedir(d);
  return ok;
}

}  // namespace

void fs_add_root(const std::string& dir) {
  std::string r = real(dir);
  if (r.empty() || r == "/") return;
  std::lock_guard<std::mutex> g(g_mu);
  g_mods[r]++;
}

void fs_remove_root(const std::string& dir) {
  std::string r = real(dir);
  if (r.empty()) return;
  std::lock_guard<std::mutex> g(g_mu);
  auto it = g_mods.find(r);
  if (it != g_mods.end() && --it->second <= 0) g_mods.erase(it);
}

void fs_set_game_root(const std::string& dir) {
  std::lock_guard<std::mutex> g(g_mu);
  g_game = real(dir);
  g_gameSet = true;
}

bool fs_map(const std::string& win, std::string& out, uint32_t& err, const char** why) {
  auto refuse = [&](uint32_t e, const char* w) { err = e; if (why) *why = w; return false; };
  if (win.empty()) return refuse(3, "empty path");
  if (win.size() > kMaxPath) return refuse(206, "path too long");
  std::string s = win;
  for (auto& c : s) if (c == '\\') c = '/';
  if (s.size() >= 2 && s[1] == ':' && isalpha((unsigned char)s[0])) return refuse(5, "drive path");
  if (s.compare(0, 2, "//") == 0) return refuse(5, "UNC or device path");
  for (unsigned char c : s)
    if (c < 0x20 || strchr("<>\"|:*?", c)) return refuse(123, "character not allowed in a name");
  std::vector<std::string> roots = roots_now();
  if (roots.empty()) return refuse(5, "no game or mod folder known");
  if (s[0] != '/') {
    std::string game;
    { std::lock_guard<std::mutex> g(g_mu); game = g_game; }
    if (game.empty()) return refuse(5, "no game folder");
    s = game + "/" + s;
  }
  // "." and ".." are folded in the string, before anything is looked up: "link/.." is the folder holding "link"
  std::vector<std::string> comps;
  for (size_t i = 0; i <= s.size();) {
    size_t j = s.find('/', i);
    if (j == std::string::npos) j = s.size();
    std::string c = s.substr(i, j - i);
    if (c == "..") { if (!comps.empty()) comps.pop_back(); }
    else if (!c.empty() && c != ".") comps.push_back(c);
    i = j + 1;
  }
  // the deepest part that exists, names matched without regard to case where the exact one is missing
  std::string cur = "/";
  size_t k = 0;
  for (; k < comps.size(); k++) {
    std::string found;
    if (!match_entry(cur, comps[k], found)) break;
    cur = cur == "/" ? "/" + found : cur + "/" + found;
  }
  std::string rp = real(cur);   // (symlinks resolved here: one that leads out, or that dangles, does not pass)
  if (rp.empty()) return refuse(5, "does not resolve");
  bool ok = false;
  for (auto& r : roots) if (inside(rp, r)) { ok = true; break; }
  if (!ok) return refuse(5, "outside the game and mod folders");
  // the opened path is the resolved one plus the missing tail (which holds no ".."), not the one a symlink could be swapped in
  std::string res = rp;
  for (; k < comps.size(); k++) res += (res == "/" ? "" : "/") + comps[k];
  out = res;
  return true;
}

bool fs_fd_inside(int fd) {
  char link[64], buf[PATH_MAX];
  snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
  ssize_t n = readlink(link, buf, sizeof buf - 1);
  if (n <= 0) return false;
  buf[n] = 0;
  std::string p = buf;
  static const char kDeleted[] = " (deleted)";
  if (p.size() > sizeof kDeleted - 1 && p.compare(p.size() - (sizeof kDeleted - 1), sizeof kDeleted - 1, kDeleted) == 0)
    p.resize(p.size() - (sizeof kDeleted - 1));
  for (auto& r : roots_now()) if (inside(p, r)) return true;
  return false;
}

}  // namespace pe
