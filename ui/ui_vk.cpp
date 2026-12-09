// hsml-ui.dll / libhsml-ui.so: the PC host of the shared menu (menu.cpp), its part that is the same on Windows and Linux
// (ui_host.hpp says how the host is split; ui_win.cpp and ui_linux.cpp are the rest). <game>\hsml\hsml-ui.dll (Linux:
// <game>/hsml/libhsml-ui.so), loaded by the core before the mods.
// Linux: the .so is also a Vulkan layer (as Immersive First Person's overlay, which this file comes from): HsmlUiStart
// writes a layer manifest into <game>/hsml and points the Vulkan loader at it through the process environment, before
// the port creates its instance. Windows (2.1.1): no layer; the same entry points sit in the process above the Vulkan
// loader (ui_win.cpp OsVulkan: vulkan-1.dll's vkGetInstanceProcAddr and vkGetDeviceProcAddr lead to InGetInstanceProcAddr
// and InGetDeviceProcAddr below), since the loader ignores the layer variables in a game run as administrator. While
// the menu is open the layer draws Dear ImGui onto each swapchain image right before present (one render pass, load op
// LOAD). Closed: present passes through untouched, unless a mod has something
// to draw on the game's picture (HsmlMenuPage::Overlay, a crosshair): then only that is drawn.
// Input: the game window's mouse and keyboard (Windows: subclassed WndProc; Linux: the port's SDL event calls; the open
// key toggles the menu) and the game's pads: the menu hooks the pad reads itself (GetNpadStates' forwarders), takes
// buttons and the left stick from them and, while it is open, clears them for the game. It hooks first, so every mod's
// own pad hook sees the cleared states too.
// Dear ImGui: vendor/imgui (MIT), the SDK's version (sdk/hsml_imconfig.h).
#include "ui_host.hpp"
#include "hsml_thunk.hpp"
#ifdef _WIN32
#include "image_win.hpp"
#else
#include "image_linux.hpp"
#endif

namespace hsmlui {

#define LAYER_NAME "VK_LAYER_HSML_menu"
const HsmlApi* g_api;
const HsmlCoreUi* g_core;      // the core's log ring (HsmlUiCore; 0 with a core before 2.1): for the Log page
char g_settingsPath[MAX_PATH];
volatile LONG g_open;          // menu shown
bool g_noDraw;                 // ImGui failed to start: the menu stays closed
// The layer has seen the game's swapchain (L_CreateSwapchainKHR on the port's device). Until then the menu does not
// open: a menu that can't draw (no Vulkan layer in this run: a Vulkan loader that ignored HSML's layer, Wine / Proton's
// own loader, a port on another graphics API) would otherwise "open" unseen on its key or pad gesture and take the
// pads from the game. 2.1: before, only a failed ImGui start (g_noDraw) kept it closed
volatile bool g_layerLive;
const char* g_blocked;         // (ui_host.hpp)
CRITICAL_SECTION g_cs;         // ImGui is used from the render thread (present) and the window thread (WndProc)
volatile LONG g_keyCap;        // the HSML page records the open key
volatile bool g_overMenu;      // the mouse is over the menu window (ImGui's WantCaptureMouse, last frame)
// With "the game keeps the controller" (pass_input): until when the game gets no buttons pressed since a mouse button
// went down over the menu (the ports feed the mouse into the pad states, so a click on the menu would also be the
// game button it is assigned to), and until when the mouse counts as being on the menu. GetTickCount ms
volatile DWORD g_moveUntil, g_btnUntil;
bool MouseOnMenu() { return g_open && (g_overMenu || static_cast<LONG>(g_moveUntil - GetTickCount()) > 0); }
bool MouseClicksMenu() {
    if (!g_open) return false;
    DWORD now = GetTickCount();
    bool held = g_overMenu && OsMouseHeld();
    if (held) g_btnUntil = now + MOUSE_HOLD_MS;
    return static_cast<LONG>(g_btnUntil - now) > 0;
}

// The keyboard and mouse play the game while the menu is open (2.1, user 2026-11-26: the mouse can work the menu anyway;
// only the controller needs the choice "menu or game"). The ports put keyboard, mouse and controller into the same pad
// states, so they can't be told apart there: instead, while a key the game reads is down (or a mouse button away from
// the menu), and KBM_TAIL_MS after, the pad states go to the game as they are and not to the menu; with none down they
// are the controller's and go where "Controller input in menu" says. Not while the menu is typing (a text field, the
// open key's recording): those keys are the menu's. A controller pressed together with a key reaches the game too
volatile bool g_wantText;
volatile DWORD g_kbmAt;        // GetTickCount of the last such key or button seen down (0: none lately)
constexpr DWORD KBM_TAIL_MS = 200;   // (a key's release reaches the pad states a read or two later)
bool KbmPlays() {
    if (!g_open) return false;
    DWORD now = GetTickCount();
    // (g_typed: the keys still down when the typing ends, Enter or Esc, are not the game's until all are let go)
    static volatile bool g_typed;
    bool typing = g_wantText || g_keyCap, keys = OsKeysHeld();
    if (typing) g_typed = true; else if (!keys) g_typed = false;
    if ((!typing && !g_typed && keys) || (OsMouseHeld() && !g_overMenu)) { g_kbmAt = now ? now : 1; return true; }
    DWORD at = g_kbmAt;
    if (!at) return false;
    if (now - at < KBM_TAIL_MS) return true;
    g_kbmAt = 0;
    return false;
}

Lock::Lock() { EnterCriticalSection(&g_cs); }
Lock::~Lock() { LeaveCriticalSection(&g_cs); }

void UiLog(const char* fmt, ...) {
    if (!g_api || !g_api->Log) return;
    char b[1024];
    va_list a; va_start(a, fmt); vsnprintf(b, sizeof b, fmt, a); va_end(a);
    g_api->Log("hsml-ui", b);
}

volatile DWORD g_ownToggle;    // GetTickCount of the last open / close by the menu's own key or pad gesture (0: none yet)
void SetOpen(bool on, bool own) {
    if (on && g_noDraw) return;
    if (on && !g_layerLive) {   // (one line per run: the key or gesture may be pressed again and again)
        static volatile LONG said;
        if (!InterlockedExchange(&said, 1)) UiLog("menu not opened: its Vulkan layer has not seen the game's swapchain (no layer in this run?), so it could not draw; the pads stay the game's");
        return;
    }
    if (on && g_blocked) {   // (Linux: the port's input calls are not the ones this menu knows; one line per run)
        static volatile LONG said;
        if (!InterlockedExchange(&said, 1)) UiLog("menu not opened: %s", g_blocked);
        return;
    }
    LONG was = InterlockedExchange(&g_open, on ? 1 : 0);
    if ((was != 0) == on) return;
    if (own) { DWORD t = GetTickCount(); g_ownToggle = t ? t : 1; }
    if (on) hsui::Opened();
    UiLog("menu %s", on ? "open" : "closed");
}

// ---- settings: <game>\hsml\hsml.txt ----
void SaveSettings() {
    char t[2048];   // (2.0.2: was 1024, the text is ~1.3 KB: the rest of the buffer went into the file, win_w on were lost)
    int n = hsui::SettingsWrite(t, sizeof t);
    if (n < 0 || n >= static_cast<int>(sizeof t)) { UiLog("settings: not saved (too long)"); return; }
    if (FILE* f = fopen(g_settingsPath, "wb")) { fwrite(t, 1, static_cast<size_t>(n), f); fclose(f); }
    else UiLog("settings: could not write %s", g_settingsPath);
}
bool ReadText(const char* path, char* out, size_t cap) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    size_t n = fread(out, 1, cap - 1, f);
    out[n] = 0;
    fclose(f);
    return true;
}

