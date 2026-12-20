// sh build.sh linux ui-test: the Linux menu host (ui/ui_linux.cpp) without a game and without a GPU. A stand-in port
// gives libhsml-ui.so (built with -DHSML_UI_TEST: what would go to ImGui is logged as "test: imgui ..." lines) the
// calls Hookshot v2.3.2 has (hos_sdl_wait_event, hos_sdl_poll_event, hos_sdl_keys, hos_sdl_window, ...) through a
// HookHost of its own (it hands back the detour, the "port" calls that), and plays the Vulkan loader far enough for the
// layer to see a swapchain (instance, device, swapchain: stand-in functions, no driver). Then it feeds HosSdlEvents
// (keys, mouse, wheel, text, focus) the way the port's event loop does (display_sdl.c: wait, then poll until empty,
// then the key table) and checks what the port's own handler still sees, what the menu does and what goes to ImGui.
//   uitest <libhsml-ui.so> <game folder> [normal | layout | names | triforce]
// normal: the layer guard, the open key, swallowing while open, the key table, key ups, the mouse in pixels, the
// mouse let go and taken back. layout: the port's event is bigger than v2.3.2's: hands off, the menu stays closed.
// names: hos_sdl_keys is missing: likewise. triforce: the port's event is Triforce v0.9.3 / v1.0's (104 bytes: no key,
// text of 64 bytes): everything in normal works, and typed text longer than the menu's 31 bytes is cut at a character. Lines "ok ..." / "FAIL ...", the last "ui-test <mode>: ok" or "FAILED".
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>
#include "../../hsml.h"

struct HosSdlEvent {   // (Hookshot v2.3.2 host/hos_sdl.h)
    int type; int scancode, repeat; int key; uint16_t mod; float dx, dy; float x, y; int button; float wheel; char text[32];
};
struct TfEvent {   // (Triforce v0.9.3 / v1.0 host/hos_sdl.h: no key, text of 64 bytes; 104 bytes)
    int type; int scancode, repeat; uint16_t mod; float dx, dy; float x, y; int button; float wheel; char text[64];
};
static_assert(sizeof(TfEvent) == 104 && offsetof(TfEvent, mod) == 12 && offsetof(TfEvent, dx) == 16 && offsetof(TfEvent, x) == 24 &&
              offsetof(TfEvent, button) == 32 && offsetof(TfEvent, wheel) == 36 && offsetof(TfEvent, text) == 40, "Triforce's layout");
enum { EV_OTHER, EV_QUIT, EV_CLOSE, EV_RESIZED, EV_FOCUS_GAINED, EV_FOCUS_LOST, EV_MOUSE_LEAVE, EV_KEY_DOWN, EV_MOUSE_DOWN,
       EV_MOUSE_MOTION, EV_MOUSE_UP, EV_MOUSE_WHEEL, EV_MOUSE_ENTER, EV_TEXT };

static int g_fail;
static std::string g_mode = "normal";
static std::vector<std::string> g_log;    // the menu's log lines
static std::vector<std::string> g_seen;   // what the port's own handler got
static void Check(bool ok, const char* what) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); if (!ok) g_fail++; }
static int LogCount(const char* part) { int n = 0; for (auto& l : g_log) if (l.find(part) != std::string::npos) n++; return n; }
static size_t g_mark;   // log lines before the step being checked
static bool LogSince(const char* part) { for (size_t i = g_mark; i < g_log.size(); i++) if (g_log[i].find(part) != std::string::npos) return true; return false; }

