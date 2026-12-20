// A mod DLL for the clipboard and shell cases of check.sh (loader/linux/pe/clip.cpp): freestanding. HsmlInit runs the
// whole sequence and logs one "[clip] <label> ok" line per rule that held ("... FAIL ..." with what it saw when not), so
// check.sh reads each rule by its label. It uses USER32's clipboard functions, SHELL32's ShellExecuteW and KERNEL32's
// GlobalAlloc family and CreateThread (a second thread holds or tries the clipboard).
//   S_SHELLONLY  (a build of its own) only ShellExecuteW, twice: the loader says so once for this mod
#include "hsml.h"

typedef unsigned long long u64;
typedef unsigned u32;
typedef void* H;

extern "C" {
__declspec(dllimport) u32 GetLastError(void);
__declspec(dllimport) void SetLastError(u32);
__declspec(dllimport) H GlobalAlloc(u32, u64);
__declspec(dllimport) H GlobalFree(H);
__declspec(dllimport) void* GlobalLock(H);
__declspec(dllimport) int GlobalUnlock(H);
__declspec(dllimport) u64 GlobalSize(H);
__declspec(dllimport) H CreateThread(void*, u64, u32 (__stdcall*)(void*), void*, u32, u32*);
__declspec(dllimport) u32 WaitForSingleObject(H, u32);
__declspec(dllimport) int CloseHandle(H);
__declspec(dllimport) int OpenClipboard(H);
__declspec(dllimport) int CloseClipboard(void);
__declspec(dllimport) int EmptyClipboard(void);
__declspec(dllimport) H SetClipboardData(u32, H);
__declspec(dllimport) H GetClipboardData(u32);
__declspec(dllimport) H ShellExecuteW(H, const char16_t*, const char16_t*, const char16_t*, const char16_t*, int);
}

static char* put(char* o, const char* s) { while (*s) *o++ = *s++; return o; }
static char* putn(char* o, long long v) {
    char t[24]; int n = 0; bool neg = v < 0; unsigned long long u = neg ? -static_cast<unsigned long long>(v) : static_cast<unsigned long long>(v);
    do { t[n++] = static_cast<char>('0' + u % 10); u /= 10; } while (u);
    if (neg) *o++ = '-';
    while (n) *o++ = t[--n];
    return o;
}

static const HsmlApi* g_api;
// a pointer in the data section, so the image has a base relocation (the loader refuses a fixed-address image without any)
__attribute__((used)) static int g_val; __attribute__((used)) static int* g_ptr = &g_val;
static void line(const char* label, const char* tail, long long a, long long b) {
    char s[200], *o = put(s, label); o = put(o, tail);
    if (*tail) { *o++ = ' '; o = putn(o, a); *o++ = ' '; o = putn(o, b); }
    *o = 0; g_api->Log("clip", s);
}
static void chk(const char* label, bool c) { line(label, c ? " ok" : " FAIL", 0, 0); }
// got and want (a result or a last error, as numbers): "ok" only when equal
static void eqv(const char* label, long long got, long long want) {
    if (got == want) line(label, " ok", 0, 0); else line(label, " FAIL got/want", got, want);
}

static bool same(const void* a, const void* b, u64 n) {
    const unsigned char *x = static_cast<const unsigned char*>(a), *y = static_cast<const unsigned char*>(b);
    for (u64 i = 0; i < n; i++) if (x[i] != y[i]) return false;
    return true;
}
// a block of n bytes holding s (n bytes of it), made with GlobalAlloc
static H mk(const void* s, u64 n) {
    H h = GlobalAlloc(2, n);
    if (!h) return h;
    unsigned char* d = static_cast<unsigned char*>(GlobalLock(h));
    const unsigned char* c = static_cast<const unsigned char*>(s);
    for (u64 i = 0; i < n; i++) d[i] = c[i];
    GlobalUnlock(h);
    return h;
}
static H mkfill(u64 n, char ch) {
    H h = GlobalAlloc(2, n);
    if (!h) return h;
    char* d = static_cast<char*>(GlobalLock(h));
    for (u64 i = 0; i < n; i++) { d[i] = ch; asm volatile("" ::: "memory"); }
    GlobalUnlock(h);
    return h;
}
// the bytes a clipboard handle holds are the n bytes of s
static bool holds(H h, const void* s, u64 n) {
    if (!h || GlobalSize(h) != n) return false;
    return same(GlobalLock(h), s, n);
}

