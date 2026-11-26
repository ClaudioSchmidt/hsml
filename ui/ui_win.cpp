// hsml-ui.dll, its Windows part (ui_host.hpp says how the host is split): the game window's WndProc (the open key, the
// mouse and keyboard for ImGui while the menu is open), the Win32 surface the port makes (which window is the game's),
// key names, the clipboard, Explorer and the browser, Segoe UI and the layer's environment. The code is ui.cpp's as it
// was before the split (HSML 2.1 Phase 7b), moved here unchanged.
#include "ui_host.hpp"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace hsmlui {

bool OsMouseHeld() { return ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0; }

// A key the game could read is down (the ports poll GetAsyncKeyState): the keys of a keyboard's blocks, not the mouse
// buttons, not the open key, not the IME and OEM-specific codes (some read as down for good on some layouts). Only while
// the game's window has the focus. Asked on every pad read while the menu is open: one scan per millisecond
bool OsKeysHeld() {
    static LARGE_INTEGER freq;
    static volatile LONGLONG at;
    static volatile bool held;
    LARGE_INTEGER now;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    if (at && (now.QuadPart - at) * 1000 < freq.QuadPart) return held;
    static const struct { int from, to; } RUNS[] = {{0x08, 0x09}, {0x0D, 0x0D}, {0x10, 0x12}, {0x1B, 0x1B}, {0x20, 0x2F},
        {0x30, 0x39}, {0x41, 0x5A}, {0x60, 0x6F}, {0x70, 0x87}, {0xBA, 0xC0}, {0xDB, 0xDE}, {0xE2, 0xE2}};
    bool h = false;
    if (g.hwnd && GetForegroundWindow() == g.hwnd)
        for (const auto& r : RUNS)
            for (int vk = r.from; vk <= r.to && !h; vk++)
                if (vk != hsui::g_set.openKey && (GetAsyncKeyState(vk) & 0x8000)) h = true;
    held = h; at = now.QuadPart ? now.QuadPart : 1;
    return h;
}

void OsKeyName(int vk, char* out, int cap) {
    if (!vk) { snprintf(out, cap, "none"); return; }
    LONG sc = static_cast<LONG>(MapVirtualKeyA(vk, MAPVK_VK_TO_VSC)) << 16;
    switch (vk) {  // extended keys; else the number pad key on the same scan code is named
        case VK_HOME: case VK_END: case VK_INSERT: case VK_DELETE: case VK_PRIOR: case VK_NEXT: case VK_LEFT: case VK_RIGHT:
        case VK_UP: case VK_DOWN: case VK_DIVIDE: case VK_NUMLOCK: case VK_RCONTROL: case VK_RMENU: sc |= 1 << 24; break;
    }
    if (!GetKeyNameTextA(sc, out, cap)) snprintf(out, cap, "key %d", vk);
}

// ---- window: the open key always; mouse / keyboard for ImGui while open (the game gets none of it then) ----
LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if ((m == WM_KEYDOWN || m == WM_SYSKEYDOWN) && !(l & (1 << 30))) {
        int vk = static_cast<int>(w);
        if (InterlockedExchange(&g_keyCap, 0)) { hsui::g_set.openKey = vk == VK_ESCAPE ? 0 : vk; SaveSettings(); return 0; }
        if (vk && hsui::Input(HSML_IN_KEY_DOWN, vk, 0)) return 0;   // a mod's own key (or the key it is recording)
        if (vk && vk == hsui::g_set.openKey) { SetOpen(!g_open); return 0; }
    }
    if ((m == WM_KEYUP || m == WM_SYSKEYUP) && w && hsui::Input(HSML_IN_KEY_UP, static_cast<int>(w), 0)) return 0;
    if (m == WM_KILLFOCUS) hsui::Input(HSML_IN_FOCUS_LOST, 0, 0);
    if (m == WM_MOUSEWHEEL && !g_open) hsui::Input(HSML_IN_WHEEL, GET_WHEEL_DELTA_WPARAM(w), 0);   // (the game still gets it)
    if (g_open && g.imgui) {
        // The keyboard plays the game while the menu is open (ui_vk.cpp KbmPlays), so a key going down is ImGui's only
        // while it types (a text field) or when it is Shift, Ctrl or Alt (Ctrl + click on a slider); key ups always,
        // so no key stays down for it. The game's WndProc still gets no key message (the port's own menu key)
        bool keyDown = m == WM_KEYDOWN || m == WM_SYSKEYDOWN;
        bool modKey = w == VK_SHIFT || w == VK_CONTROL || w == VK_MENU;
        if (!keyDown || g_wantText || modKey) { Lock k; ImGui_ImplWin32_WndProcHandler(h, m, w, l); }
        if (g_overMenu && m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) {
            DWORD t = GetTickCount() + MOUSE_HOLD_MS;
            g_moveUntil = t;
            if (m != WM_MOUSEMOVE && m != WM_MOUSEWHEEL && m != WM_MOUSEHWHEEL) g_btnUntil = t;
        }
        bool input = (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || (m >= WM_KEYFIRST && m <= WM_KEYLAST) || m == WM_INPUT;
        if (input) return m == WM_INPUT ? DefWindowProcA(h, m, w, l) : 0;
    }
    return CallWindowProcA(g.oldProc, h, m, w, l);
}

