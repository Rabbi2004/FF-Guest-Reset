// Level reader for the lobby avatar badge (see ocr.h).
//
// The badge digit is light-on-dark inside a fixed corner of the avatar, so the
// reader binarises that rectangle, splits it into column components (one per
// digit) and matches each component against 8x12 sans-serif digit templates by
// Hamming distance after bounding-box normalisation.  Anything ambiguous - a
// popup over the badge, an empty rectangle, a glyph that matches no template
// closely - yields 0, i.e. "not recorded", never a guess.
#include "core/ocr.h"

#include <windows.h>
#include <wincodec.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace ffg {
namespace {

// 8 columns x 12 rows per digit, '#' = ink.  Generic sans-serif shapes: what
// separates the digits is topology (rings, bars, diagonals), which survives
// the game's own font well enough at badge size.
const char* kDigitArt[10][12] = {
    {"..####..", ".#....#.", ".#....#.", ".#....#.", ".#....#.", ".#....#.",
     ".#....#.", ".#....#.", ".#....#.", ".#....#.", ".#....#.", "..####.."},
    {"...##...", "..###...", "...##...", "...##...", "...##...", "...##...",
     "...##...", "...##...", "...##...", "...##...", "...##...", "..####.."},
    {"..####..", ".#....#.", "......#.", "......#.", ".....#..", "....#...",
     "...#....", "..#.....", ".#......", ".#......", ".#......", ".######."},
    {"..####..", ".#....#.", "......#.", "......#.", ".....#..", "...###..",
     ".....#..", "......#.", "......#.", ".#....#.", ".#....#.", "..####.."},
    {"....#...", "...##...", "..#.#...", ".#..#...", ".#..#...", "######..",
     "....#...", "....#...", "....#...", "....#...", "....#...", "....#..."},
    {"######..", ".#......", ".#......", ".#......", ".#####..", ".#....#.",
     "......#.", "......#.", "......#.", ".#....#.", ".#....#.", "..####.."},
    {"...##...", "..#.....", ".#......", ".#......", ".#......", ".#####..",
     ".#....#.", ".#....#.", ".#....#.", ".#....#.", ".#....#.", "..####.."},
    {"######..", "......#.", ".....#..", "....#...", "...#....", "..#.....",
     "..#.....", "..#.....", "..#.....", "..#.....", "..#.....", "..#....."},
    {"..####..", ".#....#.", ".#....#.", ".#....#.", ".#....#.", "..####..",
     ".#....#.", ".#....#.", ".#....#.", ".#....#.", ".#....#.", "..####.."},
    {"..####..", ".#....#.", ".#....#.", ".#....#.", ".#....#.", "..#####.",
     "......#.", "......#.", "......#.", "......#.", ".....#..", "..###..."},
};

constexpr int kGridW = 8, kGridH = 12;

// Ink bounding box of one template.  A column component reaching the reader is
// cropped to its own ink, so it has to be compared against the template's ink
// box rather than the whole 8x12 cell: every art row leaves the outer columns
// blank, and sampling the component over all 8 columns would shift the glyph.
struct ArtBox { int x0, x1, y0, y1; };

ArtBox art_box(int digit) {
    ArtBox b{kGridW, -1, kGridH, -1};
    for (int y = 0; y < kGridH; ++y)
        for (int x = 0; x < kGridW; ++x)
            if (kDigitArt[digit][y][x] == '#') {
                b.x0 = std::min(b.x0, x); b.x1 = std::max(b.x1, x);
                b.y0 = std::min(b.y0, y); b.y1 = std::max(b.y1, y);
            }
    return b;
}

int hamming(const uint8_t* grid, int digit) {
    int bad = 0;
    for (int y = 0; y < kGridH; ++y)
        for (int x = 0; x < kGridW; ++x) {
            const bool want = kDigitArt[digit][y][x] == '#';
            if (want != (grid[y * kGridW + x] != 0)) ++bad;
        }
    return bad;
}

// Nearest-pixel sample of one column component into the 8x12 grid.
int classify(const std::vector<uint8_t>& ink, int rw, int x0, int x1, int y0, int y1) {
    const int cw = x1 - x0 + 1, ch = y1 - y0 + 1;
    int best = -1, best_d = 100000;
    for (int d = 0; d < 10; ++d) {
        const ArtBox b = art_box(d);
        const int bw = b.x1 - b.x0 + 1, bh = b.y1 - b.y0 + 1;
        uint8_t grid[kGridH * kGridW] = {0};
        for (int gy = b.y0; gy <= b.y1; ++gy)
            for (int gx = b.x0; gx <= b.x1; ++gx) {
                const int sx = x0 + ((gx - b.x0) * cw + cw / 2) / bw;
                const int sy = y0 + ((gy - b.y0) * ch + ch / 2) / bh;
                grid[gy * kGridW + gx] = ink[sy * rw + sx];
            }
        const int dist = hamming(grid, d);
        if (dist < best_d) { best_d = dist; best = d; }
    }
    return best_d <= 26 ? best : -1;
}

}  // namespace

