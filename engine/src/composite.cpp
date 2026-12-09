// CPU compositing: the same rules the GPU compositor uses (opacity, mask,
// clipping, blend modes, isolated groups), for the eyedropper, merging, group
// flattening, thumbnails and tests.
#include "document_internal.h"

#include <unordered_set>

namespace drouin {

namespace {

float maskAt(const Layer& l, TileKey k, int i) {
    if (!l.hasMask()) return 1.0f;
    TilePtr m = l.tile(k, Channel::Mask);
    return m ? m->px[i * 4 + 3] * (1.0f / 255.0f) : 1.0f;
}

}  // namespace

int Document::subtreeStart(int index) const {
    // Descendants sit directly below a group; walk down while they belong to it.
    if (index < 0 || !layers_[index]->isGroup()) return index;
    int s = index;
    while (s - 1 >= 0 && isDescendantOf(*layers_[s - 1], layers_[index]->id())) --s;
    return s;
}

bool Document::isDescendantOf(const Layer& l, uint32_t groupId) const {
    uint32_t p = l.parent();
    for (int guard = 0; p != 0 && guard < 64; ++guard) {
        if (p == groupId) return true;
        const Layer* g = layerById(p);
        if (!g) return false;
        p = g->parent();
    }
    return false;
}

// Alpha of item `idx` as a clipping base (pixels x mask, or a group's composite).
float Document::baseAlphaAt(int idx, TileKey k, int i) const {
    const Layer& b = *layers_[idx];
    if (b.isGroup()) {
        float g[4] = {0, 0, 0, 0};
        compositeRange(subtreeStart(idx), idx - 1, b.id(), k, i, g);
        return g[3];
    }
    TilePtr t = b.tile(k);
    if (!t) return 0.0f;
    return t->px[i * 4 + 3] * (1.0f / 255.0f) * maskAt(b, k, i);
}

// Nearest non-clipped sibling below `idx` (same parent).
int Document::clipBaseIndex(int idx) const {
    const uint32_t parent = layers_[idx]->parent();
    for (int j = idx - 1; j >= 0; --j) {
        const Layer& c = *layers_[j];
        if (c.parent() != parent) {
            if (parent != 0 && !isDescendantOf(c, parent)) return -1;  // left the parent group
            continue;                                                  // inside a sibling group
        }
        if (!c.clipped()) return j;
    }
    return -1;
}

// Premultiplied contribution of item `idx` (a layer or a group) at a pixel.
bool Document::sourceAt(int idx, TileKey k, int i, float s[4]) const {
    const Layer& l = *layers_[idx];
    if (!l.visible() || l.opacity() <= 0) return false;
    float f = l.opacity();
    if (l.isGroup()) {
        float g[4] = {0, 0, 0, 0};
        compositeRange(subtreeStart(idx), idx - 1, l.id(), k, i, g);
        if (g[3] <= 0) return false;
        for (int c = 0; c < 4; ++c) s[c] = g[c] * f;
        return true;
    }
    TilePtr t = l.tile(k);
    if (!t) return false;
    f *= maskAt(l, k, i);
    if (l.clipped()) {
        // A clipped layer needs a visible plain layer as its base (groups can't be bases).
        const int b = clipBaseIndex(idx);
        if (b < 0 || !layers_[b]->visible() || layers_[b]->isGroup()) return false;
        f *= baseAlphaAt(b, k, i);
    }
    if (f <= 0) return false;
    for (int c = 0; c < 4; ++c) s[c] = t->px[i * 4 + c] * (1.0f / 255.0f) * f;
    return s[3] > 0;
}

// Composites the direct children of `parent` found in [lo, hi] onto d.
void Document::compositeRange(int lo, int hi, uint32_t parent, TileKey k, int i, float d[4]) const {
    for (int idx = std::max(0, lo); idx <= hi; ++idx) {
        const Layer& l = *layers_[idx];
        if (l.parent() != parent) continue;  // inside a child group: handled by that group
        if (parent == 0 && animHidesRoot(idx)) continue;  // animation: other frames
        float s[4];
        if (sourceAt(idx, k, i, s)) blendPremul(l.blend(), s, d);
    }
}

Color Document::samplePixel(int x, int y) const {
    float d[4] = {background_.r * background_.a, background_.g * background_.a, background_.b * background_.a,
                  background_.a};
    if (x >= 0 && y >= 0 && x < width_ && y < height_) {
        const TileKey k{x / kTileSize, y / kTileSize};
        const int i = (y % kTileSize) * kTileSize + (x % kTileSize);
        compositeRange(0, int(layers_.size()) - 1, 0, k, i, d);
    }
    Color out{d[0], d[1], d[2], d[3]};
    if (out.a > 0) { out.r /= out.a; out.g /= out.a; out.b /= out.a; }
    return out;
}

// Group content (children only, without the group's own opacity/mode) as tiles.
std::vector<std::pair<TileKey, TilePtr>> Document::renderGroup(int idx) const {
    const int s = subtreeStart(idx);
    std::unordered_set<TileKey, TileKeyHash> keys;
    for (int j = s; j < idx; ++j)
        for (auto& kv : layers_[j]->tiles()) keys.insert(kv.first);
    std::vector<std::pair<TileKey, TilePtr>> out;
    for (const TileKey& k : keys) {
        auto t = std::make_shared<Tile>();
        for (int p = 0; p < kTilePixels; ++p) {
            float g[4] = {0, 0, 0, 0};
            compositeRange(s, idx - 1, layers_[idx]->id(), k, p, g);
            const float a = std::min(1.0f, g[3]);
            t->px[p * 4 + 3] = uint8_t(a * 255.0f + 0.5f);
            for (int c = 0; c < 3; ++c)
                t->px[p * 4 + c] = std::min(t->px[p * 4 + 3], uint8_t(std::min(1.0f, g[c]) * 255.0f + 0.5f));
        }
        if (!t->isEmpty()) out.emplace_back(k, t);
    }
    return out;
}

bool Document::mergeDown(uint32_t id) {
    const int i = layerIndex(id);
    if (i < 1 || stroke_ || xform_ || liquify_) return false;
    Layer& top = *layers_[i];
    Layer& below = *layers_[i - 1];
    // Only two plain sibling layers can merge.
    if (top.isGroup() || below.isGroup() || below.parent() != top.parent()) return false;
    auto before = captureState();

    std::unordered_set<TileKey, TileKeyHash> keys;
    for (auto& kv : top.tiles()) keys.insert(kv.first);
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
            if (sourceAt(i, k, p, s)) blendPremul(top.blend(), s, d);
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

bool Document::flattenGroup(uint32_t id) {
    const int g = layerIndex(id);
    if (g < 0 || !layers_[g]->isGroup() || stroke_ || xform_ || liquify_) return false;
    auto before = captureState();
    const Layer& grp = *layers_[g];
    auto flat = std::make_unique<Layer>(nextLayerId_++, grp.name());
    flat->setOpacity(grp.opacity());
    flat->setVisible(grp.visible());
    flat->setBlend(grp.blend());
    flat->setParent(grp.parent());
    for (auto& [k, t] : renderGroup(g)) flat->exchange(k, t);
    markLayerDirty(*flat);
    const int s = subtreeStart(g);
    layers_.erase(layers_.begin() + s, layers_.begin() + g + 1);
    layers_.insert(layers_.begin() + s, std::move(flat));
    activeIndex_ = size_t(s);
    ++structureVersion_;
    pushState(before, "Achatar grupo");
    return true;
}

}  // namespace drouin