// ---- the stand-in port ----
static std::deque<HosSdlEvent> g_queue;
static uint8_t g_keys[512];
static int g_bigEvent;   // layout mode: the port's struct is this many bytes (0: v2.3.2's 76)
static bool g_tf;              // triforce mode: the port's struct is TfEvent
static std::string g_longText;   // triforce mode: the next text event carries this (up to 63 bytes) instead of its own
static void Fill(HosSdlEvent* e, const HosSdlEvent& from) {
    if (g_tf) {
        TfEvent t{};
        t.type = from.type; t.scancode = from.scancode; t.repeat = from.repeat; t.mod = from.mod; t.dx = from.dx; t.dy = from.dy;
        t.x = from.x; t.y = from.y; t.button = from.button; t.wheel = from.wheel;
        strncpy(t.text, from.type == EV_TEXT && !g_longText.empty() ? g_longText.c_str() : from.text, sizeof t.text - 1);
        if (from.type == EV_TEXT) g_longText.clear();
        memcpy(e, &t, sizeof t);
    }
    else if (g_bigEvent) { memset(e, 0, static_cast<size_t>(g_bigEvent)); memcpy(e, &from, sizeof from); }
    else *e = from;
}
static int PortWait(HosSdlEvent* e, int) { if (g_queue.empty()) return 0; Fill(e, g_queue.front()); g_queue.pop_front(); return 1; }
static int PortPoll(HosSdlEvent* e) { return PortWait(e, 0); }
static const uint8_t* PortKeys(int* n) { *n = 512; return g_keys; }
static void* PortWindow(const char*, int, int) { return reinterpret_cast<void*>(0x5d1); }
static void PortWindowSize(void*, int* w, int* h) { *w = 1280; *h = 720; }   // (window units; the swapchain is 2560 x 1440)
static int g_textInput = -1;
static void PortTextInput(void*, int on) { g_textInput = on; }
static int PortSdlLoad() { return 3; }
static int g_menuMsg = -1;
static void PortPost(uint32_t msg, uintptr_t wp, intptr_t) { if (msg == 0x8008) g_menuMsg = static_cast<int>(wp); }
static const char* PortVersion() { return "v2.3.2 (stand-in)"; }

struct Hooked { uint64_t at; void* detour; };
static std::vector<Hooked> g_hooks;
template<typename F> static F Via(F port) {   // what the port's call now runs: the detour HSML put on it, else itself
    for (auto& h : g_hooks) if (h.at == reinterpret_cast<uint64_t>(port)) return reinterpret_cast<F>(h.detour);
    return port;
}
static uint64_t HostSym(const char* n) {
#define S(name, fn) if (!strcmp(n, name)) return reinterpret_cast<uint64_t>(fn)
    S("hos_sdl_wait_event", PortWait); S("hos_sdl_poll_event", PortPoll); S("hos_sdl_window", PortWindow);
    S("hos_sdl_window_size", PortWindowSize); S("hos_sdl_text_input", PortTextInput); S("hos_sdl_load", PortSdlLoad);
    S("hos_posix_post_message", PortPost); S("hos_version", PortVersion);
    if (g_mode != "names") S("hos_sdl_keys", PortKeys);
#undef S
    return 0;
}
// HookHost: the detour is installed (the port calls it through Via) and the "original" is the port's own function
static void* HookHost(const char*, uint64_t at, void* detour) { g_hooks.push_back({at, detour}); return reinterpret_cast<void*>(at); }
static void* Hook(const char*, uint64_t, void*) { return nullptr; }
static uint64_t HostOf(uint64_t) { return 0; }
static void Log(const char* mod, const char* t) { g_log.push_back(t); printf("  [%s] %s\n", mod, t); }

