// The shared menu's PC host (hsml-ui.dll on Windows, libhsml-ui.so on Linux), in three files since HSML 2.1:
//   ui_vk.cpp     what is the same on both systems: the Vulkan layer (instance, device, swapchain, present, textures),
//                 the pads, the mouse camera, the settings file, the exports for the core and the Vulkan loader
//   ui_win.cpp    Windows: the game window's WndProc (keys, mouse, the open key), the Win32 surface, key names, the
//                 clipboard, Explorer and the browser, Segoe UI, the layer's entry in the process (2.1.1: no layer
//                 environment on Windows)
//   ui_linux.cpp  Linux: the port's own SDL event calls (hos_sdl_wait_event / hos_sdl_poll_event) in place of the
//                 WndProc, its key table, SDL's clipboard, xdg-open, a system font, the layer's environment
// This header is what they share (not part of any API). ui_vk.cpp's code is ui.cpp's as it was (2.1 Phase 7b): on
// Linux the few Windows names it uses have Linux bodies here, so it compiles there as it is.
#pragma once
#ifdef _WIN32
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <shellapi.h>
#define UI_SEP "\\"
#else
#include <pthread.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <cstddef>
#include <cstdint>
#define UI_SEP "/"
#define MAX_PATH 4096
typedef int LONG; typedef unsigned int DWORD; typedef void* HWND; typedef void* WNDPROC;
#define INVALID_FILE_ATTRIBUTES 0xffffffffu
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#ifndef __declspec
#define __declspec(x) __attribute__((visibility("default")))   // (the exports: the core's dlsym and the Vulkan loader's)
#endif
struct CRITICAL_SECTION { pthread_mutex_t m; };   // (recursive, as Windows')
inline void InitializeCriticalSection(CRITICAL_SECTION* c) {
    pthread_mutexattr_t a; pthread_mutexattr_init(&a); pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&c->m, &a); pthread_mutexattr_destroy(&a);
}
inline void EnterCriticalSection(CRITICAL_SECTION* c) { pthread_mutex_lock(&c->m); }
inline void LeaveCriticalSection(CRITICAL_SECTION* c) { pthread_mutex_unlock(&c->m); }
inline LONG InterlockedExchange(volatile LONG* p, LONG v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
inline unsigned long long GetTickCount64() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return static_cast<unsigned long long>(t.tv_sec) * 1000 + static_cast<unsigned long long>(t.tv_nsec / 1000000); }
inline DWORD GetTickCount() { return static_cast<DWORD>(GetTickCount64()); }
inline DWORD GetFileAttributesA(const char* p) { struct stat st; return stat(p, &st) ? INVALID_FILE_ATTRIBUTES : S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : 0; }
inline bool DeleteFileA(const char* p) { return unlink(p) == 0; }
#endif
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include "imgui.h"
#include "imgui_impl_vulkan.h"
#include "menu.hpp"
#include "../loader/core_ui.h"

