// A mod's images for the menu's info view, Windows hosts (ui.cpp, preview.cpp): <mod folder>\banner.png / .jpg / .jpeg,
// then banner2, banner3 ... (up to 6), any size and shape, decoded with GDI+ (part of Windows: no decoder to ship) and scaled down to maxSide on its long
// side. Header only; link -lgdiplus.
#pragma once
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdio>
#include <vector>

namespace img {

constexpr int MAX_IMAGES = 6;   // per mod: banner, banner2 .. banner6

// image `index` (0 = banner.*, 1 = banner2.*, ...); out may be null (is it there?)
inline bool Find(const char* dir, int index, wchar_t* out, int cap) {
    for (const char* ext : {"png", "jpg", "jpeg"}) {
        char path[MAX_PATH], num[8] = "";
        if (index > 0) snprintf(num, sizeof num, "%d", index + 1);
        snprintf(path, sizeof path, "%s\\banner%s.%s", dir, num, ext);
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) continue;
        return !out || MultiByteToWideChar(CP_ACP, 0, path, -1, out, cap) > 0;
    }
    return false;
}
// how many there are: banner, banner2, ... without a gap, at most MAX_IMAGES
inline int Count(const char* dir) {
    int n = 0;
    while (n < MAX_IMAGES && Find(dir, n, nullptr, 0)) n++;
    return n;
}

// w / h: the size after scaling. rgba (may be null: only the size is wanted): w * h * 4 bytes, R first
inline bool Load(const char* dir, int index, int maxSide, std::vector<unsigned char>* rgba, int* w, int* h) {
    wchar_t path[MAX_PATH];
    if (!Find(dir, index, path, MAX_PATH)) return false;
    static ULONG_PTR token;
    if (!token) { Gdiplus::GdiplusStartupInput in; if (Gdiplus::GdiplusStartup(&token, &in, nullptr) != Gdiplus::Ok) { token = 0; return false; } }
    Gdiplus::Bitmap src(path);
    if (src.GetLastStatus() != Gdiplus::Ok) return false;
    int sw = static_cast<int>(src.GetWidth()), sh = static_cast<int>(src.GetHeight());
    if (sw < 1 || sh < 1 || sw > 16384 || sh > 16384) return false;
    int nw = sw, nh = sh;
    if (sw > maxSide || sh > maxSide) {
        if (sw >= sh) { nw = maxSide; nh = sh * maxSide / sw; } else { nh = maxSide; nw = sw * maxSide / sh; }
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
    }
    *w = nw; *h = nh;
    if (!rgba) return true;
    Gdiplus::Bitmap dst(nw, nh, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&dst);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        Gdiplus::ImageAttributes at;
        at.SetWrapMode(Gdiplus::WrapModeTileFlipXY);   // no dark fringe at the edges
        if (g.DrawImage(&src, Gdiplus::Rect(0, 0, nw, nh), 0, 0, sw, sh, Gdiplus::UnitPixel, &at) != Gdiplus::Ok) return false;
    }
    Gdiplus::BitmapData bd;
    Gdiplus::Rect all(0, 0, nw, nh);
    if (dst.LockBits(&all, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) != Gdiplus::Ok) return false;
    rgba->resize(static_cast<size_t>(nw) * nh * 4);
    for (int y = 0; y < nh; y++) {
        const unsigned char* s = static_cast<const unsigned char*>(bd.Scan0) + static_cast<ptrdiff_t>(y) * bd.Stride;
        unsigned char* d = rgba->data() + static_cast<size_t>(y) * nw * 4;
        for (int x = 0; x < nw; x++) { d[x * 4] = s[x * 4 + 2]; d[x * 4 + 1] = s[x * 4 + 1]; d[x * 4 + 2] = s[x * 4]; d[x * 4 + 3] = s[x * 4 + 3]; }
    }
    dst.UnlockBits(&bd);
    return true;
}

}  // namespace img
