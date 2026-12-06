// CPU compositing: the same rules the GPU renderer uses (opacity, mask, clipping,
// blend mode), for the eyedropper, merging layers and tests.
#include "document_internal.h"

#include <unordered_set>

namespace drouin {

namespace {

// Nearest layer below index i that is not clipped itself (the clipping base).
int clipBase(const std::vector<std::unique_ptr<Layer>>& layers, int i) {
    for (int j = i - 1; j >= 0; --j)
        if (!layers[j]->clipped()) return j;
    return -1;
}

// Mask value 0..1 of a layer at a pixel (1 without mask / missing tile).
float maskAt(const Layer& l, TileKey k, int i) {
    if (!l.hasMask()) return 1.0f;
    TilePtr m = l.tile(k, Channel::Mask);
    return m ? m->px[i * 4 + 3] * (1.0f / 255.0f) : 1.0f;
}

// Alpha of the clipping base (pixels x mask, opacity excluded).
float baseAlphaAt(const Layer& base, TileKey k, int i) {
    TilePtr t = base.tile(k);
    if (!t) return 0.0f;
    return t->px[i * 4 + 3] * (1.0f / 255.0f) * maskAt(base, k, i);
}

// Premultiplied contribution of layer `idx` at a pixel, ready to blend.
bool layerSource(const std::vector<std::unique_ptr<Layer>>& layers, int idx, TileKey k, int i, float s[4]) {
    const Layer& l = *layers[idx];
    TilePtr t = l.tile(k);
    if (!t) return false;
    float f = l.opacity() * maskAt(l, k, i);
    if (l.clipped()) {
        const int b = clipBase(layers, idx);
        if (b < 0 || !layers[b]->visible()) return false;
        f *= baseAlphaAt(*layers[b], k, i);
    }
    if (f <= 0) return false;
    for (int c = 0; c < 4; ++c) s[c] = t->px[i * 4 + c] * (1.0f / 255.0f) * f;
    return s[3] > 0;
}

}  // namespace

Color Document::samplePixel(int x, int y) const {
    float d[4] = {background_.r * background_.a, background_.g * background_.a, background_.b * background_.a,
                  background_.a};
    if (x >= 0 && y >= 0 && x < width_ && y < height_) {
        const TileKey k{x / kTileSize, y / kTileSize};
        const int i = (y % kTileSize) * kTileSize + (x % kTileSize);
        for (int idx = 0; idx < int(layers_.size()); ++idx) {
            if (!layers_[idx]->visible()) continue;
            float s[4];
            if (layerSource(layers_, idx, k, i, s)) blendPremul(layers_[idx]->blend(), s, d);
        }
    }
    Color out{d[0], d[1], d[2], d[3]};
    if (out.a > 0) { out.r /= out.a; out.g /= out.a; out.b /= out.a; }
    return out;
}

bool Document::mergeDown(uint32_t id) {
    const int i = layerIndex(id);
    if (i < 1 || stroke_ || xform_) return false;
    auto before = captureState();
    Layer& top = *layers_[i];
    Layer& below = *layers_[i - 1];

    std::unordered_set<TileKey, TileKeyHash> keys;
    for (auto& kv : top.tiles()) keys.insert(kv.first);
    for (auto& kv : below.tiles()) keys.insert(kv.first);
    if (below.hasMask())  // a hidden part of the lower layer stays hidden after baking
        for (auto& kv : below.tiles()) keys.insert(kv.first);

    std::vector<std::pair<TileKey, TilePtr>> result;
    for (const TileKey& k : keys) {
        auto out = std::make_shared<Tile>();
        TilePtr bt = below.tile(k);
        for (int p = 0; p < kTilePixels; ++p) {
            float d[4] = {0, 0, 0, 0};
            if (bt) {
                const float m = maskAt(below, k, p);
                for (int c = 0; c < 4; ++c) d[c] = bt->px[p * 4 + c] * (1.0f / 255.0f) * m;
            }
            float s[4];
            if (top.visible() && layerSource(layers_, i, k, p, s)) blendPremul(top.blend(), s, d);
            const float a = std::min(1.0f, d[3]);
            out->px[p * 4 + 3] = uint8_t(a * 255.0f + 0.5f);
            for (int c = 0; c < 3; ++c)
                out->px[p * 4 + c] = std::min(out->px[p * 4 + 3], uint8_t(std::min(1.0f, d[c]) * 255.0f + 0.5f));
        }
        result.emplace_back(k, out->isEmpty() ? nullptr : out);
    }
    for (auto& kv : below.tiles(Channel::Mask)) markDirty(below.id(), kv.first, Channel::Mask);
    below.setHasMask(false);
    for (auto& [k, t] : result) {
        below.exchange(k, t);
        markDirty(below.id(), k);
    }
    const uint32_t belowId = below.id();
    layers_.erase(layers_.begin() + i);
    activeIndex_ = size_t(layerIndex(belowId));
    ++structureVersion_;
    pushState(before, "Mesclar para baixo");
    return true;
}

}  // namespace drouin