const char* ocr_digit_art(int digit, int row) {
    if (digit < 0 || digit > 9 || row < 0 || row >= kGridH) return "........";
    return kDigitArt[digit][row];
}

int ocr_level_from_bgra(const uint8_t* px, int w, int h, int stride) {
    if (!px || w < 200 || h < 200) return 0;
    // Badge digit rectangle, measured on the live 1600x900 lobby frame.
    const int x0 = static_cast<int>(w * 0.0344), x1 = static_cast<int>(w * 0.0450);
    const int y0 = static_cast<int>(h * 0.0478), y1 = static_cast<int>(h * 0.0756);
    if (x1 <= x0 || y1 <= y0) return 0;
    const int rw = x1 - x0, rh = y1 - y0;
    std::vector<uint8_t> ink(static_cast<size_t>(rw) * rh, 0);
    int total = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const uint8_t* p = px + static_cast<size_t>(y) * stride + static_cast<size_t>(x) * 4;
            const int lum = (p[0] * 114 + p[1] * 587 + p[2] * 299) / 1000;  // BGR
            if (lum > 120) { ink[static_cast<size_t>(y - y0) * rw + (x - x0)] = 1; ++total; }
        }
    const double frac = static_cast<double>(total) / (rw * rh);
    if (frac < 0.02 || frac > 0.45) return 0;  // empty box, or a popup filling it

    // Split into column components (one per digit), ignoring 1px noise columns.
    struct Comp { int x0, x1, y0, y1, n; };
    std::vector<Comp> comps;
    int cx0 = -1;
    for (int x = 0; x <= rw; ++x) {
        int col = 0;
        if (x < rw) for (int y = 0; y < rh; ++y) col += ink[static_cast<size_t>(y) * rw + x];
        if (col > 0 && cx0 < 0) cx0 = x;
        if (col == 0 && cx0 >= 0) { comps.push_back({cx0, x - 1, 0, 0, 0}); cx0 = -1; }
    }
    if (comps.empty() || comps.size() > 2) return 0;
    for (auto& c : comps) {
        c.y0 = rh; c.y1 = -1;
        for (int y = 0; y < rh; ++y)
            for (int x = c.x0; x <= c.x1; ++x)
                if (ink[static_cast<size_t>(y) * rw + x]) {
                    c.y0 = std::min(c.y0, y); c.y1 = std::max(c.y1, y); ++c.n;
                }
        const int cw = c.x1 - c.x0 + 1, ch = c.y1 - c.y0 + 1;
        if (c.n < 12 || cw < 3 || cw > 18 || ch < rh / 2 || ch > rh) return 0;
    }

    int level = 0;
    for (const auto& c : comps) {
        const int d = classify(ink, rw, c.x0, c.x1, c.y0, c.y1);
        if (d < 0) return 0;
        level = level * 10 + d;
    }
    return level;
}

int ocr_level_from_png(const std::vector<uint8_t>& png) {
    if (png.size() < 16) return 0;
    const bool co = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    int level = 0;
    IWICImagingFactory* fac = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) {
        IWICStream* stm = nullptr;
        if (SUCCEEDED(fac->CreateStream(&stm)) &&
            SUCCEEDED(stm->InitializeFromMemory(const_cast<BYTE*>(png.data()), static_cast<DWORD>(png.size())))) {
            IWICBitmapDecoder* dec = nullptr;
            if (SUCCEEDED(fac->CreateDecoderFromStream(stm, nullptr, WICDecodeMetadataCacheOnLoad, &dec))) {
                IWICBitmapFrameDecode* frm = nullptr;
                if (SUCCEEDED(dec->GetFrame(0, &frm))) {
                    IWICFormatConverter* conv = nullptr;
                    if (SUCCEEDED(fac->CreateFormatConverter(&conv)) &&
                        SUCCEEDED(conv->Initialize(frm, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                                                   nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                        UINT w = 0, hgt = 0;
                        if (SUCCEEDED(conv->GetSize(&w, &hgt)) && w && hgt) {
                            std::vector<uint8_t> buf(static_cast<size_t>(w) * hgt * 4);
                            if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(buf.size()),
                                                           buf.data())))
                                level = ocr_level_from_bgra(buf.data(), static_cast<int>(w),
                                                            static_cast<int>(hgt), static_cast<int>(w * 4));
                        }
                    }
                    if (conv) conv->Release();
                    frm->Release();
                }
                dec->Release();
            }
        }
        if (stm) stm->Release();
        fac->Release();
    }
    if (co) CoUninitialize();
    return level;
}

}  // namespace ffg