// ---- pads: GetNpadStates' forwarders (the same five Immersive First Person and Ragdoll Button hook) ----
// states are 0x28 bytes: sampling s64, buttons u64, sticks s32[4], attributes; the newest first
const u64 F_NPAD[5] = {0x8566b410, 0x8566ac30, 0x8566b500, 0x8566b5f0, 0x8566ad20};   // as in the builds HSML was made on
// their thunks in main (sdk/hsml_thunk.hpp): F_NPAD moves with the SDK module (Longshot 4.x builds made from another
// exefs), the thunks don't, so each forwarder is looked up through its thunk first
const u64 F_NPAD_THUNK[5] = {0x83c627f0, 0x83c62800, 0x83c62810, 0x83c62820, 0x83c62830};
typedef u64 (*GuestFn)(void* ctx, u64, u64, u64);
GuestFn o_npad[5];
struct PadSlot { volatile u64 buttons; volatile float lx, ly; volatile u64 tick; };
PadSlot g_slot[5][10];   // per forwarder and npad id (0..7, 8 = handheld, 9 = other)
u64 g_base[5][10];       // the buttons held while no mouse button works the menu (what the game keeps during a click)
volatile u64 g_padButtons; volatile float g_padLx, g_padLy;
volatile bool g_padMute;   // a mod took the press that is held now (it records a button): the menu does not act on it
CRITICAL_SECTION g_padCs;

template<typename T> T* GuestPtr(u64 a) { return a ? reinterpret_cast<T*>(a + g_api->memBase) : nullptr; }

void PadCombine() {
    u64 now = GetTickCount64(), b = 0; float lx = 0, ly = 0;
    for (auto& row : g_slot) for (PadSlot& s : row) {
        if (now - s.tick > 250) continue;   // a pad nobody reads any more
        b |= s.buttons;
        if (s.lx * s.lx + s.ly * s.ly > lx * lx + ly * ly) { lx = s.lx; ly = s.ly; }
    }
    // the mods' pages see every change first: a press one of them takes is not the menu's (before the buttons are
    // published, so no frame in between acts on it)
    static volatile u64 sent;
    if (b != sent) {
        sent = b;
        bool taken = hsui::Input(HSML_IN_PAD, static_cast<int>(b & 0xffffffffu), static_cast<int>(b >> 32)) != 0;
        if (taken) g_padMute = b != 0; else if (!b) g_padMute = false;
    }
    g_padButtons = b; g_padLx = lx; g_padLy = ly;
    EnterCriticalSection(&g_padCs);
    static u64 logged; static int lines;
    if (hsui::g_set.padLog && b != logged && lines < 3000) {   // pad_log = 1 in hsml.txt
        logged = b; lines++;
        UiLog("pad: buttons %05llx%s%s%s", static_cast<unsigned long long>(b), b & 0x10 ? " L3" : "", b & 0x20 ? " R3" : "", lines == 3000 ? " (last line of the pad log in this run)" : "");
    }
    bool toggle = hsui::PadGesture(b, static_cast<double>(now) / 1000.0);
    LeaveCriticalSection(&g_padCs);
    if (toggle) SetOpen(!g_open);
}

template<int K> u64 D_npad(void* c, u64 a, u64 b, u64 d) {
    u64* x = static_cast<u64*>(c);   // guest registers: GetNpadStates(states, count, const NpadIdType& id)
    u64 out = x[0], n = x[1], idp = x[2];
    u64 r = o_npad[K](c, a, b, d);
    u64 cnt = static_cast<u32>(x[0]);
    if (cnt > n) cnt = n;
    if (cnt > 16) cnt = 16;
    if (cnt > 0 && out) {
        const u32* ip = GuestPtr<u32>(idp);
        u32 id = ip ? *ip : 0xff;
        int slot = id < 8 ? static_cast<int>(id) : id == 0x20 ? 8 : 9;
        PadSlot& s = g_slot[K][slot];
        const u8* st = GuestPtr<u8>(out);
        s.buttons = *reinterpret_cast<const u64*>(st + 8);
        const s32* ax = reinterpret_cast<const s32*>(st + 0x10);
        s.lx = static_cast<float>(ax[0]) / 32767.f; s.ly = static_cast<float>(ax[1]) / 32767.f;
        s.tick = GetTickCount64();
        PadCombine();
        // open: the game gets no buttons and sticks. With "the game keeps the controller" it gets all of them, but
        // not what was pressed since a mouse button went down over the menu: what it held before that click (the
        // aim, the shield) stays held
        // (the same while the keyboard or mouse plays: KbmPlays)
        bool pass = hsui::g_set.passInput != 0 || KbmPlays() || hsui::Folded(), click = pass && MouseClicksMenu();
        if (!click) g_base[K][slot] = s.buttons;
        if (g_open && !pass) for (u64 i = 0; i < cnt; i++) memset(GuestPtr<u8>(out + 0x28 * i) + 8, 0, 0x18);
        else if (click) for (u64 i = 0; i < cnt; i++) *GuestPtr<u64>(out + 0x28 * i + 8) &= g_base[K][slot];
    }
    return r;
}

// ---- the ports' own mouse camera (hos_mouse_camera, a host function): while the mouse is on the menu its counts are
// taken away first (hos_mouse_take), so moving it over the menu turns no camera. As Immersive First Person does ----
typedef void (*MouseCamFn)(u64 cam);
typedef int (*MouseTakeFn)(int* dx, int* dy);
MouseCamFn o_mcam;
MouseTakeFn g_take;
void D_mcam(u64 cam) {
    if (MouseOnMenu() && g_take) { int dx = 0, dy = 0; g_take(&dx, &dy); }
    o_mcam(cam);
}

// ---- dispatch (one instance, one device: the port's) ----
LayerState g;
// Windows (ui_win.cpp OsVulkan): the Vulkan loader's own vkGetInstanceProcAddr / vkGetDeviceProcAddr, which the entry
// points below call instead of a next layer's. 0 on Linux: a layer, the next one comes from the loader's chain
PFN_vkGetInstanceProcAddr g_belowGipa;
PFN_vkGetDeviceProcAddr g_belowGdpa;

#define DFN(n) PFN_##n n
struct {
    DFN(vkDestroyInstance); DFN(vkGetPhysicalDeviceQueueFamilyProperties);
    DFN(vkDestroyDevice); DFN(vkGetDeviceQueue); DFN(vkGetDeviceQueue2); DFN(vkCreateSwapchainKHR); DFN(vkDestroySwapchainKHR);
    DFN(vkGetSwapchainImagesKHR); DFN(vkQueuePresentKHR); DFN(vkCreateImageView); DFN(vkDestroyImageView);
    DFN(vkCreateFramebuffer); DFN(vkDestroyFramebuffer); DFN(vkCreateRenderPass); DFN(vkDestroyRenderPass);
    DFN(vkCreateCommandPool); DFN(vkAllocateCommandBuffers); DFN(vkBeginCommandBuffer); DFN(vkEndCommandBuffer);
    DFN(vkResetCommandBuffer); DFN(vkCmdBeginRenderPass); DFN(vkCmdEndRenderPass); DFN(vkQueueSubmit);
    DFN(vkCreateFence); DFN(vkDestroyFence); DFN(vkWaitForFences); DFN(vkResetFences); DFN(vkCreateSemaphore);
    DFN(vkDestroySemaphore); DFN(vkCreateDescriptorPool); DFN(vkDeviceWaitIdle); DFN(vkQueueWaitIdle);
    DFN(vkGetPhysicalDeviceMemoryProperties);
    DFN(vkCreateImage); DFN(vkDestroyImage); DFN(vkGetImageMemoryRequirements); DFN(vkAllocateMemory); DFN(vkFreeMemory);
    DFN(vkBindImageMemory); DFN(vkCreateBuffer); DFN(vkDestroyBuffer); DFN(vkGetBufferMemoryRequirements); DFN(vkBindBufferMemory);
    DFN(vkMapMemory); DFN(vkUnmapMemory); DFN(vkCmdPipelineBarrier); DFN(vkCmdCopyBufferToImage); DFN(vkCreateSampler); DFN(vkDestroySampler);
} d;

PFN_vkVoidFunction ImguiLoad(const char* name, void*) {
    PFN_vkVoidFunction f = g.gdpa && g.dev ? g.gdpa(g.dev, name) : nullptr;
    return f ? f : g.gipa(g.inst, name);
}

