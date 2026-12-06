// Bucket fill with tolerance, optional "all layers" reference, smart gap closing
// and edge expansion, limited by the selection.
//
// Smart fill: line art often has small gaps that would let a fill leak out. The
// barrier (pixels that differ from the seed) is dilated by `gapClose` pixels before
// flooding, which closes those gaps; the flooded region is then dilated back by the
// same amount (plus `expand`) so it reaches the lines again.
#include "document_internal.h"

#include <cstring>
#include <deque>

namespace drouin {

namespace {

// Square dilation of a binary mask by r pixels (separable max filter).
void dilate(std::vector<uint8_t>& m, int w, int h, int r) {
    if (r <= 0) return;
    std::vector<uint8_t> tmp(m.size());
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = &m[size_t(y) * w];
        uint8_t* out = &tmp[size_t(y) * w];
        int last = -1000000;  // position of the latest set pixel to the left
        for (int x = 0; x < w; ++x) { if (row[x]) last = x; out[x] = (x - last <= r) ? 1 : 0; }
        last = 1000000;
        for (int x = w - 1; x >= 0; --x) { if (row[x]) last = x; if (last - x <= r) out[x] = 1; }
    }
    for (int x = 0; x < w; ++x) {
        int last = -1000000;
        for (int y = 0; y < h; ++y) { if (tmp[size_t(y) * w + x]) last = y; m[size_t(y) * w + x] = (y - last <= r) ? 1 : 0; }
        last = 1000000;
        for (int y = h - 1; y >= 0; --y) { if (tmp[size_t(y) * w + x]) last = y; if (last - y <= r) m[size_t(y) * w + x] = 1; }
    }
}

}  // namespace

bool Document::fill(const FillParams& fp) {
    if (stroke_ || xform_ || liquify_) return false;
    Layer* layer = activeLayer();
    if (!layer || layer->isGroup()) return false;
    const int W = width_, H = height_;
    const int sx = int(std::floor(fp.x)), sy = int(std::floor(fp.y));
    if (sx < 0 || sy < 0 || sx >= W || sy >= H) return false;
    if (sel_.active && sel_.value(sx, sy) == 0) return false;

    // Reference image (premultiplied RGBA8): the active layer or the visible composite.
    std::vector<uint8_t> ref;
    if (fp.allLayers) {
        ref.resize(size_t(W) * H * 4);
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                float d[4] = {0, 0, 0, 0};
                compositeRange(0, int(layers_.size()) - 1, 0, {x / kTileSize, y / kTileSize},
                               (y % kTileSize) * kTileSize + (x % kTileSize), d);
                uint8_t* p = &ref[(size_t(y) * W + x) * 4];
                for (int c = 0; c < 4; ++c) p[c] = uint8_t(std::clamp(d[c], 0.0f, 1.0f) * 255.0f + 0.5f);
            }
    }
    auto refPx = [&](int x, int y, uint8_t out[4]) {
        if (fp.allLayers) { std::memcpy(out, &ref[(size_t(y) * W + x) * 4], 4); return; }
        TilePtr t = layer->tile({x / kTileSize, y / kTileSize});
        if (!t) { out[0] = out[1] = out[2] = out[3] = 0; return; }
        std::memcpy(out, &t->px[((y % kTileSize) * kTileSize + (x % kTileSize)) * 4], 4);
    };
    uint8_t seed[4];
    refPx(sx, sy, seed);
    const int tol = int(clamp01(fp.tolerance) * 255.0f + 0.5f);

    // barrier = pixels that are NOT part of the seed's colour region
    std::vector<uint8_t> barrier(size_t(W) * H, 0);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            uint8_t p[4];
            refPx(x, y, p);
            int diff = 0;
            for (int c = 0; c < 4; ++c) diff = std::max(diff, std::abs(int(p[c]) - int(seed[c])));
            if (diff > tol) barrier[size_t(y) * W + x] = 1;
        }
    const int gap = std::clamp(fp.gapClose, 0, 32);
    if (gap > 0) {
        dilate(barrier, W, H, (gap + 1) / 2);
        if (barrier[size_t(sy) * W + sx]) return false;  // seed sits on a (thickened) line
    }

    // Scanline flood fill from the seed.
    std::vector<uint8_t> region(size_t(W) * H, 0);
    std::deque<std::pair<int, int>> stack;
    stack.emplace_back(sx, sy);
    size_t filled = 0;
    while (!stack.empty()) {
        auto [x, y] = stack.back();
        stack.pop_back();
        const size_t row = size_t(y) * W;
        if (region[row + x] || barrier[row + x]) continue;
        int l = x, r = x;
        while (l > 0 && !region[row + l - 1] && !barrier[row + l - 1]) --l;
        while (r < W - 1 && !region[row + r + 1] && !barrier[row + r + 1]) ++r;
        for (int i = l; i <= r; ++i) region[row + i] = 1;
        filled += size_t(r - l + 1);
        for (int ny : {y - 1, y + 1}) {
            if (ny < 0 || ny >= H) continue;
            const size_t nrow = size_t(ny) * W;
            bool inRun = false;
            for (int i = l; i <= r; ++i) {
                const bool open = !region[nrow + i] && !barrier[nrow + i];
                if (open && !inRun) stack.emplace_back(i, ny);
                inRun = open;
            }
        }
    }
    if (filled == 0) return false;
    dilate(region, W, H, (gap + 1) / 2 + std::max(0, fp.expand));

    // Paint the region into the active layer (under the selection), as one undo step.
    auto before = captureState();
    const float cr = clamp01(fp.color.r), cg = clamp01(fp.color.g), cb = clamp01(fp.color.b);
    const bool lockAlpha = layer->alphaLocked();
    std::unordered_map<TileKey, std::shared_ptr<Tile>, TileKeyHash> changed;
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if (!region[size_t(y) * W + x]) continue;
            const float a = clamp01(fp.color.a) * (sel_.active ? sel_.value(x, y) / 255.0f : 1.0f);
            if (a <= 0) continue;
            const TileKey k{x / kTileSize, y / kTileSize};
            auto it = changed.find(k);
            if (it == changed.end()) {
                TilePtr old = layer->tile(k);
                it = changed.emplace(k, old ? std::make_shared<Tile>(*old) : std::make_shared<Tile>()).first;
            }
            uint8_t* p = &it->second->px[((y % kTileSize) * kTileSize + (x % kTileSize)) * 4];
            if (lockAlpha) {
                const float oa = p[3] / 255.0f;
                p[0] = uint8_t(p[0] * (1 - a) + cr * oa * 255.0f * a + 0.5f);
                p[1] = uint8_t(p[1] * (1 - a) + cg * oa * 255.0f * a + 0.5f);
                p[2] = uint8_t(p[2] * (1 - a) + cb * oa * 255.0f * a + 0.5f);
            } else {
                p[0] = uint8_t(p[0] * (1 - a) + cr * 255.0f * a + 0.5f);
                p[1] = uint8_t(p[1] * (1 - a) + cg * 255.0f * a + 0.5f);
                p[2] = uint8_t(p[2] * (1 - a) + cb * 255.0f * a + 0.5f);
                p[3] = uint8_t(p[3] * (1 - a) + 255.0f * a + 0.5f);
            }
        }
    }
    for (auto& [k, t] : changed) {
        layer->exchange(k, t->isEmpty() ? nullptr : t);
        markDirty(layer->id(), k);
    }
    pushState(before, "Preenchimento");
    return true;
}

}  // namespace drouin