namespace hsmlui {

typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32;

// ---- ui_vk.cpp: state and helpers the OS files use ----
extern const HsmlApi* g_api;
extern volatile LONG g_open;          // menu shown
extern volatile LONG g_keyCap;        // the HSML page records the open key
extern volatile bool g_overMenu;      // the mouse is over the menu window (ImGui's WantCaptureMouse, last frame)
extern volatile DWORD g_moveUntil, g_btnUntil;
extern volatile bool g_wantText;      // the menu is typing: a text field is open (ImGui's WantTextInput, last frame)
constexpr DWORD MOUSE_HOLD_MS = 150;
extern char g_fontPath[MAX_PATH];     // "" = no font for Sharp text here: no Text row in the menu
extern const char* g_fontName;        // its name in the log ("Segoe UI")
// A host that can't work the menu in this run (Linux: the port's event calls not found or not as expected): the menu
// does not open, one log line says why. Null: none (always on Windows)
extern const char* g_blocked;
struct Lock { Lock(); ~Lock(); };     // ImGui is used from the render thread (present) and the window / main thread
void UiLog(const char* fmt, ...);
void SetOpen(bool on, bool own = true);
void SaveSettings();

// the Vulkan layer's state (one instance, one device: the port's)
struct LayerState {
    VkInstance inst; PFN_vkGetInstanceProcAddr gipa; uint32_t api;
    VkPhysicalDevice phys; VkDevice dev; PFN_vkGetDeviceProcAddr gdpa;
    VkQueue queues[32]; uint32_t qfam[32]; int nq;
    VkQueueFamilyProperties fams[16]; uint32_t nfam;
    VkSurfaceKHR surf[4]; HWND surfWnd[4]; int nsurf;
    HWND hwnd; WNDPROC oldProc;
    VkSwapchainKHR sc; VkFormat fmt; VkExtent2D ext; uint32_t n, minCount;
    VkImage img[8]; VkImageView view[8]; VkFramebuffer fb[8];
    VkCommandBuffer cmd[9]; VkFence fence[8]; VkSemaphore sem[8];   // cmd[8]: texture uploads
    VkRenderPass rp; VkCommandPool pool; uint32_t poolFam; VkDescriptorPool dpool;
    bool imgui, vkReady; uint32_t imguiFam;
    VkQueue curQ; VkSampler samp; VkPhysicalDeviceMemoryProperties mem;
};
extern LayerState g;
// Windows: the Vulkan loader's own vkGetInstanceProcAddr / vkGetDeviceProcAddr, called by the layer's entry points in
// place of a next layer's (set by OsVulkan before the port runs). 0 on Linux (a real layer)
extern PFN_vkGetInstanceProcAddr g_belowGipa;
extern PFN_vkGetDeviceProcAddr g_belowGdpa;
#ifdef _WIN32
// ui_vk.cpp: what the port gets for vulkan-1.dll's vkGetInstanceProcAddr / vkGetDeviceProcAddr
PFN_vkVoidFunction VKAPI_CALL InGetInstanceProcAddr(VkInstance i, const char* name);
PFN_vkVoidFunction VKAPI_CALL InGetDeviceProcAddr(VkDevice dv, const char* name);
// ... and for its vkCreateInstance / vkCreateDevice exports (2.1.2: Streamline's interposer takes these two with
// GetProcAddress, not through vkGetInstanceProcAddr)
VKAPI_ATTR VkResult VKAPI_CALL L_CreateInstance(const VkInstanceCreateInfo* ci, const VkAllocationCallbacks* a, VkInstance* out);
VKAPI_ATTR VkResult VKAPI_CALL L_CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo* ci, const VkAllocationCallbacks* a, VkDevice* out);
// ... and for the exe's own imports from vulkan-1.dll (ReKarina): the menu's function for the import named n (was: the
// function the import table holds), 0 to leave it
PFN_vkVoidFunction ImportFn(const char* n, PFN_vkVoidFunction was);
#endif

// ---- each OS file (ui_win.cpp / ui_linux.cpp), called by ui_vk.cpp where ui.cpp did that work itself ----
bool OsMouseHeld();                              // a mouse button is down (game thread; MouseClicksMenu)
bool OsKeysHeld();                               // a keyboard key the game reads is down now (game thread; KbmPlays), not the open key
void OsKeyName(int vk, char* out, int cap);      // Host::KeyName
bool OsWindowReady();                            // InitImgui may start (Windows: the window is known; else it logs why not)
void OsImguiInit();                              // after ImGui's context and style (the platform backend)
void OsImguiNewFrame();                          // before each NewFrame (render thread, under Lock)
void OsImguiShutdown();                          // the device goes (under Lock)
void OsSwapchain(const VkSwapchainCreateInfoKHR* ci);   // the port's swapchain was made (Windows: its window is hooked)
PFN_vkVoidFunction OsInstanceFn(const char* name);      // an instance function the OS file hooks (Win32 surface), else 0
void OsFont();                                   // g_fontPath / g_fontName: the font for Sharp text, "" when none
#ifdef _WIN32
// The layer's entry points put in the process above the Vulkan loader (sets g_belowGipa / g_belowGdpa); false: no menu
// (it logged why). where: for the "menu ready" line. dir: <game>\hsml
bool OsVulkan(const char* dir, char* where, int cap);
#else
bool OsSelfPath(char* out, int cap);             // this .so (the layer manifest's library_path)
void OsJsonPath(const char* path, char* out, int cap);  // a path as a JSON string's content
void OsLayerEnv(const char* dir, const char* layer);    // the Vulkan loader pointed at the manifest in dir
#endif
void OsStart(const HsmlApi* api);                // the rest of HsmlUiStart (Linux: the input hooks)
bool OsOpenUrl(const char* url);                 // Host::OpenUrl (an http(s) address, checked)
bool OsCopyText(const char* text);               // Host::CopyText
bool OsShowLogFile();                            // Host::ShowLogFile
bool OsOpenFolder(const char* dir);              // Host::OpenFolder

}  // namespace hsmlui