// the port's event loop, one round (display_sdl.c hos_display_loop): wait, poll until empty, then the key table
static int g_keysSeen;   // keys down in the table the port got (keys_update)
static void PortRound() {
    alignas(8) unsigned char raw[128];   // (as big as the port's own struct may be: the layout mode's is 84 bytes)
    HosSdlEvent& e = *reinterpret_cast<HosSdlEvent*>(raw);
    if (Via(PortWait)(&e, 4)) {
        do {
            int type = e.type, scancode = e.scancode; float x = e.x, y = e.y; std::string text = e.text;
            if (g_tf) {   // (what the port's handler sees, in its own struct)
                const TfEvent& t = *reinterpret_cast<const TfEvent*>(raw);
                type = t.type; scancode = t.scancode; x = t.x; y = t.y; text = t.text;
            }
            char b[160];
            if (type == EV_KEY_DOWN) snprintf(b, sizeof b, "key %d", scancode);
            else if (type == EV_MOUSE_MOTION) snprintf(b, sizeof b, "motion %.0f,%.0f", x, y);
            else if (type == EV_TEXT) snprintf(b, sizeof b, "text %s", text.c_str());
            else snprintf(b, sizeof b, "type %d", type);
            g_seen.push_back(b);
        } while (Via(PortPoll)(&e));
    }
    int n = 0;
    const uint8_t* k = Via(PortKeys)(&n);
    g_keysSeen = 0;
    for (int i = 0; i < n; i++) g_keysSeen += k[i] != 0;
}
static HosSdlEvent Key(int sc) { HosSdlEvent e{}; e.type = EV_KEY_DOWN; e.scancode = sc; return e; }
static HosSdlEvent Mouse(int type, float x, float y, int button = 0) { HosSdlEvent e{}; e.type = type; e.x = x; e.y = y; e.button = button; return e; }
static void Feed(std::initializer_list<HosSdlEvent> evs) { g_seen.clear(); g_mark = g_log.size(); for (auto& e : evs) g_queue.push_back(e); PortRound(); }
static bool Seen(const char* what) { for (auto& s : g_seen) if (s == what) return true; return false; }