bool OsWindowReady() {
    if (!g.hwnd) { UiLog("no window yet"); return false; }
    return true;
}
void OsImguiInit() { ImGui_ImplWin32_Init(g.hwnd); }
void OsImguiNewFrame() { ImGui_ImplWin32_NewFrame(); }
void OsImguiShutdown() { ImGui_ImplWin32_Shutdown(); }

// the port's window: the surface it makes (here) names it, the swapchain made on that surface picks it
VKAPI_ATTR VkResult VKAPI_CALL L_CreateWin32SurfaceKHR(VkInstance i, const VkWin32SurfaceCreateInfoKHR* ci, const VkAllocationCallbacks* a, VkSurfaceKHR* s) {
    auto f = reinterpret_cast<PFN_vkCreateWin32SurfaceKHR>(g.gipa(i, "vkCreateWin32SurfaceKHR"));
    VkResult r = f(i, ci, a, s);
    if (r == VK_SUCCESS && g.nsurf < 4) { g.surf[g.nsurf] = *s; g.surfWnd[g.nsurf++] = ci->hwnd; }
    return r;
}
PFN_vkVoidFunction OsInstanceFn(const char* n) {
    if (!strcmp(n, "vkCreateWin32SurfaceKHR")) return reinterpret_cast<PFN_vkVoidFunction>(L_CreateWin32SurfaceKHR);
    return nullptr;
}
void OsSwapchain(const VkSwapchainCreateInfoKHR* ci) {
    for (int i = 0; i < g.nsurf; i++) if (g.surf[i] == ci->surface) g.hwnd = g.surfWnd[i];
    if (g.hwnd && !g.oldProc) {
        g.oldProc = reinterpret_cast<WNDPROC>(SetWindowLongPtrA(g.hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(WndProc)));
        UiLog("window %p hooked", reinterpret_cast<void*>(g.hwnd));
    }
}