// ---- swapchain resources ----
void FreeSwapchainRes() {
    if (!g.dev) return;
    for (uint32_t i = 0; i < g.n; i++) {
        if (g.fence[i]) { d.vkWaitForFences(g.dev, 1, &g.fence[i], VK_TRUE, 1000000000ull); d.vkDestroyFence(g.dev, g.fence[i], nullptr); }
        if (g.sem[i]) d.vkDestroySemaphore(g.dev, g.sem[i], nullptr);
        if (g.fb[i]) d.vkDestroyFramebuffer(g.dev, g.fb[i], nullptr);
        if (g.view[i]) d.vkDestroyImageView(g.dev, g.view[i], nullptr);
        g.fence[i] = VK_NULL_HANDLE; g.sem[i] = VK_NULL_HANDLE; g.fb[i] = VK_NULL_HANDLE; g.view[i] = VK_NULL_HANDLE;
    }
    g.n = 0; g.vkReady = false;
}

bool MakeSwapchainRes(uint32_t fam) {
    if (!g.rp) {
        VkAttachmentDescription a{};
        a.format = g.fmt; a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; a.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sp{};
        sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &ref;
        VkSubpassDependency dep{};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL; dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT; dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        ci.attachmentCount = 1; ci.pAttachments = &a; ci.subpassCount = 1; ci.pSubpasses = &sp; ci.dependencyCount = 1; ci.pDependencies = &dep;
        if (d.vkCreateRenderPass(g.dev, &ci, nullptr, &g.rp) != VK_SUCCESS) return false;
    }
    if (!g.pool || g.poolFam != fam) {
        VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        ci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; ci.queueFamilyIndex = fam;
        if (d.vkCreateCommandPool(g.dev, &ci, nullptr, &g.pool) != VK_SUCCESS) return false;
        g.poolFam = fam;
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = g.pool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 9;
        if (d.vkAllocateCommandBuffers(g.dev, &ai, g.cmd) != VK_SUCCESS) return false;
        // the loader wants dispatchable objects made by a layer to carry the device's dispatch pointer
        for (auto& c : g.cmd) *reinterpret_cast<void**>(c) = *reinterpret_cast<void**>(g.dev);
    }
    uint32_t n = 0;
    d.vkGetSwapchainImagesKHR(g.dev, g.sc, &n, nullptr);
    if (n > 8) n = 8;
    d.vkGetSwapchainImagesKHR(g.dev, g.sc, &n, g.img);
    for (uint32_t i = 0; i < n; i++) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = g.img[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = g.fmt;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (d.vkCreateImageView(g.dev, &vi, nullptr, &g.view[i]) != VK_SUCCESS) return false;
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = g.rp; fi.attachmentCount = 1; fi.pAttachments = &g.view[i];
        fi.width = g.ext.width; fi.height = g.ext.height; fi.layers = 1;
        if (d.vkCreateFramebuffer(g.dev, &fi, nullptr, &g.fb[i]) != VK_SUCCESS) return false;
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; fc.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        d.vkCreateFence(g.dev, &fc, nullptr, &g.fence[i]);
        VkSemaphoreCreateInfo sc{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        d.vkCreateSemaphore(g.dev, &sc, nullptr, &g.sem[i]);
    }
    g.n = n;
    g.vkReady = true;
    return true;
}

float g_styleScale;   // the Menu size ImGui's style was last set for
unsigned g_frameNo;   // frames drawn so far (which textures the frame being built uses)
// Text (HSML Settings > Menu > Text): Classic = ImGui's built-in 13 px font, scaled by Menu size (soft between 100,
// 200 and 300 %); Sharp = Windows' Segoe UI (<Windows>\Fonts\segoeui.ttf, nothing is shipped; Linux: a system sans
// font, ui_linux.cpp OsFont) built at 13 px x Menu size and drawn 1:1. Built again when Menu size or the choice
// changes: between two frames, the device idle first (a frame in flight may still read the old texture); ImGui's
// Vulkan backend makes the new texture at the next NewFrame. No font file or a file ImGui can't read: Classic
char g_fontPath[MAX_PATH];   // "" = no font here: no Text row in the menu
const char* g_fontName = "";
bool g_fontSharp; float g_fontAt;
void SetFont(float sc, bool gpu) {
    ImGuiIO& io = ImGui::GetIO();
    bool sharp = hsui::g_set.textSharp && g_fontPath[0];
    if (gpu) { d.vkDeviceWaitIdle(g.dev); ImGui_ImplVulkan_DestroyFontsTexture(); }
    io.Fonts->Clear();
    ImFont* f = nullptr;
    if (sharp) {
        ImFontConfig fc;
        fc.OversampleH = 2; fc.OversampleV = 1;
        f = io.Fonts->AddFontFromFileTTF(g_fontPath, 13.f * sc, &fc);
        if (!f) UiLog("text: %s could not be read: Classic", g_fontPath);
    }
    if (!f) { io.Fonts->AddFontDefault(); sharp = false; }
    hsui::FontScale(sharp ? sc : 1.f);
    g_fontSharp = sharp; g_fontAt = sc;
    if (sharp) UiLog("text: Sharp (%s at %.1f px)", g_fontName, 13.f * sc); else UiLog("text: Classic (13 px, scaled %.2f)", sc);
}
bool InitImgui(VkQueue q, uint32_t fam) {
    if (g.imgui) return true;
    if (!OsWindowReady()) return false;
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16};
    VkDescriptorPoolCreateInfo dp{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dp.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT; dp.maxSets = 16; dp.poolSizeCount = 1; dp.pPoolSizes = &ps;
    if (d.vkCreateDescriptorPool(g.dev, &dp, nullptr, &g.dpool) != VK_SUCCESS) return false;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;
    g_styleScale = static_cast<float>(hsui::g_set.menuSize) / 100.f;
    SetFont(g_styleScale, false);
    hsui::Style(g_styleScale, false);
    OsImguiInit();
    io.BackendFlags |= ImGuiBackendFlags_HasGamepad;  // ours (the game's pads), Win32's XInput is compiled out
    if (!ImGui_ImplVulkan_LoadFunctions(g.api ? g.api : VK_API_VERSION_1_1, ImguiLoad)) { UiLog("vulkan functions for imgui missing"); return false; }
    ImGui_ImplVulkan_InitInfo ii{};
    ii.ApiVersion = g.api ? g.api : VK_API_VERSION_1_1;
    ii.Instance = g.inst; ii.PhysicalDevice = g.phys; ii.Device = g.dev; ii.QueueFamily = fam; ii.Queue = q;
    ii.DescriptorPool = g.dpool; ii.RenderPass = g.rp; ii.MinImageCount = g.minCount < 2 ? 2 : g.minCount;
    ii.ImageCount = g.n < ii.MinImageCount ? ii.MinImageCount : g.n; ii.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    if (!ImGui_ImplVulkan_Init(&ii)) { UiLog("ImGui_ImplVulkan_Init failed"); return false; }
    g.imgui = true; g.imguiFam = fam;
    UiLog("imgui ready (%ux%u, %u images, format %d, queue family %u)", g.ext.width, g.ext.height, g.n, g.fmt, fam);
    return true;
}

// draw the menu onto image idx; returns the semaphore present must wait on (or null: draw nothing)
VkSemaphore DrawMenu(VkQueue q, uint32_t idx, const VkPresentInfoKHR* pi) {
    int qi = -1;
    for (int i = 0; i < g.nq; i++) if (g.queues[i] == q) qi = i;
    if (qi < 0) return VK_NULL_HANDLE;
    uint32_t fam = g.qfam[qi];
    if (fam >= g.nfam || !(g.fams[fam].queueFlags & VK_QUEUE_GRAPHICS_BIT)) return VK_NULL_HANDLE;
    if (!g.vkReady && !MakeSwapchainRes(fam)) { UiLog("swapchain resources failed"); return VK_NULL_HANDLE; }
    if (idx >= g.n) return VK_NULL_HANDLE;
    Lock k;
    if (!InitImgui(q, fam)) { g_noDraw = true; InterlockedExchange(&g_open, 0); UiLog("the menu stays closed in this run"); return VK_NULL_HANDLE; }
    ImGuiIO& io = ImGui::GetIO();
    // Menu size changed: the style again, between two frames
    {
        float sc = static_cast<float>(hsui::g_set.menuSize) / 100.f;
        bool sharp = hsui::g_set.textSharp && g_fontPath[0];
        if (sc != g_styleScale || sharp != g_fontSharp) {
            if (sharp != g_fontSharp || (sharp && sc != g_fontAt)) SetFont(sc, true);
            hsui::Style(sc, false);
            if (sc != g_styleScale) UiLog("menu size %d %%", hsui::g_set.menuSize);
            g_styleScale = sc;
        }
    }
    bool open = g_open != 0;   // closed: only what the mods draw on the game's picture
    // the game keeps the controller, or the pad states are the keyboard's (KbmPlays): the mouse works the menu
    if (hsui::g_set.passInput || !open || g_padMute || KbmPlays()) hsui::FeedPad(0, 0, 0);
    else hsui::FeedPad(g_padButtons, g_padLx, g_padLy);
    io.MouseDrawCursor = open;  // the port hides the system cursor
    g.curQ = q;
    g_frameNo++;
    ImGui_ImplVulkan_NewFrame();
    OsImguiNewFrame();
    io.DisplaySize = ImVec2(static_cast<float>(g.ext.width), static_cast<float>(g.ext.height));  // swapchain, not the client rect
    ImGui::NewFrame();
    if (open) { hsui::Build(); if (hsui::TakeClose()) SetOpen(false); }   // (the title bar's X)
    else hsui::Notice();   // (the start notice: menu closed, the first seconds only)
    hsui::Overlays();
    ImGui::Render();
    g_overMenu = open && io.WantCaptureMouse;
    g_wantText = open && io.WantTextInput;
    d.vkWaitForFences(g.dev, 1, &g.fence[idx], VK_TRUE, UINT64_MAX);
    d.vkResetFences(g.dev, 1, &g.fence[idx]);
    VkCommandBuffer cb = g.cmd[idx];
    d.vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    d.vkBeginCommandBuffer(cb, &bi);
    VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rb.renderPass = g.rp; rb.framebuffer = g.fb[idx]; rb.renderArea.extent = g.ext;
    d.vkCmdBeginRenderPass(cb, &rb, VK_SUBPASS_CONTENTS_INLINE);
    ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cb);
    d.vkCmdEndRenderPass(cb);
    d.vkEndCommandBuffer(cb);
    VkPipelineStageFlags st[8];
    for (auto& s : st) s = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = pi->waitSemaphoreCount > 8 ? 8 : pi->waitSemaphoreCount; si.pWaitSemaphores = pi->pWaitSemaphores; si.pWaitDstStageMask = st;
    si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1; si.pSignalSemaphores = &g.sem[idx];
    if (d.vkQueueSubmit(q, 1, &si, g.fence[idx]) != VK_SUCCESS) return VK_NULL_HANDLE;
    return g.sem[idx];
}