// ---- the stand-in Vulkan loader and driver: just enough for the layer's instance, device and swapchain ----
static VKAPI_ATTR VkResult VKAPI_CALL VkCreateInstance(const VkInstanceCreateInfo*, const VkAllocationCallbacks*, VkInstance* o) { static void* disp[8]; *o = reinterpret_cast<VkInstance>(disp); return VK_SUCCESS; }
static VKAPI_ATTR VkResult VKAPI_CALL VkCreateDevice(VkPhysicalDevice, const VkDeviceCreateInfo*, const VkAllocationCallbacks*, VkDevice* o) { static void* disp[8]; *o = reinterpret_cast<VkDevice>(disp); return VK_SUCCESS; }
static VKAPI_ATTR void VKAPI_CALL VkQueueFamilies(VkPhysicalDevice, uint32_t* n, VkQueueFamilyProperties* p) { if (p && *n) { p[0] = {}; p[0].queueFlags = VK_QUEUE_GRAPHICS_BIT; p[0].queueCount = 1; } *n = 1; }
static VKAPI_ATTR void VKAPI_CALL VkMemProps(VkPhysicalDevice, VkPhysicalDeviceMemoryProperties* m) { *m = {}; }
static VKAPI_ATTR VkResult VKAPI_CALL VkCreateSwapchain(VkDevice, const VkSwapchainCreateInfoKHR*, const VkAllocationCallbacks*, VkSwapchainKHR* o) { *o = reinterpret_cast<VkSwapchainKHR>(uint64_t(0x5c)); return VK_SUCCESS; }
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL NextGipa(VkInstance, const char* n) {
    if (!strcmp(n, "vkCreateInstance")) return reinterpret_cast<PFN_vkVoidFunction>(VkCreateInstance);
    if (!strcmp(n, "vkCreateDevice")) return reinterpret_cast<PFN_vkVoidFunction>(VkCreateDevice);
    if (!strcmp(n, "vkGetPhysicalDeviceQueueFamilyProperties")) return reinterpret_cast<PFN_vkVoidFunction>(VkQueueFamilies);
    if (!strcmp(n, "vkGetPhysicalDeviceMemoryProperties")) return reinterpret_cast<PFN_vkVoidFunction>(VkMemProps);
    return nullptr;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL NextGdpa(VkDevice, const char* n) {
    if (!strcmp(n, "vkCreateSwapchainKHR")) return reinterpret_cast<PFN_vkVoidFunction>(VkCreateSwapchain);
    return nullptr;
}
static bool LayerSeesSwapchain(void* ui) {
    auto negotiate = reinterpret_cast<PFN_vkNegotiateLoaderLayerInterfaceVersion>(dlsym(ui, "HsmlUiNegotiateLoaderLayerInterfaceVersion"));
    if (!negotiate) return false;
    VkNegotiateLayerInterface ni{LAYER_NEGOTIATE_INTERFACE_STRUCT, nullptr, 2, nullptr, nullptr, nullptr};
    if (negotiate(&ni) != VK_SUCCESS || !ni.pfnGetInstanceProcAddr) return false;
    VkLayerInstanceLink il{nullptr, NextGipa, nullptr};
    VkLayerInstanceCreateInfo lci{VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO, nullptr, VK_LAYER_LINK_INFO, {}};
    lci.u.pLayerInfo = &il;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; ici.pNext = &lci;
    VkInstance inst = VK_NULL_HANDLE;
    auto ci = reinterpret_cast<PFN_vkCreateInstance>(ni.pfnGetInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance"));
    if (!ci || ci(&ici, nullptr, &inst) != VK_SUCCESS) return false;
    VkLayerDeviceLink dl{nullptr, NextGipa, NextGdpa};
    VkLayerDeviceCreateInfo ldi{VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO, nullptr, VK_LAYER_LINK_INFO, {}};
    ldi.u.pLayerInfo = &dl;
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO}; dci.pNext = &ldi;
    VkDevice dev = VK_NULL_HANDLE;
    auto cd = reinterpret_cast<PFN_vkCreateDevice>(ni.pfnGetInstanceProcAddr(inst, "vkCreateDevice"));
    if (!cd || cd(reinterpret_cast<VkPhysicalDevice>(uint64_t(0x9d)), &dci, nullptr, &dev) != VK_SUCCESS) return false;
    auto cs = reinterpret_cast<PFN_vkCreateSwapchainKHR>(ni.pfnGetDeviceProcAddr(dev, "vkCreateSwapchainKHR"));
    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.imageExtent = {2560, 1440}; sci.minImageCount = 3; sci.imageFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkSwapchainKHR sc = VK_NULL_HANDLE;
    return cs && cs(dev, &sci, nullptr, &sc) == VK_SUCCESS;
}

int main(int argc, char** argv) {
    if (argc < 3) { printf("usage: uitest <libhsml-ui.so> <game folder> [normal | layout | names | triforce]\n"); return 2; }
    if (argc > 3) g_mode = argv[3];
    if (g_mode == "layout") g_bigEvent = 84;
    if (g_mode == "triforce") g_tf = true;
    void* ui = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!ui) { printf("FAIL %s\n", dlerror()); return 1; }
    auto start = reinterpret_cast<int (*)(const HsmlApi*)>(dlsym(ui, "HsmlUiStart"));
    auto isOpen = reinterpret_cast<int (*)()>(dlsym(ui, "HsmlUiIsOpen"));
    auto openPage = reinterpret_cast<void (*)(const char*)>(dlsym(ui, "HsmlUiOpenPage"));
    if (!start || !isOpen || !openPage) { printf("FAIL exports missing\n"); return 1; }
    unsetenv("VK_LAYER_PATH"); unsetenv("VK_INSTANCE_LAYERS"); unsetenv("VK_LOADER_LAYERS_ENABLE");
    static HsmlApi api{};
    api.version = HSML_VERSION; api.size = sizeof api; api.memBase = 0x100000000000ull; api.mainBase = 0x80020000ull;
    api.gameDir = argv[2]; api.HostOf = HostOf; api.Hook = Hook; api.Log = Log; api.HostSym = HostSym; api.HookHost = HookHost;
    api.port = "hookshot"; api.exePath = "bin/hookshot"; api.release = "2.1.0";
    Check(start(&api) == 1, "HsmlUiStart: 1 (the menu is set up)");
    Via(PortWindow)("Hookshot", 1280, 720);   // (the port makes its window: hos_sdl_window)

    if (g_mode == "names") {
        Check(LogCount("hos_sdl_keys not in this port") == 1, "a missing hos_sdl_keys: one line names it");
        Check(g_hooks.empty(), "nothing hooked");
        Check(LayerSeesSwapchain(ui), "the layer sees the swapchain");
        Feed({Key(73)});
        Check(Seen("key 73"), "the port gets Insert (hands off)");
        g_mark = g_log.size();
        openPage("x"); openPage("x");
        Check(!isOpen() && LogSince("menu not opened: the port's keyboard and mouse calls were not found") && LogCount("menu not opened: the port's keyboard") == 1,
              "a mod's shortcut does not open it either: one line");
    } else if (g_mode == "layout") {
        Check(LayerSeesSwapchain(ui), "the layer sees the swapchain");
        Feed({Key(4)});
        Check(LogSince("the port's event is 84 bytes, type 7"), "an 84-byte event: one line says so");
        Check(Seen("key 4"), "that first event still reaches the port");
        Feed({Key(73), Key(5)});
        Check(Seen("key 73") && Seen("key 5"), "after it every event reaches the port (hands off), Insert too");
        Check(!isOpen() && LogCount("menu open") == 0, "the open key does not open the menu");
        g_mark = g_log.size();
        openPage("x");
        Check(!isOpen() && LogSince("menu not opened: the port's input events are not laid out as in Hookshot v2.3.2"), "a mod's shortcut does not open it: one line");
    } else {
        Check(LogCount("input: the port's SDL events and key table hooked") == 1, "input hooks: one line");
        Check(g_hooks.size() == 4, "4 port calls hooked (wait, poll, keys, window)");
        const char* lp = getenv("VK_LAYER_PATH");
        std::string dir = std::string(argv[2]) + "/hsml";
        Check(lp && !strncmp(lp, dir.c_str(), dir.size()) && strstr(lp, "/usr/share/vulkan/explicit_layer.d"), "VK_LAYER_PATH: hsml/ first, then the standard folders");
        Check(getenv("VK_INSTANCE_LAYERS") && !strcmp(getenv("VK_INSTANCE_LAYERS"), "VK_LAYER_HSML_menu"), "VK_INSTANCE_LAYERS names the layer");
        {
            std::string json = dir + "/hsml_menu_layer.json", text;
            if (FILE* f = fopen(json.c_str(), "rb")) { char b[4096]; size_t n = fread(b, 1, sizeof b - 1, f); b[n] = 0; text = b; fclose(f); }
            char full[4096];
            Check(realpath(argv[1], full) && full[0] == '/' && text.find(std::string("\"library_path\": \"") + full + "\"") != std::string::npos,
                  "the manifest's library_path is this .so, a full path");
        }
        // the layer has seen no swapchain yet: the open key does not open the menu, one line however often it is pressed
        Feed({Key(73)});
        Check(!isOpen() && LogSince("menu not opened: its Vulkan layer has not seen the game's swapchain"), "no swapchain yet: Insert does not open the menu, one line");
        Check(!Seen("key 73"), "the open key never reaches the port (its own Insert menu)");
        g_keys[73] = 1; PortRound(); g_keys[73] = 0;
        Check(g_keysSeen == 0, "the open key is not in the port's key table either");
        Feed({Key(73), Key(4)});
        Check(LogCount("menu not opened: its Vulkan layer") == 1 && Seen("key 4"), "pressed again: no second line; other keys reach the port");
        Check(LayerSeesSwapchain(ui) && LogCount("swapchain 2560x1440") == 1, "the layer sees a 2560 x 1440 swapchain");
        // closed: the port sees everything but the open key
        Feed({Key(5), Mouse(EV_MOUSE_MOTION, 10, 20), Mouse(EV_MOUSE_DOWN, 10, 20, 1), Mouse(EV_MOUSE_UP, 10, 20, 1)});
        Check(Seen("key 5") && Seen("motion 10,20") && g_seen.size() == 4, "closed: keys, motion and buttons reach the port");
        { HosSdlEvent w{}; w.type = EV_MOUSE_WHEEL; w.wheel = 1; HosSdlEvent t{}; t.type = EV_TEXT; strcpy(t.text, "q"); Feed({w, t}); }
        Check(g_seen.size() == 2 && Seen("text q"), "closed: wheel and text reach the port");
        Check(!LogSince("test: imgui"), "closed: nothing goes to ImGui");
        g_keys[4] = 1; g_keys[73] = 1; PortRound(); g_keys[73] = 0;
        Check(g_keysSeen == 1, "closed: the key table has A, not Insert");
        g_keys[4] = 0; PortRound();
        // open
        g_mark = g_log.size();
        Feed({Key(73)});
        Check(isOpen() && LogSince("menu open") && !Seen("key 73"), "Insert opens the menu (the port does not get it)");
        Check(g_menuMsg == 1 && g_textInput == 1, "the port was told (WM_APP + 8, 1: it lets the mouse go), text input on");
        // while open the port's handler gets none of it; ImGui gets keys, the mouse in swapchain pixels, wheel, text
        g_keys[4] = 1;
        HosSdlEvent w{}; w.type = EV_MOUSE_WHEEL; w.wheel = -1; HosSdlEvent t{}; t.type = EV_TEXT; strcpy(t.text, "a");
        Feed({Key(4), Mouse(EV_MOUSE_MOTION, 100, 50), Mouse(EV_MOUSE_DOWN, 100, 50, 1), Mouse(EV_MOUSE_UP, 100, 50, 1), Mouse(EV_MOUSE_DOWN, 100, 50, 3), w, t});
        Check(g_seen.empty(), "open: the port's handler saw none of 7 events");
        Check(!LogSince("test: imgui key 4"), "open, no text field: A is not ImGui's (the keyboard plays the game)");
        Check(LogSince("test: imgui mouse at 200,100"), "open: the mouse at 100,50 (window units) is 200,100 in pixels");
        Check(LogSince("test: imgui mouse button 0 down at 200,100") && LogSince("test: imgui mouse button 0 up") && LogSince("test: imgui mouse button 1 down"), "open: left and right button (SDL 1, 3 = ImGui 0, 1)");
        Check(LogSince("test: imgui wheel -1.0") && LogSince("test: imgui text \"a\""), "open: wheel and text to ImGui");
        Check(g_keysSeen == 1, "open: the port's key table has A (held): the game reads it");
        if (g_tf) {   // text of 64 bytes in the port's struct: the menu takes 31 bytes, not through half a character
            g_longText = std::string(30, 'b') + "\xC3\xA9" + "tail";   // (the 31-byte cut falls inside the 2-byte e-acute)
            g_mark = g_log.size();
            { HosSdlEvent lt{}; lt.type = EV_TEXT; Feed({lt}); }
            Check(g_seen.empty() && LogSince((std::string("test: imgui text \"") + std::string(30, 'b') + "\"").c_str()),
                  "triforce: long text: cut at 30 bytes before the split character, nothing to the port");
            g_longText = std::string(29, 'c') + "\xC3\xA9" + "tail";   // (fits: 31 bytes with the character)
            g_mark = g_log.size();
            { HosSdlEvent lt{}; lt.type = EV_TEXT; Feed({lt}); }
            Check(LogSince((std::string("test: imgui text \"") + std::string(29, 'c') + "\xC3\xA9\"").c_str()), "triforce: the character that fits whole is kept");
        }

        g_mark = g_log.size();
        g_keys[4] = 0; PortRound();
        Check(LogSince("test: key up scancode 4"), "A let go: a key up from SDL's table");
        g_keys[224] = 1; g_mark = g_log.size(); Feed({Key(224)});
        Check(LogSince("test: imgui mods 1"), "open: Ctrl held: ImGui's Ctrl on");
        g_keys[224] = 0; g_mark = g_log.size(); PortRound();
        Check(LogSince("test: imgui mods 0"), "Ctrl let go: off");
        { HosSdlEvent f{}; f.type = EV_FOCUS_LOST; Feed({f}); }
        Check(Seen("type 5"), "open: focus lost still reaches the port");
        // closed again: the mouse taken back, everything reaches the port
        g_mark = g_log.size();
        Feed({Key(73)});
        Check(!isOpen() && LogSince("menu closed") && g_menuMsg == 0 && g_textInput == 0, "Insert closes it; the port takes the mouse back (WM_APP + 8, 0), text input off");
        Feed({Key(4), Mouse(EV_MOUSE_MOTION, 1, 2)});
        Check(Seen("key 4") && Seen("motion 1,2"), "closed again: the port gets keys and motion");
    }
    printf("ui-test %s: %s\n", g_mode.c_str(), g_fail ? "FAILED" : "ok");
    return g_fail ? 1 : 0;
}
