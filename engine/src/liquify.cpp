// Liquify: a coarse displacement field D; the layer shows original(p + D(p)).
// Every dab edits D locally and re-renders only the touched area from the
// untouched original pixels, so repeated pushes never accumulate blur.
#include "document_internal.h"

namespace drouin {

const DocState* Document::liquifyBefore() const { return liquify_ ? liquify_->before.get() : nullptr; }

bool Document::beginLiquify() {
    if (stroke_) endStroke();
    if (liquify_) return true;
    Layer* layer = activeLayer();
    if (!layer || layer->isGroup() || layer->tileCount() == 0 || xform_) return false;
    auto st = std::make_unique<LiquifyState>();
    st->layerId = layer->id();
    st->before = captureState();
    st->original = layer->tiles();
    st->gw = width_ / kLiqCell + 2;
    st->gh = height_ / kLiqCell + 2;
    st->field.assign(size_t(st->gw) * st->gh, Vec2(0, 0));
    liquify_ = std::move(st);
    return true;
}

namespace {
inline Vec2 fieldAt(const std::vector<Vec2>& f, int gw, int gh, float x, float y) {
    const float gx = std::clamp(x / kLiqCell, 0.0f, float(gw - 1) - 0.001f);
    const float gy = std::clamp(y / kLiqCell, 0.0f, float(gh - 1) - 0.001f);
    const int ix = int(gx), iy = int(gy);
    const float fx = gx - ix, fy = gy - iy;
    const Vec2 a = f[size_t(iy) * gw + ix], b = f[size_t(iy) * gw + ix + 1];
    const Vec2 c = f[size_t(iy + 1) * gw + ix], d = f[size_t(iy + 1) * gw + ix + 1];
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
}

// Bilinear sample of premultiplied pixels from a tile map, with a 1-tile cache.
struct MapSampler {
    const TileMap& map;
    TileKey key{INT32_MIN, INT32_MIN};
    const Tile* tile = nullptr;
    const uint8_t* px(int x, int y) {
        if (x < 0 || y < 0) return nullptr;
        const TileKey k{x / kTileSize, y / kTileSize};
        if (!(k == key)) {
            key = k;
            auto it = map.find(k);
            tile = it == map.end() ? nullptr : it->second.get();
        }
        return tile ? &tile->px[((y % kTileSize) * kTileSize + (x % kTileSize)) * 4] : nullptr;
    }
    void sample(float x, float y, float out[4]) {
        x -= 0.5f; y -= 0.5f;
        const int ix = int(std::floor(x)), iy = int(std::floor(y));
        const float fx = x - ix, fy = y - iy;
        const float w[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy};
        const int dx[4] = {0, 1, 0, 1}, dy[4] = {0, 0, 1, 1};
        out[0] = out[1] = out[2] = out[3] = 0;
        for (int j = 0; j < 4; ++j) {
            const uint8_t* p = px(ix + dx[j], iy + dy[j]);
            if (!p) continue;
            for (int c = 0; c < 4; ++c) out[c] += p[c] * w[j];
        }
    }
};
}  // namespace

void Document::liquifyDab(LiquifyMode mode, float cx, float cy, float dx, float dy, float radius, float strength) {
    if (!liquify_) return;
    LiquifyState& st = *liquify_;
    radius = std::max(4.0f, radius);
    strength = clamp01(strength);
    const int gx0 = std::max(0, int((cx - radius) / kLiqCell)), gx1 = std::min(st.gw - 1, int((cx + radius) / kLiqCell) + 1);
    const int gy0 = std::max(0, int((cy - radius) / kLiqCell)), gy1 = std::min(st.gh - 1, int((cy + radius) / kLiqCell) + 1);
    const float r2 = radius * radius;
    // Edits read from a copy so one dab is order-independent.
    std::vector<Vec2> src(st.field);
    for (int gy = gy0; gy <= gy1; ++gy) {
        for (int gx = gx0; gx <= gx1; ++gx) {
            const float px = float(gx * kLiqCell), py = float(gy * kLiqCell);
            const float ox = px - cx, oy = py - cy;
            const float d2 = ox * ox + oy * oy;
            if (d2 >= r2) continue;
            float w = 1.0f - d2 / r2;
            w *= w;
            if (sel_.active) w *= sel_.value(std::min(width_ - 1, int(px)), std::min(height_ - 1, int(py))) / 255.0f;
            if (w <= 0) continue;
            Vec2& D = st.field[size_t(gy) * st.gw + gx];
            switch (mode) {
                case LiquifyMode::Push: {
                    // Content follows the pen: sample where the content came from.
                    const float k = w * strength;
                    const Vec2 from(px - dx * k, py - dy * k);
                    D = fieldAt(src, st.gw, st.gh, from.x, from.y) + Vec2(from.x - px, from.y - py);
                    break;
                }
                case LiquifyMode::TwirlCW:
                case LiquifyMode::TwirlCCW: {
                    const float a = (mode == LiquifyMode::TwirlCW ? -1.0f : 1.0f) * 0.12f * strength * w;
                    const float cs = std::cos(a), sn = std::sin(a);
                    const Vec2 from(cx + ox * cs - oy * sn, cy + ox * sn + oy * cs);
                    D = fieldAt(src, st.gw, st.gh, from.x, from.y) + Vec2(from.x - px, from.y - py);
                    break;
                }
                case LiquifyMode::Pinch:
                case LiquifyMode::Expand: {
                    const float k = (mode == LiquifyMode::Pinch ? 1.0f : -1.0f) * 0.06f * strength * w;
                    const Vec2 from(px + ox * k, py + oy * k);
                    D = fieldAt(src, st.gw, st.gh, from.x, from.y) + Vec2(from.x - px, from.y - py);
                    break;
                }
                case LiquifyMode::Restore:
                    D = D * (1.0f - 0.25f * strength * w);
                    break;
            }
        }
    }
    liquifyRender(int(cx - radius) - kLiqCell, int(cy - radius) - kLiqCell, int(cx + radius) + kLiqCell + 1,
                  int(cy + radius) + kLiqCell + 1);
}

void Document::liquifyRender(int x0, int y0, int x1, int y1) {
    LiquifyState& st = *liquify_;
    Layer* layer = layerById(st.layerId);
    if (!layer) return;
    x0 = std::max(0, x0); y0 = std::max(0, y0);
    x1 = std::min(width_, x1); y1 = std::min(height_, y1);
    if (x0 >= x1 || y0 >= y1) return;
    MapSampler smp{st.original};
    for (int ty = y0 / kTileSize; ty <= (y1 - 1) / kTileSize; ++ty) {
        for (int tx = x0 / kTileSize; tx <= (x1 - 1) / kTileSize; ++tx) {
            const TileKey key{tx, ty};
            Tile* dst = nullptr;
            auto own = st.owned.find(key);
            if (own != st.owned.end()) dst = own->second;
            const int ox = tx * kTileSize, oy = ty * kTileSize;
            TileRect r;
            for (int gy = std::max(y0, oy); gy < std::min(y1, oy + kTileSize); ++gy) {
                for (int gx = std::max(x0, ox); gx < std::min(x1, ox + kTileSize); ++gx) {
                    const Vec2 D = fieldAt(st.field, st.gw, st.gh, gx + 0.5f, gy + 0.5f);
                    float s[4];
                    smp.sample(gx + 0.5f + D.x, gy + 0.5f + D.y, s);
                    if (!dst) {
                        if (s[3] < 0.5f) {
                            // Still transparent and no tile yet: skip unless the layer had pixels here.
                            if (!layer->tile(key)) continue;
                        }
                        TilePtr cur = layer->tile(key);
                        auto t = cur ? std::make_shared<Tile>(*cur) : std::make_shared<Tile>();
                        dst = t.get();
                        st.owned.emplace(key, dst);
                        layer->exchange(key, t);
                    }
                    uint8_t* p = &dst->px[((gy - oy) * kTileSize + (gx - ox)) * 4];
                    p[3] = uint8_t(std::min(255.0f, s[3] + 0.5f));
                    for (int c = 0; c < 3; ++c) p[c] = std::min(p[3], uint8_t(std::min(255.0f, s[c] + 0.5f)));
                    r.add(gx - ox, gy - oy, gx - ox + 1, gy - oy + 1);
                }
            }
            if (!r.empty()) markDirtyRect(st.layerId, key, r.x0, r.y0, r.x1, r.y1);
        }
    }
}

void Document::commitLiquify() {
    if (!liquify_) return;
    Layer* layer = layerById(liquify_->layerId);
    bool moved = false;
    for (auto& v : liquify_->field)
        if (v.x != 0 || v.y != 0) { moved = true; break; }
    if (layer) {
        std::vector<TileKey> empty;
        for (auto& [k, t] : liquify_->owned)
            if (t->isEmpty()) empty.push_back(k);
        for (auto& k : empty) { layer->exchange(k, nullptr); markDirty(layer->id(), k); }
    }
    auto before = liquify_->before;
    liquify_.reset();
    ++structureVersion_;
    if (moved) pushState(before, "Liquify");
    else restoreState(*before);
}

void Document::cancelLiquify() {
    if (!liquify_) return;
    auto before = liquify_->before;
    liquify_.reset();
    restoreState(*before);
}

}  // namespace drouin
