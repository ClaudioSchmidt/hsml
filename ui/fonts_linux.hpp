// Linux: a sans font for the menu's Sharp text (ui_linux.cpp) and the preview's (preview.cpp), where Windows takes
// Segoe UI. Nothing is shipped: the first of these the system has, by the paths the common distributions use
// (Debian / Ubuntu, Arch, Fedora, openSUSE). Header only.
#pragma once
#include <sys/stat.h>

inline const char* FindSansFont(const char** name) {
    static const char* const FONTS[][2] = {
        {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "DejaVu Sans"}, {"/usr/share/fonts/TTF/DejaVuSans.ttf", "DejaVu Sans"},
        {"/usr/share/fonts/dejavu/DejaVuSans.ttf", "DejaVu Sans"}, {"/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf", "DejaVu Sans"},
        {"/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "Noto Sans"}, {"/usr/share/fonts/noto/NotoSans-Regular.ttf", "Noto Sans"},
        {"/usr/share/fonts/google-noto/NotoSans-Regular.ttf", "Noto Sans"},
        {"/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf", "Liberation Sans"},
        {"/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf", "Liberation Sans"},
        {"/usr/share/fonts/TTF/LiberationSans-Regular.ttf", "Liberation Sans"},
    };
    for (auto& f : FONTS) {
        struct stat st;
        if (!stat(f[0], &st) && S_ISREG(st.st_mode)) { if (name) *name = f[1]; return f[0]; }
    }
    return nullptr;
}
