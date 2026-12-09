// hsml-ui.dll, its Windows part (ui_host.hpp says how the host is split): the game window's WndProc (the open key, the
// mouse and keyboard for ImGui while the menu is open), the Win32 surface the port makes (which window is the game's),
// key names, the clipboard, Explorer and the browser, Segoe UI and (2.1.1) the layer's entry in the process, OsVulkan.
// The rest is ui.cpp's as it was before the split (HSML 2.1 Phase 7b), moved here unchanged.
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
// ---- Vulkan: the layer's entry points in the process, above the Vulkan loader (2.1.1) ----
// Up to 2.1.0 the menu was a Vulkan layer announced through the environment (VK_ADD_LAYER_PATH, VK_INSTANCE_LAYERS,
// VK_LOADER_LAYERS_ENABLE, a manifest in <game>\hsml). The loader ignores those in a process with elevated rights (the
// game run as administrator), and a policy or launcher can clear or disable them: then no menu. Every port loads the
// loader itself (LoadLibraryExA("vulkan-1.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32), from its exe or its renderer DLL:
// none imports it) and takes vkGetInstanceProcAddr with GetProcAddress, every other function through it. HSML runs
// before that: it loads the same vulkan-1.dll and points the export table's vkGetInstanceProcAddr and
// vkGetDeviceProcAddr at its own (InGetInstanceProcAddr / InGetDeviceProcAddr, ui_vk.cpp). An export is a 32-bit
// offset from the DLL's base, so each goes through a jump in a page HSML takes within 2 GB above the DLL. Every
// GetProcAddress from then on gets HSML's: the port, its renderer DLL, SDL, wgpu. The loader's code is not touched; its
// own calls and the layers below it (Steam, RTSS, OBS) stay as they are, and the menu is drawn above them.