// a link from the menu (http:// or https:// only, checked by the menu and here again) in the default browser
bool OsOpenUrl(const char* url) {
    if (!url || (strncmp(url, "https://", 8) && strncmp(url, "http://", 7))) return false;
    bool ok = reinterpret_cast<INT_PTR>(ShellExecuteA(nullptr, "open", url, nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    UiLog("menu: link %s %s", url, ok ? "opened" : "could not be opened");
    return ok;
}
// the Log page's Copy: UTF-8 text with \n line ends, as Windows wants it on the clipboard (UTF-16, \r\n)
bool OsCopyText(const char* text) {
    int n = 0;
    for (const char* p = text; *p; p++) n += *p == '\n' ? 2 : 1;
    char* crlf = static_cast<char*>(malloc(static_cast<size_t>(n) + 1));
    if (!crlf) return false;
    char* o = crlf;
    for (const char* p = text; *p; p++) { if (*p == '\n') *o++ = '\r'; *o++ = *p; }
    *o = 0;
    int wn = MultiByteToWideChar(CP_UTF8, 0, crlf, -1, nullptr, 0);
    HGLOBAL h = wn > 0 ? GlobalAlloc(GMEM_MOVEABLE, static_cast<size_t>(wn) * sizeof(wchar_t)) : nullptr;
    bool ok = false;
    if (h) {
        if (wchar_t* w = static_cast<wchar_t*>(GlobalLock(h))) { MultiByteToWideChar(CP_UTF8, 0, crlf, -1, w, wn); GlobalUnlock(h); }
        if (OpenClipboard(g.hwnd)) {
            EmptyClipboard();
            ok = SetClipboardData(CF_UNICODETEXT, h) != nullptr;
            CloseClipboard();
        }
        if (!ok) GlobalFree(h);
    }
    free(crlf);
    UiLog("menu: log %s the clipboard (%d bytes)", ok ? "copied to" : "could not be copied to", n);
    return ok;
}
// hsml.log in Explorer, selected: <game>\hsml.log, the core's own path (HsmlApi::gameDir), nothing from a mod
bool OsShowLogFile() {
    char log[MAX_PATH], args[MAX_PATH + 16];
    snprintf(log, sizeof log, "%s\\hsml.log", g_api->gameDir);
    bool there = GetFileAttributesA(log) != INVALID_FILE_ATTRIBUTES;
    if (there) snprintf(args, sizeof args, "/select,\"%s\"", log); else snprintf(args, sizeof args, "\"%s\"", g_api->gameDir);
    bool ok = reinterpret_cast<INT_PTR>(ShellExecuteA(nullptr, "open", "explorer.exe", args, nullptr, SW_SHOWNORMAL)) > 32;
    UiLog("menu: %s %s", there ? log : g_api->gameDir, ok ? "shown in Explorer" : "could not be shown");
    return ok;
}
// a mod's folder in Explorer: only a folder under <game>\mods\ (the menu passes the path the core reported for it)
bool OsOpenFolder(const char* dir) {
    char mods[MAX_PATH];
    int n = snprintf(mods, sizeof mods, "%s\\mods\\", g_api->gameDir);
    DWORD a = dir ? GetFileAttributesA(dir) : INVALID_FILE_ATTRIBUTES;
    bool inside = dir && n > 0 && _strnicmp(dir, mods, static_cast<size_t>(n)) == 0 && !strstr(dir, "..") && dir[n] && !strchr(dir + n, '\\') && !strchr(dir + n, '/');
    if (!inside || a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY)) { UiLog("menu: folder not opened (not a mod folder): %s", dir ? dir : ""); return false; }
    bool ok = reinterpret_cast<INT_PTR>(ShellExecuteA(nullptr, "explore", dir, nullptr, nullptr, SW_SHOWNORMAL)) > 32;
    UiLog("menu: folder %s %s", dir, ok ? "opened" : "could not be opened");
    return ok;
}

// Sharp text: Windows' own Segoe UI
void OsFont() {
    char win[MAX_PATH];
    UINT n = GetWindowsDirectoryA(win, sizeof win);
    if (n && n < sizeof win) snprintf(g_fontPath, sizeof g_fontPath, "%s\\Fonts\\segoeui.ttf", win);
    if (g_fontPath[0] && GetFileAttributesA(g_fontPath) == INVALID_FILE_ATTRIBUTES) g_fontPath[0] = 0;
    g_fontName = "Segoe UI";
}
bool OsSelfPath(char* out, int cap) {
    HMODULE self = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&OsSelfPath), &self);
    return GetModuleFileNameA(self, out, static_cast<DWORD>(cap)) != 0;
}
void OsJsonPath(const char* dll, char* esc, int cap) {
    int k = 0;
    for (const char* p = dll; *p && k < cap - 2; p++) { if (*p == '\\') esc[k++] = '\\'; esc[k++] = *p; }
    esc[k] = 0;
}
// appended: a mod's own layer stays. Path lists take ';', the enable filter ','
void OsLayerEnv(const char* dir, const char* layer) {
    auto add = [](const char* var, const char* val, char sep) {
        char old[4096]; DWORD n = GetEnvironmentVariableA(var, old, sizeof old);
        char nv[4096 + MAX_PATH];
        if (n && n < sizeof old) snprintf(nv, sizeof nv, "%s%c%s", old, sep, val); else snprintf(nv, sizeof nv, "%s", val);
        SetEnvironmentVariableA(var, nv);
    };
    add("VK_ADD_LAYER_PATH", dir, ';');
    add("VK_INSTANCE_LAYERS", layer, ';');
    add("VK_LOADER_LAYERS_ENABLE", layer, ',');
}
void OsStart(const HsmlApi*) {}   // (the window is hooked when its swapchain is made: OsSwapchain)

}  // namespace hsmlui
