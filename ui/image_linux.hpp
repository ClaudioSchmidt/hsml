// A mod's images for the menu's info view, Linux hosts (ui_vk.cpp, preview.cpp): what image_win.hpp is on Windows, the
// same calls and the same sizes. <mod folder>/banner.png / .jpg / .jpeg, then banner2, banner3 ... (up to 6), decoded
// with stb_image (vendor/stb_image.h, Sean Barrett, public domain or MIT, a single header: Linux has no decoder every
// system is sure to have) and scaled down to maxSide on its long side (an area average; Windows: GDI+'s bicubic).
// Header only, one copy per binary that includes it.
#pragma once
#include <sys/stat.h>
#include <cstdio>
#include <vector>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_FAILURE_USERMSG
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#include "../vendor/stb_image.h"
#pragma GCC diagnostic pop

namespace img {

constexpr int MAX_IMAGES = 6;   // per mod: banner, banner2 .. banner6

// image `index` (0 = banner.*, 1 = banner2.*, ...); out may be null (is it there?)
inline bool Find(const char* dir, int index, char* out, int cap) {
    for (const char* ext : {"png", "jpg", "jpeg"}) {
        char path[4096], num[8] = "";
        if (index > 0) snprintf(num, sizeof num, "%d", index + 1);
        snprintf(path, sizeof path, "%s/banner%s.%s", dir, num, ext);
        struct stat st;
        if (stat(path, &st) || S_ISDIR(st.st_mode)) continue;
        if (out) snprintf(out, static_cast<size_t>(cap), "%s", path);
        return true;
    }
    return false;
}
// how many there are: banner, banner2, ... without a gap, at most MAX_IMAGES
inline int Count(const char* dir) {
    int n = 0;
    while (n < MAX_IMAGES && Find(dir, n, nullptr, 0)) n++;
    return n;
}

// w / h: the size after scaling (as image_win.hpp works it out). rgba (may be null: only the size is wanted):
// w * h * 4 bytes, R first
inline bool Load(const char* dir, int index, int maxSide, std::vector<unsigned char>* rgba, int* w, int* h) {
    char path[4096];
    if (!Find(dir, index, path, sizeof path)) return false;
    int sw = 0, sh = 0, comp = 0;
    if (!stbi_info(path, &sw, &sh, &comp)) return false;
    if (sw < 1 || sh < 1 || sw > 16384 || sh > 16384) return false;
    int nw = sw, nh = sh;
    if (sw > maxSide || sh > maxSide) {
        if (sw >= sh) { nw = maxSide; nh = sh * maxSide / sw; } else { nh = maxSide; nw = sw * maxSide / sh; }
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
    }
    *w = nw; *h = nh;
    if (!rgba) return true;
    unsigned char* src = stbi_load(path, &sw, &sh, &comp, 4);
    if (!src) return false;
    rgba->assign(static_cast<size_t>(nw) * nh * 4, 0);
    // each target pixel: the average of the source pixels it covers (at least one), alpha-weighted so a transparent
    // pixel's colour does not bleed into its neighbours
    for (int y = 0; y < nh; y++) {
        int y0 = static_cast<int>(static_cast<long long>(y) * sh / nh), y1 = static_cast<int>(static_cast<long long>(y + 1) * sh / nh);
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < nw; x++) {
            int x0 = static_cast<int>(static_cast<long long>(x) * sw / nw), x1 = static_cast<int>(static_cast<long long>(x + 1) * sw / nw);
            if (x1 <= x0) x1 = x0 + 1;
            unsigned long long r = 0, g = 0, b = 0, a = 0, n = 0;
            for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx++) {
                const unsigned char* p = src + (static_cast<size_t>(yy) * sw + xx) * 4;
                r += p[0] * p[3]; g += p[1] * p[3]; b += p[2] * p[3]; a += p[3]; n++;
            }
            unsigned char* d = rgba->data() + (static_cast<size_t>(y) * nw + x) * 4;
            if (a) { d[0] = static_cast<unsigned char>(r / a); d[1] = static_cast<unsigned char>(g / a); d[2] = static_cast<unsigned char>(b / a); }
            d[3] = static_cast<unsigned char>(a / n);
        }
    }
    stbi_image_free(src);
    return true;
}

}  // namespace img