struct Job { int mode; int ret; u32 err; };
static u32 __stdcall Worker(void* p) {
    Job* j = static_cast<Job*>(p);
    SetLastError(0);
    switch (j->mode) {
    case 1: j->ret = OpenClipboard(nullptr); j->err = GetLastError(); if (j->ret) CloseClipboard(); break;
    case 2: j->ret = OpenClipboard(nullptr); j->err = GetLastError(); break;   // ends holding it
    case 3: j->ret = CloseClipboard(); j->err = GetLastError(); break;
    case 4: j->ret = EmptyClipboard(); j->err = GetLastError(); break;
    case 5: j->ret = GetClipboardData(1) != nullptr; j->err = GetLastError(); break;
    case 6: j->ret = SetClipboardData(1, nullptr) != nullptr; j->err = GetLastError(); break;
    }
    return 0;
}
static Job run(int mode) {
    Job j = {mode, -1, 0};
    H t = CreateThread(nullptr, 0, Worker, &j, 0, nullptr);
    if (t) { WaitForSingleObject(t, 10000); CloseHandle(t); }
    return j;
}

extern "C" int __stdcall DllMain(void*, unsigned long, void*) {
    return 1;
}

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char*) {
    g_api = api;
    static const char16_t* const kUrl = u"https://example.invalid/";
    // ---- ShellExecuteW: SE_ERR_ACCESSDENIED (5) for any arguments, NULLs included ----
    {
        H r1 = ShellExecuteW(nullptr, nullptr, nullptr, nullptr, nullptr, 0);
        H r2 = ShellExecuteW(nullptr, u"open", kUrl, nullptr, nullptr, 1);
        eqv("shell null args", reinterpret_cast<long long>(r1), 5);
        eqv("shell url", reinterpret_cast<long long>(r2), 5);
#ifdef S_SHELLONLY
        return 1;
#endif
        ShellExecuteW(nullptr, u"open", kUrl, nullptr, nullptr, 1);
    }
    // ---- GlobalSize ----
    H h6 = mk("hello", 6);
    eqv("size live block", static_cast<long long>(GlobalSize(h6)), 6);
    H h0 = GlobalAlloc(2, 0);
    SetLastError(77);
    eqv("size zero block", static_cast<long long>(GlobalSize(h0)), 0);
    eqv("size zero block sets no error", GetLastError(), 0);
    int notAHandle = 0;
    SetLastError(0);
    eqv("size unknown handle", static_cast<long long>(GlobalSize(&notAHandle)), 0);
    eqv("size unknown handle error", GetLastError(), 6);
    SetLastError(0);
    eqv("size null handle", static_cast<long long>(GlobalSize(nullptr)), 0);
    eqv("size null handle error", GetLastError(), 6);
    GlobalFree(h0);
    SetLastError(0);
    eqv("size freed block", static_cast<long long>(GlobalSize(h0)), 0);
    eqv("size freed block error", GetLastError(), 6);

    // ---- not open: every call but OpenClipboard says ERROR_CLIPBOARD_NOT_OPEN (1418) ----
    SetLastError(0); eqv("close unopened", CloseClipboard(), 0); eqv("close unopened error", GetLastError(), 1418);
    SetLastError(0); eqv("empty unopened", EmptyClipboard(), 0); eqv("empty unopened error", GetLastError(), 1418);
    SetLastError(0); eqv("get unopened", reinterpret_cast<long long>(GetClipboardData(1)), 0); eqv("get unopened error", GetLastError(), 1418);
    SetLastError(0); eqv("set unopened", reinterpret_cast<long long>(SetClipboardData(1, h6)), 0); eqv("set unopened error", GetLastError(), 1418);
    eqv("set unopened keeps the caller's block", static_cast<long long>(GlobalSize(h6)), 6);

    // ---- open, and the other thread ----
    eqv("open", OpenClipboard(nullptr), 1);
    SetLastError(0); eqv("set without empty", reinterpret_cast<long long>(SetClipboardData(1, h6)), 0);
    eqv("set without empty error", GetLastError(), 1418);
    eqv("set without empty keeps the caller's block", static_cast<long long>(GlobalSize(h6)), 6);
    { Job j = run(1); eqv("other thread open", j.ret, 0); eqv("other thread open error", j.err, 5); }
    { Job j = run(3); eqv("other thread close", j.ret, 0); eqv("other thread close error", j.err, 1418); }
    { Job j = run(4); eqv("other thread empty", j.ret, 0); eqv("other thread empty error", j.err, 1418); }
    { Job j = run(5); eqv("other thread get", j.ret, 0); eqv("other thread get error", j.err, 1418); }
    { Job j = run(6); eqv("other thread set", j.ret, 0); eqv("other thread set error", j.err, 1418); }
    eqv("open again by the owner", OpenClipboard(nullptr), 1);
    eqv("empty", EmptyClipboard(), 1);

    // ---- refusals: the caller's block stays the caller's ----
    SetLastError(0); eqv("set other format", reinterpret_cast<long long>(SetClipboardData(2, h6)), 0); eqv("set other format error", GetLastError(), 50);
    SetLastError(0); eqv("set null handle", reinterpret_cast<long long>(SetClipboardData(1, nullptr)), 0); eqv("set null handle error", GetLastError(), 50);
    SetLastError(0); eqv("set untracked handle", reinterpret_cast<long long>(SetClipboardData(1, &notAHandle)), 0); eqv("set untracked handle error", GetLastError(), 6);
    eqv("refusals keep the caller's block", static_cast<long long>(GlobalSize(h6)), 6);
    {
        const u64 cap = 16ull * 1024 * 1024;
        H big = mkfill(cap + 1, 'a');          // no terminator, one byte over the cap
        SetLastError(0); eqv("set over the cap", reinterpret_cast<long long>(SetClipboardData(1, big)), 0); eqv("set over the cap error", GetLastError(), 8);
        eqv("over the cap keeps the caller's block", static_cast<long long>(GlobalSize(big)), static_cast<long long>(cap + 1));
        GlobalFree(big);
        H edge = mkfill(cap, 'a');             // exactly the cap
        H se = SetClipboardData(1, edge);
        chk("set at the cap", se != nullptr);
        eqv("empty again", EmptyClipboard(), 1);
        chk("handle of the cap-sized text ends with the next empty", GlobalSize(se) == 0);
    }

    // ---- set and get ----
    H hs = SetClipboardData(1, h6);
    chk("set text", hs != nullptr);
    chk("set text returns the same handle", hs == h6);
    chk("set text: the block is readable after the set", holds(h6, "hello", 6));
    chk("set text: the block can be locked and read until close", GlobalLock(h6) != nullptr);
    chk("get text is the handle set returned", GetClipboardData(1) == hs);
    chk("get text holds hello", holds(hs, "hello", 6));
    H hw = GetClipboardData(13);
    static const char16_t kHelloW[] = u"hello";
    chk("get unicode is made from text", hw != nullptr && holds(hw, kHelloW, 12));
    chk("get unicode is stable", GetClipboardData(13) == hw);
    SetLastError(77); chk("get absent format is NULL with no error", GetClipboardData(2) == nullptr && GetLastError() == 0);
    SetLastError(77); chk("get unsupported format 0 is NULL", GetClipboardData(0) == nullptr && GetLastError() == 0);
    // replacing a format: the clipboard frees the old block, and what was made from it
    H hb = SetClipboardData(1, mk("bye", 4));
    chk("replace text", hb != nullptr && hb != hs && GetClipboardData(1) == hb && holds(hb, "bye", 4));
    chk("the replaced block is freed", GlobalSize(hs) == 0);
    chk("the unicode made from the replaced text is freed", GlobalSize(hw) == 0);
    chk("replace text returns the same handle", hb != nullptr);
    chk("the unicode made from the old text is gone", holds(GetClipboardData(13), u"bye", 8));
    // explicit text beats what would be made from the other format
    H hu = SetClipboardData(13, mk(u"other", 12));
    chk("explicit unicode keeps its own text", hu != nullptr && GetClipboardData(13) == hu && holds(hu, u"other", 12));
    chk("explicit text is not replaced by the unicode", holds(GetClipboardData(1), "bye", 4));
    {   // the same block set again: it stays
        eqv("empty before the same-block test", EmptyClipboard(), 1);
        H hq = mk("same", 5);
        chk("set a block", SetClipboardData(1, hq) == hq);
        chk("set the same block again", SetClipboardData(1, hq) == hq && holds(hq, "same", 5));
    }
    {   // a block set in one format and then in the other is the clipboard's once: setting the first format again keeps it
        eqv("empty before the moved-block test", EmptyClipboard(), 1);
        H ma = mk("move", 5), mb = mk("other", 6);
        chk("set the block as text", SetClipboardData(1, ma) == ma);
        chk("set the same block as unicode", SetClipboardData(13, ma) == ma);
        chk("set other text", SetClipboardData(1, mb) == mb);
        chk("the moved block is still live", GlobalSize(ma) == 5);
        chk("the moved block is still the unicode data", GetClipboardData(13) == ma);
    }
    {   // a block the mod frees and a new block at the same address: the clipboard must not read or free the new one
        eqv("empty before the reuse test", EmptyClipboard(), 1);
        H old = mkfill(100, 'a');
        chk("set 100 bytes", SetClipboardData(1, old) == old);
        GlobalFree(old);
        H held[256]; int nh = 0; H again = nullptr;
        for (int i = 0; i < 256 && !again; i++) { H t = GlobalAlloc(2, 90); if (t == old) again = t; else held[nh++] = t; }
        for (int i = 0; i < nh; i++) GlobalFree(held[i]);
        chk("a 90-byte block got the freed address", again == old);
        if (again) {
            H gt = GetClipboardData(1), gu = GetClipboardData(13);
            chk("the freed block is not handed out as text", gt == nullptr || GlobalSize(gt) <= 90);
            chk("nothing is made from the freed block", gu == nullptr || GlobalSize(gu) <= 90);
            H c = mk("new", 4);
            chk("set over the recycled address", SetClipboardData(1, c) == c);
            chk("the new block at the old address is not freed", GlobalSize(again) == 90);
            GlobalFree(again);
        }
    }
    eqv("empty to forget", EmptyClipboard(), 1);
    chk("empty ends every handle", GlobalSize(hs) == 0 && GlobalSize(hb) == 0 && GlobalSize(hu) == 0 && GlobalSize(hw) == 0);
    SetLastError(0); chk("empty leaves nothing to get", GetClipboardData(1) == nullptr && GetClipboardData(13) == nullptr && GetLastError() == 0);

    // ---- unicode to text and back (CF_TEXT here is UTF-8) ----
    static const char16_t kU[] = u"h\u00e9llo \u20ac \U0001F600";
    H h1 = SetClipboardData(13, mk(kU, sizeof kU));
    chk("set unicode", h1 != nullptr);
    static const char kUtf8[] = "h\xc3\xa9llo \xe2\x82\xac \xf0\x9f\x98\x80";
    chk("text made from unicode is UTF-8", holds(GetClipboardData(1), kUtf8, sizeof kUtf8));
    eqv("empty again 2", EmptyClipboard(), 1);
    H h2 = SetClipboardData(1, mk(kUtf8, sizeof kUtf8));
    chk("set text 2", h2 != nullptr);
    chk("unicode made from UTF-8 text", holds(GetClipboardData(13), kU, sizeof kU));
    eqv("empty again 3", EmptyClipboard(), 1);
    // the text stops at the first terminator; a block without one stops at its size
    H h3 = SetClipboardData(1, mk("ab\0cd", 6));
    chk("text stops at the first NUL", holds(GetClipboardData(13), u"ab", 6));
    eqv("empty again 4", EmptyClipboard(), 1);
    H h4 = SetClipboardData(1, mk("xyz", 3));
    chk("text without a terminator gets one", holds(GetClipboardData(13), u"xyz", 8));
    // malformed UTF-8 is made into U+FFFD, deterministically
    eqv("empty again 5", EmptyClipboard(), 1);
    SetClipboardData(1, mk("a\xff" "b", 4));
    chk("bad UTF-8 becomes U+FFFD in the unicode text", holds(GetClipboardData(13), u"a\ufffd" "b", 8));
    (void)h3; (void)h4;

    // ---- close, data stays, the opener must empty again ----
    eqv("close", CloseClipboard(), 1);
    SetLastError(0); eqv("close twice", CloseClipboard(), 0); eqv("close twice error", GetLastError(), 1418);
    SetLastError(0); chk("get after close", GetClipboardData(1) == nullptr && GetLastError() == 1418);
    eqv("reopen", OpenClipboard(nullptr), 1);
    chk("the data stays through a close", holds(GetClipboardData(1), "a\xff" "b", 4));
    H hn = mk("new", 4);
    SetLastError(0); chk("set after reopen without empty", SetClipboardData(1, hn) == nullptr && GetLastError() == 1418);
    GlobalFree(hn);
    eqv("close 2", CloseClipboard(), 1);

    // ---- a thread that ends holding the clipboard lets go of it ----
    { Job j = run(2); eqv("a thread opens and ends", j.ret, 1); }
    eqv("open after the owner thread ended", OpenClipboard(nullptr), 1);
    eqv("close 3", CloseClipboard(), 1);
    { Job j = run(1); eqv("other thread open when free", j.ret, 1); }
    return 1;
}