// ---- the mods' images (menu.hpp Host::Image): decoded with GDI+ (Linux: stb_image), one Vulkan texture each, made on
// the render thread the first time that image shows. At most 12 are kept (the descriptor pool has 16 sets): when a
// thirteenth is wanted the one not shown for the longest time goes, never one the frame being built already uses ----
struct Tex { char dir[MAX_PATH]; int index, w, h; VkImage img; VkDeviceMemory mem; VkImageView view; VkDescriptorSet set; bool none; unsigned used; };
Tex g_tex[12]; int g_ntex;
uint32_t MemType(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < g.mem.memoryTypeCount; i++) if ((bits >> i & 1) && (g.mem.memoryTypes[i].propertyFlags & want) == want) return i;
    return UINT32_MAX;
}
bool MakeTexture(Tex& t, const unsigned char* rgba) {
    if (!d.vkCreateImage || !d.vkCmdCopyBufferToImage || !d.vkCreateSampler || !g.pool || !g.curQ || !g.mem.memoryTypeCount) return false;
    VkDeviceSize bytes = static_cast<VkDeviceSize>(t.w) * t.h * 4;
    VkBuffer buf = VK_NULL_HANDLE; VkDeviceMemory bufMem = VK_NULL_HANDLE;
    bool ok = false;
    do {
        VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ic.imageType = VK_IMAGE_TYPE_2D; ic.format = VK_FORMAT_R8G8B8A8_UNORM; ic.extent = {static_cast<uint32_t>(t.w), static_cast<uint32_t>(t.h), 1};
        ic.mipLevels = 1; ic.arrayLayers = 1; ic.samples = VK_SAMPLE_COUNT_1_BIT; ic.tiling = VK_IMAGE_TILING_OPTIMAL;
        ic.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT; ic.sharingMode = VK_SHARING_MODE_EXCLUSIVE; ic.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (d.vkCreateImage(g.dev, &ic, nullptr, &t.img) != VK_SUCCESS) break;
        VkMemoryRequirements mr; d.vkGetImageMemoryRequirements(g.dev, t.img, &mr);
        VkMemoryAllocateInfo ma{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ma.allocationSize = mr.size; ma.memoryTypeIndex = MemType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (ma.memoryTypeIndex == UINT32_MAX || d.vkAllocateMemory(g.dev, &ma, nullptr, &t.mem) != VK_SUCCESS) break;
        if (d.vkBindImageMemory(g.dev, t.img, t.mem, 0) != VK_SUCCESS) break;
        VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bc.size = bytes; bc.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT; bc.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (d.vkCreateBuffer(g.dev, &bc, nullptr, &buf) != VK_SUCCESS) break;
        d.vkGetBufferMemoryRequirements(g.dev, buf, &mr);
        ma.allocationSize = mr.size; ma.memoryTypeIndex = MemType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (ma.memoryTypeIndex == UINT32_MAX || d.vkAllocateMemory(g.dev, &ma, nullptr, &bufMem) != VK_SUCCESS) break;
        if (d.vkBindBufferMemory(g.dev, buf, bufMem, 0) != VK_SUCCESS) break;
        void* map = nullptr;
        if (d.vkMapMemory(g.dev, bufMem, 0, bytes, 0, &map) != VK_SUCCESS || !map) break;
        memcpy(map, rgba, static_cast<size_t>(bytes));
        d.vkUnmapMemory(g.dev, bufMem);
        VkCommandBuffer cb = g.cmd[8];
        d.vkResetCommandBuffer(cb, 0);
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (d.vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) break;
        VkImageMemoryBarrier br{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        br.srcQueueFamilyIndex = br.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; br.image = t.img;
        br.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        br.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; br.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; br.srcAccessMask = 0; br.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        d.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &br);
        VkBufferImageCopy cp{};
        cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; cp.imageExtent = ic.extent;
        d.vkCmdCopyBufferToImage(cb, buf, t.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
        br.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; br.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; br.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; br.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        d.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &br);
        if (d.vkEndCommandBuffer(cb) != VK_SUCCESS) break;
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
        if (d.vkQueueSubmit(g.curQ, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS) break;
        d.vkQueueWaitIdle(g.curQ);
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = t.img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = VK_FORMAT_R8G8B8A8_UNORM; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (d.vkCreateImageView(g.dev, &vi, nullptr, &t.view) != VK_SUCCESS) break;
        if (!g.samp) {
            VkSamplerCreateInfo sc{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            sc.magFilter = sc.minFilter = VK_FILTER_LINEAR; sc.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
            sc.addressModeU = sc.addressModeV = sc.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; sc.maxLod = 1.f; sc.maxAnisotropy = 1.f;
            if (d.vkCreateSampler(g.dev, &sc, nullptr, &g.samp) != VK_SUCCESS) { g.samp = VK_NULL_HANDLE; break; }
        }
        t.set = ImGui_ImplVulkan_AddTexture(g.samp, t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        ok = t.set != VK_NULL_HANDLE;
    } while (false);
    if (buf) d.vkDestroyBuffer(g.dev, buf, nullptr);
    if (bufMem) d.vkFreeMemory(g.dev, bufMem, nullptr);
    if (!ok) {
        if (t.view) d.vkDestroyImageView(g.dev, t.view, nullptr);
        if (t.img) d.vkDestroyImage(g.dev, t.img, nullptr);
        if (t.mem) d.vkFreeMemory(g.dev, t.mem, nullptr);
        t.view = VK_NULL_HANDLE; t.img = VK_NULL_HANDLE; t.mem = VK_NULL_HANDLE; t.set = VK_NULL_HANDLE;
    }
    return ok;
}
void FreeTexture(Tex& t, bool set) {
    if (set && t.set && g.imgui) ImGui_ImplVulkan_RemoveTexture(t.set);
    if (t.view) d.vkDestroyImageView(g.dev, t.view, nullptr);
    if (t.img) d.vkDestroyImage(g.dev, t.img, nullptr);
    if (t.mem) d.vkFreeMemory(g.dev, t.mem, nullptr);
    t.view = VK_NULL_HANDLE; t.img = VK_NULL_HANDLE; t.mem = VK_NULL_HANDLE; t.set = VK_NULL_HANDLE;
}
int HostImageCount(const char* dir) { return img::Count(dir); }
// (render thread, inside a frame)
bool HostImage(const char* dir, int index, unsigned long long* tex, int* w, int* h) {
    *tex = 0;
    for (int i = 0; i < g_ntex; i++) if (g_tex[i].index == index && !strcmp(g_tex[i].dir, dir)) {
        Tex& t = g_tex[i];
        t.used = g_frameNo;
        if (t.none) return false;
        *w = t.w; *h = t.h; *tex = static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(t.set));
        return true;
    }
    Tex* slot = nullptr;
    if (g_ntex < 12) slot = &g_tex[g_ntex++];
    else {
        for (Tex& o : g_tex) if (o.used != g_frameNo && (!slot || static_cast<int>(o.used - slot->used) < 0)) slot = &o;
        if (!slot) return false;
        // the frames that drew it are older than this one: once the queue is idle nothing uses it any more
        if (slot->img && g.curQ) d.vkQueueWaitIdle(g.curQ);
        FreeTexture(*slot, true);
    }
    Tex& t = *slot;
    t = {};
    t.index = index; t.used = g_frameNo;
    snprintf(t.dir, sizeof t.dir, "%s", dir);
    std::vector<unsigned char> rgba;
    if (!img::Load(dir, index, 512, &rgba, &t.w, &t.h)) { t.none = true; return false; }
    if (!MakeTexture(t, rgba.data())) { UiLog("image %d in %s: read (%d x %d) but no texture could be made: its outline shows", index + 1, dir, t.w, t.h); *w = t.w; *h = t.h; return true; }
    UiLog("image %d in %s: %d x %d", index + 1, dir, t.w, t.h);
    *w = t.w; *h = t.h; *tex = static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(t.set));
    return true;
}
void FreeTextures() {
    if (!g.dev) return;
    for (int i = 0; i < g_ntex; i++) FreeTexture(g_tex[i], false);   // (the descriptor pool goes with ImGui's backend)
    g_ntex = 0;
    if (g.samp) { d.vkDestroySampler(g.dev, g.samp, nullptr); g.samp = VK_NULL_HANDLE; }
}

// ---- layer entry points ----
VKAPI_ATTR VkResult VKAPI_CALL L_CreateInstance(const VkInstanceCreateInfo* ci, const VkAllocationCallbacks* a, VkInstance* out) {
    PFN_vkGetInstanceProcAddr gipa = g_belowGipa;   // (Windows: the loader itself, below us)
    if (!gipa) {   // a layer: the next one, from the loader's chain
        auto* li = reinterpret_cast<VkLayerInstanceCreateInfo*>(const_cast<void*>(ci->pNext));
        while (li && !(li->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO && li->function == VK_LAYER_LINK_INFO))
            li = reinterpret_cast<VkLayerInstanceCreateInfo*>(const_cast<void*>(li->pNext));
        if (!li) return VK_ERROR_INITIALIZATION_FAILED;
        gipa = li->u.pLayerInfo->pfnNextGetInstanceProcAddr;
        li->u.pLayerInfo = li->u.pLayerInfo->pNext;
    }
    auto create = reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance"));
    VkResult r = create(ci, a, out);
    if (r != VK_SUCCESS) return r;
    g.inst = *out; g.gipa = gipa;
    g.api = ci->pApplicationInfo ? ci->pApplicationInfo->apiVersion : VK_API_VERSION_1_0;
    d.vkDestroyInstance = reinterpret_cast<PFN_vkDestroyInstance>(gipa(*out, "vkDestroyInstance"));
    d.vkGetPhysicalDeviceMemoryProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(gipa(*out, "vkGetPhysicalDeviceMemoryProperties"));
    d.vkGetPhysicalDeviceQueueFamilyProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(gipa(*out, "vkGetPhysicalDeviceQueueFamilyProperties"));
    UiLog("layer active (instance, api %u.%u)", VK_API_VERSION_MAJOR(g.api), VK_API_VERSION_MINOR(g.api));
    return r;
}
VKAPI_ATTR void VKAPI_CALL L_DestroyInstance(VkInstance i, const VkAllocationCallbacks* a) {
    PFN_vkDestroyInstance f = d.vkDestroyInstance;
    if (i == g.inst) g.inst = VK_NULL_HANDLE;
    if (f) f(i, a);
}
VKAPI_ATTR VkResult VKAPI_CALL L_CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo* ci, const VkAllocationCallbacks* a, VkDevice* out) {
    PFN_vkGetInstanceProcAddr gipa = g_belowGipa;   // (Windows: the loader itself, below us)
    PFN_vkGetDeviceProcAddr gdpa = g_belowGdpa;
    if (!gipa) {   // a layer: the next one, from the loader's chain
        auto* li = reinterpret_cast<VkLayerDeviceCreateInfo*>(const_cast<void*>(ci->pNext));
        while (li && !(li->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && li->function == VK_LAYER_LINK_INFO))
            li = reinterpret_cast<VkLayerDeviceCreateInfo*>(const_cast<void*>(li->pNext));
        if (!li) return VK_ERROR_INITIALIZATION_FAILED;
        gipa = li->u.pLayerInfo->pfnNextGetInstanceProcAddr;
        gdpa = li->u.pLayerInfo->pfnNextGetDeviceProcAddr;
        li->u.pLayerInfo = li->u.pLayerInfo->pNext;
    }
    auto create = reinterpret_cast<PFN_vkCreateDevice>(gipa(g.inst, "vkCreateDevice"));
    VkResult r = create(pd, ci, a, out);
    if (r != VK_SUCCESS) return r;
    if (g.dev) { UiLog("second device ignored"); return r; }
    g.phys = pd; g.dev = *out; g.gdpa = gdpa;
#define LD(n) d.n = reinterpret_cast<PFN_##n>(gdpa(*out, #n))
    LD(vkDestroyDevice); LD(vkGetDeviceQueue); LD(vkGetDeviceQueue2); LD(vkCreateSwapchainKHR); LD(vkDestroySwapchainKHR);
    LD(vkGetSwapchainImagesKHR); LD(vkQueuePresentKHR); LD(vkCreateImageView); LD(vkDestroyImageView);
    LD(vkCreateFramebuffer); LD(vkDestroyFramebuffer); LD(vkCreateRenderPass); LD(vkDestroyRenderPass);
    LD(vkCreateCommandPool); LD(vkAllocateCommandBuffers); LD(vkBeginCommandBuffer); LD(vkEndCommandBuffer);
    LD(vkResetCommandBuffer); LD(vkCmdBeginRenderPass); LD(vkCmdEndRenderPass); LD(vkQueueSubmit);
    LD(vkCreateFence); LD(vkDestroyFence); LD(vkWaitForFences); LD(vkResetFences); LD(vkCreateSemaphore);
    LD(vkDestroySemaphore); LD(vkCreateDescriptorPool); LD(vkDeviceWaitIdle); LD(vkQueueWaitIdle);
    LD(vkCreateImage); LD(vkDestroyImage); LD(vkGetImageMemoryRequirements); LD(vkAllocateMemory); LD(vkFreeMemory);
    LD(vkBindImageMemory); LD(vkCreateBuffer); LD(vkDestroyBuffer); LD(vkGetBufferMemoryRequirements); LD(vkBindBufferMemory);
    LD(vkMapMemory); LD(vkUnmapMemory); LD(vkCmdPipelineBarrier); LD(vkCmdCopyBufferToImage); LD(vkCreateSampler); LD(vkDestroySampler);
#undef LD
    if (d.vkGetPhysicalDeviceMemoryProperties) d.vkGetPhysicalDeviceMemoryProperties(pd, &g.mem);
    g.nfam = 16;
    d.vkGetPhysicalDeviceQueueFamilyProperties(pd, &g.nfam, g.fams);
    UiLog("device %p, %u queue families", reinterpret_cast<void*>(*out), g.nfam);
    return r;
}
VKAPI_ATTR void VKAPI_CALL L_DestroyDevice(VkDevice dv, const VkAllocationCallbacks* a) {
    if (dv == g.dev) {
        d.vkDeviceWaitIdle(dv);
        FreeTextures();
        if (g.imgui) { Lock k; ImGui_ImplVulkan_Shutdown(); OsImguiShutdown(); ImGui::DestroyContext(); g.imgui = false; }
        FreeSwapchainRes();
        g.dev = VK_NULL_HANDLE; g.nq = 0; g.rp = VK_NULL_HANDLE; g.pool = VK_NULL_HANDLE;
    }
    d.vkDestroyDevice(dv, a);
}
void NoteQueue(VkQueue q, uint32_t fam) {
    for (int i = 0; i < g.nq; i++) if (g.queues[i] == q) return;
    if (g.nq < 32) { g.queues[g.nq] = q; g.qfam[g.nq++] = fam; }
}
VKAPI_ATTR void VKAPI_CALL L_GetDeviceQueue(VkDevice dv, uint32_t fam, uint32_t i, VkQueue* q) {
    d.vkGetDeviceQueue(dv, fam, i, q);
    if (dv == g.dev && *q) NoteQueue(*q, fam);
}
VKAPI_ATTR void VKAPI_CALL L_GetDeviceQueue2(VkDevice dv, const VkDeviceQueueInfo2* qi, VkQueue* q) {
    d.vkGetDeviceQueue2(dv, qi, q);
    if (dv == g.dev && *q) NoteQueue(*q, qi->queueFamilyIndex);
}
VKAPI_ATTR VkResult VKAPI_CALL L_CreateSwapchainKHR(VkDevice dv, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks* a, VkSwapchainKHR* out) {
    VkSwapchainCreateInfoKHR c = *ci;
    c.imageUsage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;  // we draw into the images
    VkResult r = d.vkCreateSwapchainKHR(dv, &c, a, out);
    if (r != VK_SUCCESS || dv != g.dev) return r;
    FreeSwapchainRes();
    if (g.rp && g.fmt != ci->imageFormat) { d.vkDestroyRenderPass(dv, g.rp, nullptr); g.rp = VK_NULL_HANDLE; }
    g.sc = *out; g.fmt = ci->imageFormat; g.ext = ci->imageExtent; g.minCount = ci->minImageCount;
    g_layerLive = true;
    OsSwapchain(ci);
    if (g.imgui) { Lock k; ImGui_ImplVulkan_SetMinImageCount(g.minCount < 2 ? 2 : g.minCount); }
    UiLog("swapchain %ux%u format %d, %u min images", g.ext.width, g.ext.height, g.fmt, g.minCount);
    return r;
}
VKAPI_ATTR void VKAPI_CALL L_DestroySwapchainKHR(VkDevice dv, VkSwapchainKHR sc, const VkAllocationCallbacks* a) {
    if (dv == g.dev && sc == g.sc) { FreeSwapchainRes(); g.sc = VK_NULL_HANDLE; }
    d.vkDestroySwapchainKHR(dv, sc, a);
}
VKAPI_ATTR VkResult VKAPI_CALL L_QueuePresentKHR(VkQueue q, const VkPresentInfoKHR* pi) {
    if (g_noDraw || !g.dev || !g.sc || (!g_open && !hsui::OverlayWanted() && !hsui::NoticeWanted())) return d.vkQueuePresentKHR(q, pi);
    for (uint32_t i = 0; i < pi->swapchainCount; i++) {
        if (pi->pSwapchains[i] != g.sc) continue;
        VkSemaphore s = DrawMenu(q, pi->pImageIndices[i], pi);
        if (!s) break;
        VkPresentInfoKHR p = *pi;
        p.waitSemaphoreCount = 1; p.pWaitSemaphores = &s;
        return d.vkQueuePresentKHR(q, &p);
    }
    return d.vkQueuePresentKHR(q, pi);
}

PFN_vkVoidFunction DeviceFn(const char* n) {
#define F(x, y) if (!strcmp(n, #x)) return reinterpret_cast<PFN_vkVoidFunction>(y)
    F(vkDestroyDevice, L_DestroyDevice); F(vkGetDeviceQueue, L_GetDeviceQueue); F(vkGetDeviceQueue2, L_GetDeviceQueue2);
    F(vkCreateSwapchainKHR, L_CreateSwapchainKHR); F(vkDestroySwapchainKHR, L_DestroySwapchainKHR); F(vkQueuePresentKHR, L_QueuePresentKHR);
    return nullptr;
}

#ifdef _WIN32
// ---- Windows: the entry points above the Vulkan loader (ui_win.cpp OsVulkan hands these out for vulkan-1.dll's own) ----
// A name the loader answers gets HSML's function where the layer had one (the same L_ functions), else the loader's.
// One the loader does not answer (an extension not enabled, an instance name asked without an instance) stays 0, as without
// HSML. Called by any thread at any time: they read only what OsVulkan set before the port ran
PFN_vkVoidFunction VKAPI_CALL InGetDeviceProcAddr(VkDevice dv, const char* n) {
    PFN_vkVoidFunction f = g_belowGdpa(dv, n);
    if (!f || !n) return f;
    if (!strcmp(n, "vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(InGetDeviceProcAddr);
    if (!dv || dv != g.dev) return f;   // (only the device the menu draws on: another one, on another GPU too, keeps the loader's)
    if (PFN_vkVoidFunction w = DeviceFn(n)) return w;
    return f;
}
PFN_vkVoidFunction VKAPI_CALL InGetInstanceProcAddr(VkInstance i, const char* n) {
    PFN_vkVoidFunction f = g_belowGipa(i, n);
    if (!f || !n) return f;
    F(vkGetInstanceProcAddr, InGetInstanceProcAddr); F(vkGetDeviceProcAddr, InGetDeviceProcAddr);   // (F: DeviceFn's)
    F(vkCreateInstance, L_CreateInstance); F(vkDestroyInstance, L_DestroyInstance); F(vkCreateDevice, L_CreateDevice);
    if (PFN_vkVoidFunction w = OsInstanceFn(n)) return w;   // (vkCreateWin32SurfaceKHR)
    if (PFN_vkVoidFunction w = DeviceFn(n)) return w;
    return f;
}

// A port that imports vulkan-1.dll's functions (ReKarina 2.0.10: 160 of them, bound before HSML starts) calls them
// through its import table, not through vkGetInstanceProcAddr: ui_win.cpp OsVulkan points the entries the menu needs
// at these. The device ones take the menu's path only for its device (and its queues), else the import's own function
struct ImportOrig {
    PFN_vkDestroyDevice destroyDevice; PFN_vkGetDeviceQueue getQueue; PFN_vkGetDeviceQueue2 getQueue2;
    PFN_vkCreateSwapchainKHR createSc; PFN_vkDestroySwapchainKHR destroySc; PFN_vkQueuePresentKHR present;
} g_imp;
bool OurQueue(VkQueue q) { for (int i = 0; i < g.nq; i++) if (g.queues[i] == q) return true; return false; }
VKAPI_ATTR void VKAPI_CALL I_DestroyDevice(VkDevice dv, const VkAllocationCallbacks* a) {
    if (g.dev && dv == g.dev) L_DestroyDevice(dv, a); else g_imp.destroyDevice(dv, a);
}
VKAPI_ATTR void VKAPI_CALL I_GetDeviceQueue(VkDevice dv, uint32_t fam, uint32_t i, VkQueue* q) {
    if (g.dev && dv == g.dev) L_GetDeviceQueue(dv, fam, i, q); else g_imp.getQueue(dv, fam, i, q);
}
VKAPI_ATTR void VKAPI_CALL I_GetDeviceQueue2(VkDevice dv, const VkDeviceQueueInfo2* qi, VkQueue* q) {
    if (g.dev && dv == g.dev) L_GetDeviceQueue2(dv, qi, q); else g_imp.getQueue2(dv, qi, q);
}
VKAPI_ATTR VkResult VKAPI_CALL I_CreateSwapchainKHR(VkDevice dv, const VkSwapchainCreateInfoKHR* ci, const VkAllocationCallbacks* a, VkSwapchainKHR* out) {
    return g.dev && dv == g.dev ? L_CreateSwapchainKHR(dv, ci, a, out) : g_imp.createSc(dv, ci, a, out);
}
VKAPI_ATTR void VKAPI_CALL I_DestroySwapchainKHR(VkDevice dv, VkSwapchainKHR sc, const VkAllocationCallbacks* a) {
    if (g.dev && dv == g.dev) L_DestroySwapchainKHR(dv, sc, a); else g_imp.destroySc(dv, sc, a);
}
VKAPI_ATTR VkResult VKAPI_CALL I_QueuePresentKHR(VkQueue q, const VkPresentInfoKHR* pi) {
    return g.dev && OurQueue(q) ? L_QueuePresentKHR(q, pi) : g_imp.present(q, pi);
}
PFN_vkVoidFunction ImportFn(const char* n, PFN_vkVoidFunction was) {
#define I(x, y) if (!strcmp(n, #x)) return reinterpret_cast<PFN_vkVoidFunction>(y)
#define K(x, y, slot) if (!strcmp(n, #x)) { g_imp.slot = reinterpret_cast<PFN_##x>(was); return reinterpret_cast<PFN_vkVoidFunction>(y); }
    I(vkGetInstanceProcAddr, InGetInstanceProcAddr); I(vkGetDeviceProcAddr, InGetDeviceProcAddr);
    I(vkCreateInstance, L_CreateInstance); I(vkDestroyInstance, L_DestroyInstance); I(vkCreateDevice, L_CreateDevice);
    if (PFN_vkVoidFunction w = OsInstanceFn(n)) return w;   // (vkCreateWin32SurfaceKHR)
    K(vkDestroyDevice, I_DestroyDevice, destroyDevice); K(vkGetDeviceQueue, I_GetDeviceQueue, getQueue);
    K(vkGetDeviceQueue2, I_GetDeviceQueue2, getQueue2); K(vkCreateSwapchainKHR, I_CreateSwapchainKHR, createSc);
    K(vkDestroySwapchainKHR, I_DestroySwapchainKHR, destroySc); K(vkQueuePresentKHR, I_QueuePresentKHR, present);
#undef I
#undef K
    return nullptr;
}
#endif

void HostLog(const char* t) { UiLog("%s", t); }
// <game>\hsml\onoff.txt: read and carried out by the core at the next start (loader/core.cpp ApplyOnOff)
void HostOnOff(const char* text) {
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s" UI_SEP "hsml" UI_SEP "onoff.txt", g_api->gameDir);
    if (!text[0]) { DeleteFileA(path); UiLog("on / off: nothing to change at the next start"); return; }
    if (FILE* f = fopen(path, "wb")) { fputs(text, f); fclose(f); UiLog("on / off at the next start: %s", path); }
    else UiLog("on / off: could not write %s", path);
}
void HostCapture() { InterlockedExchange(&g_keyCap, 1); }
int HostCapturing() { return g_keyCap; }
// the Log page's lines: the core's ring (core_ui.h), its HsmlLogLine handed on as the menu's LogLine (the same fields)
struct LogAdapt { void (*line)(void*, const hsui::LogLine*); void* user; };
void LogAdaptLine(void* u, const HsmlLogLine* l) {
    const LogAdapt& a = *static_cast<const LogAdapt*>(u);
    hsui::LogLine m = {l->seq, l->level, l->ms, l->mod, l->text};
    a.line(a.user, &m);
}
uint64_t HostLogRead(uint64_t after, void (*line)(void*, const hsui::LogLine*), void* user) {
    if (!g_core || !g_core->LogRead) return 0;
    if (!line) return g_core->LogRead(after, nullptr, nullptr);
    LogAdapt a = {line, user};
    return g_core->LogRead(after, LogAdaptLine, &a);
}

}  // namespace hsmlui

using namespace hsmlui;

extern "C" void HsmlImAssert(const char* expr, const char* file, int line) {
    static const char* seenF[32]; static int seenL[32], seen;
    for (int i = 0; i < seen; i++) if (seenF[i] == file && seenL[i] == line) return;
    if (seen < 32) { seenF[seen] = file; seenL[seen] = line; seen++; }
    UiLog("imgui assert (not fatal): %s at %s:%d", expr, file, line);
}

extern "C" __declspec(dllexport) PFN_vkVoidFunction VKAPI_CALL HsmlUiGetDeviceProcAddr(VkDevice dv, const char* n) {
    if (!strcmp(n, "vkGetDeviceProcAddr")) return reinterpret_cast<PFN_vkVoidFunction>(HsmlUiGetDeviceProcAddr);
    if (PFN_vkVoidFunction f = DeviceFn(n)) return f;
    return g.gdpa ? g.gdpa(dv, n) : nullptr;
}
extern "C" __declspec(dllexport) PFN_vkVoidFunction VKAPI_CALL HsmlUiGetInstanceProcAddr(VkInstance i, const char* n) {
    F(vkGetInstanceProcAddr, HsmlUiGetInstanceProcAddr); F(vkGetDeviceProcAddr, HsmlUiGetDeviceProcAddr);
    F(vkCreateInstance, L_CreateInstance); F(vkDestroyInstance, L_DestroyInstance); F(vkCreateDevice, L_CreateDevice);
    if (PFN_vkVoidFunction f = OsInstanceFn(n)) return f;   // (Windows: vkCreateWin32SurfaceKHR)
    if (PFN_vkVoidFunction f = DeviceFn(n)) return f;
#undef F
    return g.gipa ? g.gipa(i, n) : nullptr;
}
extern "C" __declspec(dllexport) VkResult VKAPI_CALL HsmlUiNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* v) {
    // (Windows: HSML is above the loader already. A layer manifest some other way still named, from an older HSML: the
    // loader leaves the layer out, so the menu is not drawn twice)
    if (g_belowGipa) return VK_ERROR_INITIALIZATION_FAILED;
    if (v->loaderLayerInterfaceVersion > 2) v->loaderLayerInterfaceVersion = 2;
    v->pfnGetInstanceProcAddr = HsmlUiGetInstanceProcAddr;
    v->pfnGetDeviceProcAddr = HsmlUiGetDeviceProcAddr;
    v->pfnGetPhysicalDeviceProcAddr = nullptr;
    return VK_SUCCESS;
}

// ---- for the core (loader/core.cpp) ----
// 1 = the menu is set up (the layer is announced, the pads are hooked); 0 = off, the core then offers mods no menu
extern "C" __declspec(dllexport) int HsmlUiStart(const HsmlApi* api) {
    if (!api || api->size <= offsetof(HsmlApi, release)) return 0;
    g_api = api;
    InitializeCriticalSection(&g_cs);
    InitializeCriticalSection(&g_padCs);
    char dir[MAX_PATH], off[MAX_PATH];
    snprintf(dir, sizeof dir, "%s" UI_SEP "hsml", api->gameDir);
    snprintf(off, sizeof off, "%s" UI_SEP "no-ui.txt", dir);   // safety switch: keeps the layer out
    if (GetFileAttributesA(off) != INVALID_FILE_ATTRIBUTES) { UiLog("off (%s)", off); return 0; }
    hsui::Host host{};
    host.pc = true; host.Log = HostLog; host.Save = SaveSettings; host.KeyName = OsKeyName; host.CaptureKey = HostCapture; host.Capturing = HostCapturing; host.Image = HostImage; host.ImageCount = HostImageCount; host.OnOff = HostOnOff; host.OpenUrl = OsOpenUrl;
    host.LogRead = g_core ? HostLogRead : nullptr;   // (HsmlUiCore came first; an older core has no ring: the Log page says so)
    host.CopyText = OsCopyText; host.ShowLogFile = OsShowLogFile; host.OpenFolder = OsOpenFolder;
    {   // Sharp text: Windows' own Segoe UI (Linux: a system sans font)
        OsFont();
        host.sharpText = g_fontPath[0] != 0;
    }
    hsui::Init(host, api->release ? api->release : "?", api->port ? api->port : "?");
    snprintf(g_settingsPath, sizeof g_settingsPath, "%s" UI_SEP "hsml.txt", dir);
    char text[4096];
    if (ReadText(g_settingsPath, text, sizeof text)) hsui::SettingsParse(text);

    char where[2 * MAX_PATH];
#ifdef _WIN32
    if (!OsVulkan(dir, where, sizeof where)) return 0;   // (it logs why)
#else
    char dll[MAX_PATH], json[MAX_PATH];
    OsSelfPath(dll, MAX_PATH);
    snprintf(json, sizeof json, "%s" UI_SEP "hsml_menu_layer.json", dir);
    char esc[2 * MAX_PATH];
    OsJsonPath(dll, esc, sizeof esc);
    if (FILE* f = fopen(json, "wb")) {
        fprintf(f, "{\n  \"file_format_version\": \"1.2.0\",\n  \"layer\": {\n    \"name\": \"" LAYER_NAME "\",\n"
                   "    \"type\": \"GLOBAL\",\n    \"library_path\": \"%s\",\n    \"api_version\": \"1.3.0\",\n"
                   "    \"implementation_version\": \"1\",\n    \"description\": \"HSML mod menu\",\n"
                   "    \"functions\": {\n      \"vkNegotiateLoaderLayerInterfaceVersion\": \"HsmlUiNegotiateLoaderLayerInterfaceVersion\",\n"
                   "      \"vkGetInstanceProcAddr\": \"HsmlUiGetInstanceProcAddr\",\n      \"vkGetDeviceProcAddr\": \"HsmlUiGetDeviceProcAddr\"\n    }\n  }\n}\n", esc);
        fclose(f);
    } else { UiLog("could not write %s: no menu", json); return 0; }
    OsLayerEnv(dir, LAYER_NAME);   // (appended: a mod's own layer stays)
    snprintf(where, sizeof where, "layer manifest %s", json);
#endif

    void* det[5] = {reinterpret_cast<void*>(D_npad<0>), reinterpret_cast<void*>(D_npad<1>), reinterpret_cast<void*>(D_npad<2>),
                    reinterpret_cast<void*>(D_npad<3>), reinterpret_cast<void*>(D_npad<4>)};
    int nm = 0;
    for (int i = 0; i < 5; i++) {
        bool moved = false;
        bool onThunk;
        u64 g = HsmlBehindThunk(api->HostOf, F_NPAD_THUNK[i], F_NPAD[i], &moved, &onThunk);
        if (!g) { UiLog("pad read %d: not found in this build (not through its thunk f_%llx, and f_%llx not taken as a guess)", i, (unsigned long long)F_NPAD_THUNK[i], (unsigned long long)F_NPAD[i]); continue; }
        if (onThunk) UiLog("pad read %d: on its thunk f_%llx (it looks its target up when it runs)", i, (unsigned long long)g);
        else if (moved) UiLog("pad read %d: f_%llx in this build (through its thunk f_%llx; f_%llx in the builds HSML was made on)", i, (unsigned long long)g, (unsigned long long)F_NPAD_THUNK[i], (unsigned long long)F_NPAD[i]);
        if ((o_npad[i] = reinterpret_cast<GuestFn>(api->Hook("hsml-ui", g, det[i])))) nm++;
    }
    // a failed hook leaves a null o_npad: that forwarder is then simply not ours (its detour was never installed)
    // the ports' mouse camera (a host function: HostSym / HookHost, API v1 fields)
    u64 mc = api->HostSym ? api->HostSym("hos_mouse_camera") : 0;
    // Longshot nightlies (seen in 1179): the mouse camera is Rust, game_core::camera::mouse::update(cam), the same call in
    // the same place. Its name carries the crate's hash: a nightly with another hash finds nothing (logged as before)
    if (!mc && api->HostSym) mc = api->HostSym("_RNvNtNtCs9ufMulZCz3R_9game_core6camera5mouse6update");
    g_take = api->HostSym ? reinterpret_cast<MouseTakeFn>(api->HostSym("hos_mouse_take")) : nullptr;
    if (mc && g_take && api->HookHost) o_mcam = reinterpret_cast<MouseCamFn>(api->HookHost("hsml-ui", mc, reinterpret_cast<void*>(D_mcam)));
    UiLog("mouse over the menu: %s", o_mcam ? "its moves turn no camera (the port's mouse camera is hooked)" : "the port's mouse camera was not found: moving it over the menu may still turn the camera");
    OsStart(api);   // (Linux: the keyboard and mouse, from the port's event calls)
    char kn[64]; OsKeyName(hsui::g_set.openKey, kn, sizeof kn);
    char pg[96]; hsui::OpenGestureText(pg, sizeof pg);
    UiLog("menu ready: %s, %d of 5 pad reads hooked%s; open key %s, pad %s, size %d %%", where, nm,
          nm < 5 ? " (pads may not work the menu, the game may still see buttons while it is open)" : "", hsui::g_set.openKey ? kn : "none", pg, hsui::g_set.menuSize);
    return 1;
}
// The core's side (loader/core_ui.h), before HsmlUiStart
extern "C" __declspec(dllexport) void HsmlUiCore(const HsmlCoreUi* core) { g_core = core && core->size >= sizeof(HsmlCoreUi) ? core : nullptr; }
// A mod as the core finds it (loader/core_ui.h): HsmlUiModStatus from HSML 2.1 on, with the reason a mod did not load;
// HsmlUiMod for the cores before it
extern "C" __declspec(dllexport) void HsmlUiModStatus(const char* folder, const char* dir, int state, const char* reason) {
    char path[MAX_PATH], text[4096];
    snprintf(path, sizeof path, "%s" UI_SEP "mod.txt", dir);
    hsui::ModSeen(folder, dir, ReadText(path, text, sizeof text) ? text : nullptr, state, reason);
}
extern "C" __declspec(dllexport) void HsmlUiMod(const char* folder, const char* dir, int state) { HsmlUiModStatus(folder, dir, state, nullptr); }
extern "C" __declspec(dllexport) int HsmlUiRegister(const char* folder, const char* mod, const HsmlMenuPage* page) {
    return hsui::Register(folder, mod, page);
}
// A mod's own shortcut: the menu at its page; closed when it already shows that page. The shortcut may be the same
// buttons as the menu's own gesture (R3 twice, L3 + R3), which has then just opened or closed the menu itself: right
// after that the call only picks the page, and never opens again what the gesture closed
extern "C" __declspec(dllexport) void HsmlUiOpenPage(const char* mod) {
    DWORD own = g_ownToggle;
    bool justOwn = own && GetTickCount() - own < 500;
    if (!g_open) { if (!justOwn) { hsui::OpenPage(mod); SetOpen(true, false); } return; }
    if (!justOwn && hsui::ShowsPage(mod)) { SetOpen(false, false); return; }
    hsui::OpenPage(mod);
}
extern "C" __declspec(dllexport) int HsmlUiIsOpen(void) { return g_open != 0; }
// (not while the keyboard or mouse plays: the pad states are the game's then, and a mod's own buttons with them)
extern "C" __declspec(dllexport) int HsmlUiTakesPad(void) { return g_open != 0 && !hsui::g_set.passInput && !KbmPlays() && !hsui::Folded(); }