// the slot of an export in m's export table (its offset from m's base); 0: none, or a forwarder
static DWORD* ExportSlot(HMODULE m, const char* name) {
    BYTE* b = reinterpret_cast<BYTE*>(m);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(b);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(b + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return nullptr;
    const IMAGE_DATA_DIRECTORY& dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dd.VirtualAddress || !dd.Size) return nullptr;
    auto* ex = reinterpret_cast<IMAGE_EXPORT_DIRECTORY*>(b + dd.VirtualAddress);
    auto* names = reinterpret_cast<DWORD*>(b + ex->AddressOfNames);
    auto* ords = reinterpret_cast<WORD*>(b + ex->AddressOfNameOrdinals);
    auto* fns = reinterpret_cast<DWORD*>(b + ex->AddressOfFunctions);
    for (DWORD i = 0; i < ex->NumberOfNames; i++) {
        if (strcmp(reinterpret_cast<const char*>(b + names[i]), name)) continue;
        if (ords[i] >= ex->NumberOfFunctions) return nullptr;
        DWORD* slot = &fns[ords[i]];
        if (!*slot || (*slot >= dd.VirtualAddress && *slot < dd.VirtualAddress + dd.Size)) return nullptr;   // (a forwarder)
        return slot;
    }
    return nullptr;
}
// the exe's own imports from vulkan-1.dll (ReKarina 2.0.10 imports 160 Vulkan functions; the other ports none): the
// table was filled before HSML started, so the export slots below never reach these calls. Each entry ImportFn names
// points at the menu's function instead. Returns how many
static int ExeImportsToMenu() {
    BYTE* b = reinterpret_cast<BYTE*>(GetModuleHandleA(nullptr));
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(b + reinterpret_cast<IMAGE_DOS_HEADER*>(b)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dd.VirtualAddress) return 0;
    int n = 0;
    for (auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(b + dd.VirtualAddress); imp->Name; imp++) {
        if (_stricmp(reinterpret_cast<const char*>(b + imp->Name), "vulkan-1.dll") || !imp->OriginalFirstThunk) continue;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA64*>(b + imp->OriginalFirstThunk);
        auto* iat = reinterpret_cast<IMAGE_THUNK_DATA64*>(b + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) continue;
            const char* nm = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(b + names->u1.AddressOfData)->Name;
            PFN_vkVoidFunction to = ImportFn(nm, reinterpret_cast<PFN_vkVoidFunction>(iat->u1.Function));
            if (!to) continue;
            DWORD prot;
            if (!VirtualProtect(&iat->u1.Function, 8, PAGE_READWRITE, &prot)) { UiLog("Vulkan: the exe's import %s could not be written (error %lu)", nm, GetLastError()); continue; }
            iat->u1.Function = reinterpret_cast<ULONGLONG>(to);
            VirtualProtect(&iat->u1.Function, 8, prot, &prot);
            n++;
        }
    }
    return n;
}
bool OsVulkan(const char* dir, char* where, int cap) {
    // (an older HSML's manifest: nothing points at it any more)
    char json[MAX_PATH];
    snprintf(json, sizeof json, "%s\\hsml_menu_layer.json", dir);
    DeleteFileA(json);
    HMODULE m = LoadLibraryExA("vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);   // (as the ports load it)
    if (!m) { UiLog("no menu: vulkan-1.dll could not be loaded from System32 (error %lu): is Vulkan installed?", GetLastError()); return false; }
    char path[MAX_PATH];
    if (!GetModuleFileNameA(m, path, sizeof path)) snprintf(path, sizeof path, "vulkan-1.dll");
    DWORD* sGipa = ExportSlot(m, "vkGetInstanceProcAddr");
    DWORD* sGdpa = ExportSlot(m, "vkGetDeviceProcAddr");
    if (!sGipa || !sGdpa) { UiLog("no menu: %s exports no vkGetInstanceProcAddr / vkGetDeviceProcAddr HSML can take", path); return false; }
    // 2.1.2: also vkCreateInstance / vkCreateDevice. NVIDIA Streamline's interposer (Triforce with DLSS frame generation
    // from v0.8.5) takes these two from vulkan-1.dll with GetProcAddress, everything else through vkGetInstanceProcAddr /
    // vkGetDeviceProcAddr: without them the menu never sees the instance and the device. L_CreateInstance / L_CreateDevice
    // call the loader's own (g_belowGipa), so a port that asks through vkGetInstanceProcAddr gets the same functions.
    // Optional: a loader without them as plain exports keeps the two above only
    DWORD* sCi = ExportSlot(m, "vkCreateInstance");
    DWORD* sCd = ExportSlot(m, "vkCreateDevice");
    uintptr_t base = reinterpret_cast<uintptr_t>(m);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(m)->e_lfanew);
    // the jumps: one page above the DLL, within 2 GB of its base (an export's offset is 32 bits)
    BYTE* page = nullptr;
    for (uintptr_t at = (base + nt->OptionalHeader.SizeOfImage + 0xffff) & ~static_cast<uintptr_t>(0xffff);
         !page && at < base + 0x7fff0000u; at += 0x10000) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(reinterpret_cast<void*>(at), &mi, sizeof mi)) break;
        if (mi.State != MEM_FREE) {   // (to the end of what is there, on a 64 KB step)
            uintptr_t next = (reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize + 0xffff) & ~static_cast<uintptr_t>(0xffff);
            at = (next > at ? next : at + 0x10000) - 0x10000;
            continue;
        }
        page = static_cast<BYTE*>(VirtualAlloc(reinterpret_cast<void*>(at), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    }
    if (!page) { UiLog("no menu: no free memory within 2 GB above %s", path); return false; }
    g_belowGipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(base + *sGipa);   // (the loader's own, before the slots change)
    g_belowGdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(base + *sGdpa);
    g.gipa = g_belowGipa;   // (until the port's instance: the Win32 surface, the instance functions)
    g.gdpa = g_belowGdpa;   // (a device HSML does not draw on still gets its functions)
    DWORD* slots[4];
    const void* to[4];
    int n = 0;
    slots[n] = sGipa; to[n++] = reinterpret_cast<const void*>(InGetInstanceProcAddr);
    slots[n] = sGdpa; to[n++] = reinterpret_cast<const void*>(InGetDeviceProcAddr);
    if (sCi && sCd) {
        slots[n] = sCi; to[n++] = reinterpret_cast<const void*>(L_CreateInstance);
        slots[n] = sCd; to[n++] = reinterpret_cast<const void*>(L_CreateDevice);
    }
    for (int k = 0; k < n; k++) {   // jmp qword [rip + 0]; the address
        BYTE* j = page + 16 * k;
        j[0] = 0xFF; j[1] = 0x25; memset(j + 2, 0, 4);
        memcpy(j + 6, &to[k], 8);
    }
    DWORD old;
    VirtualProtect(page, 0x1000, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), page, static_cast<SIZE_T>(16 * n));
    // the slots (start-up: no port code runs yet). One that can't be written: all as they were, no menu
    DWORD was[4];
    for (int k = 0; k < n; k++) was[k] = *slots[k];
    for (int k = 0; k < n; k++) {
        DWORD prot;
        if (!VirtualProtect(slots[k], sizeof(DWORD), PAGE_READWRITE, &prot)) {
            UiLog("no menu: %s's export table could not be written (error %lu)", path, GetLastError());
            for (int b = 0; b < k; b++)
                if (VirtualProtect(slots[b], sizeof(DWORD), PAGE_READWRITE, &prot)) { *slots[b] = was[b]; VirtualProtect(slots[b], sizeof(DWORD), prot, &prot); }
            g_belowGipa = nullptr; g_belowGdpa = nullptr; g.gipa = nullptr; g.gdpa = nullptr;
            return false;
        }
        *slots[k] = static_cast<DWORD>(reinterpret_cast<uintptr_t>(page + 16 * k) - base);
        VirtualProtect(slots[k], sizeof(DWORD), prot, &prot);
    }
    UiLog("Vulkan: %s's vkGetInstanceProcAddr and vkGetDeviceProcAddr%s lead to the menu (in the process, above the Vulkan loader: no layer, no environment variables)",
          path, n == 4 ? ", vkCreateInstance and vkCreateDevice" : "");
    if (int imp = ExeImportsToMenu()) UiLog("Vulkan: %d of the exe's own imports from vulkan-1.dll lead to the menu too (it imports them)", imp);
    snprintf(where, static_cast<size_t>(cap), "Vulkan entry in the process (%s)", path);
    return true;
}
void OsStart(const HsmlApi*) {}   // (the window is hooked when its swapchain is made: OsSwapchain)

}  // namespace hsmlui
