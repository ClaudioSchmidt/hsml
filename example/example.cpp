// HSML example mod: the smallest useful one. Detours Link's update (Switch main+0x2c215e0 = Hookshot's f_82c415e0,
// x0 = his actor) and logs his actor address and position every few seconds to <Hookshot>\hsml-example.log.
// It also registers a page in the shared menu (sdk/hsml_menu.hpp): two settings, Save, and what it last read.
// Build: sh build.sh -> out/hsml-example.dll; install as <Hookshot>\mods\HSML Example\hsml\hsml-example.dll
// (with example/mod.txt beside the hsml\ folder: the name and version the menu's list shows).
#include <windows.h>
#include "imgui.h"
#include "hsml_mod.hpp"
#include "hsml_menu.hpp"

namespace {

const u64 F_LINK = HS_MAIN + 0x2c215e0;
GuestFn o_link;   // what to go on with: the original, or another mod's detour on the same function
u64 g_last;
struct Settings { bool log = true; int every = 5; };
Settings g_set, g_saved;          // what works now / what Save last kept (a real mod writes its settings file there)
volatile float g_pos[3];
volatile u64 g_actor;

u64 D_link(Ctx* c, u64 a, u64 b, u64 d) {
    uintptr_t actor = c->x[0];                   // guest registers at entry: the arguments
    const float* pos = P<float>(actor + 0x31c);  // guest memory (P / Rd): his physics position
    if (pos) { g_actor = actor; g_pos[0] = pos[0]; g_pos[1] = pos[1]; g_pos[2] = pos[2]; }
    if (g_set.log && pos && Ticks() - g_last > static_cast<u64>(g_set.every) * TickFreq()) {
        g_last = Ticks();
        HsLog("Link's update: actor %lx, position %.1f %.1f %.1f", actor, pos[0], pos[1], pos[2]);
    }
    return o_link(c, a, b, d);
}

// the page: plain Dear ImGui calls; the menu's window, header and Save button are already there
void Page(void*) {
    ImGui::SeparatorText("Log");
    ImGui::Checkbox("Log Link's position", &g_set.log);
    ImGui::SliderInt("Every (seconds)", &g_set.every, 1, 30);
    ImGui::SeparatorText("Now");
    if (g_actor) ImGui::Text("Link at %.1f  %.1f  %.1f", g_pos[0], g_pos[1], g_pos[2]);
    else ImGui::TextDisabled("Link's update has not run yet");
}
int Dirty(void*) { return g_set.log != g_saved.log || g_set.every != g_saved.every; }
void Save(void*) { g_saved = g_set; HsLog("settings saved: log %d, every %d s", g_set.log, g_set.every); }

}  // namespace

extern "C" __declspec(dllexport) int HsmlInit(const HsmlApi* api, const char* modDir) {
    if (!HsmlModStart(api, "hsml-example", "hsml-example.log")) return 0;
    HsLog("hsml-example from %s", modDir);
    HsLog("menu page: %s", HsmlMenuRegister(api, "hsml-example", Page, Dirty, Save) ? "registered" : "no shared menu here");
    o_link = HookGuest("link", F_LINK, reinterpret_cast<void*>(D_link));
    return o_link ? 1 : 0;   // 0: hsml.log lists the mod as not installed
}
