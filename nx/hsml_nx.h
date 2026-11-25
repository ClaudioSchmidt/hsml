// HSML on Switch: the contract between mod modules that carry the Mod Menu (C; design: DESIGN.md).
// There is no loader on Switch: every mod is its own module (exlaunch, one subsdk each) and carries the whole menu
// (modmenu_nx.inc). Each module exports one data symbol, hsml_nx_mod_v1, a pointer to its HsmlNxMod. All modules are
// mapped and relocated before the first exl_main runs, so every module can read every other one's struct at start:
//   - the module with the highest menuVersion hosts the menu (it hooks the screen and draws); the lowest module
//     address wins a tie. Every module works this out by itself from the constant fields, so the order of the
//     exl_mains does not matter
//   - the others are clients: the host reads their `page` at the menu's first opening and shows it in its list; their
//     own open / close calls go to the host's HsmlNxHost
// A module finds itself by the address of its own struct, never by exlaunch's GetSelfStart (it names the first
// exlaunch module in every module). The symbol is never referenced by name inside a module (the name binds to the
// first module that exports it).
#pragma once
#include <stdint.h>
#include "../hsml.h"

// the menu a module carries: raised whenever modmenu_nx.inc or ui/menu.cpp changes what the host does
#ifndef HSML_NX_MENU_VERSION
#define HSML_NX_MENU_VERSION 3   // 2: 2026-11-24 (HSML Settings, links, open trigger); 3: 2.0.2 (GitHub link in About)
#endif

typedef struct HsmlNxHost {   // what the hosting module offers the others; fields are only ever added at the end
    uint32_t size;
    void (*OpenPage)(const char* mod);   // a mod's own shortcut: the menu at its page (mod = its HsmlNxMod name), or closed when it shows it
    int (*IsOpen)(void);
    int (*TakesPad)(void);               // 1 = the menu has the pads: the game and the mods get no buttons
    // a dot at the screen's centre while the menu is closed (a crosshair): call it every frame the mod's view runs,
    // wanted or not (the dot goes when the calls stop). px = its diameter on a 1080-row screen, rgba = 4 floats 0..1
    void (*Dot)(int wanted, float px, const float* rgba);
} HsmlNxHost;

typedef struct HsmlNxMod {
    uint32_t size, menuVersion;          // constant data: readable before any exl_main ran
    const char *name, *version, *author, *about;
    const HsmlMenuPage* page;            // set in the module's own exl_main (HsmlMenuRegister); may stay null
    const HsmlNxHost* host;              // set by the module that hosts, in its exl_main, once its screen hooks are in
    // added 2026-11-24 (a module built before has a smaller size: read only when size covers it): more of the info's
    // rows as mod.txt lines (url and license, each "key = value" and a line break); may be null or empty
    const char* meta;
} HsmlNxMod;
#define HSML_NX_MOD_MIN_SIZE ((uint32_t)(sizeof(void*) * 6 + 8))   // the struct as first built (up to host)

#define HSML_NX_SYMBOL "hsml_nx_mod_v1"
