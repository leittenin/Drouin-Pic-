// Brush painting: stroke lifecycle, dab rasterization, prediction overlay.
#include "document_internal.h"

#include <cstring>

namespace drouin {

const float* grainTexture() {
    static float tex[kTilePixels];
    static bool built = false;
    if (built) return tex;
    // Sum of tileable value-noise octaves, then contrast-stretched to 0..1.
    auto hash = [](int x, int y, int seed) {
        uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + uint32_t(seed) * 2246822519u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return float((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
    };
    float mn = 1e9f, mx = -1e9f;
    for (int y = 0; y < kTileSize; ++y)
        for (int x = 0; x < kTileSize; ++x) {
            // Paper-like: fine detail dominates (16..128 cells across the tile).
            float v = 0, amp = 0.35f, total = 0;
            for (int o = 0, cell = 16; o < 4; ++o, cell *= 2) {
                const float fx = float(x) * cell / kTileSize, fy = float(y) * cell / kTileSize;
                const int ix = int(fx), iy = int(fy);
                const float tx = fx - ix, ty = fy - iy;
                const float sx = tx * tx * (3 - 2 * tx), sy = ty * ty * (3 - 2 * ty);
                auto h = [&](int a, int b) { return hash(a % cell, b % cell, o); };
                const float top = h(ix, iy) + (h(ix + 1, iy) - h(ix, iy)) * sx;
                const float bot = h(ix, iy + 1) + (h(ix + 1, iy + 1) - h(ix, iy + 1)) * sx;
                v += (top + (bot - top) * sy) * amp;
                total += amp;
                amp *= 1.25f;
            }
            v /= total;
            tex[y * kTileSize + x] = v;
            mn = std::min(mn, v);
            mx = std::max(mx, v);
        }
    // Stretch and push towards the extremes so tooth and pits read clearly.
    for (float& v : tex) {
        float t = std::clamp(((v - mn) / (mx - mn) - 0.3f) / 0.4f, 0.0f, 1.0f);
        v = t * t * (3 - 2 * t);
    }
    built = true;
    return tex;
}

const Tile& fullTile() {
    static Tile t = [] { Tile x; x.px.fill(255); return x; }();
    return t;
}

void Document::beginStroke(const BrushParams& brush) {
    if (stroke_) endStroke();
    if (xform_) return;  // no painting while transforming
    Layer* layer = activeLayer();
    if (!layer) return;
    stroke_ = std::make_unique<StrokeState>();
    stroke_->brush = brush;
    stroke_->layerId = layer->id();
    stroke_->channel = paintTarget();
    stroke_->alphaLock = stroke_->channel == Channel::Color && layer->alphaLocked();
    // On a mask, painting hides by the brush colour's darkness; erasing reveals.
    const Color& c = brush.color;
    const float lum = 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
    stroke_->maskTarget = brush.tool == BlendTool::Erase ? 255.0f : clamp01(lum) * 255.0f;
    stroke_->lut.build(brush.hardness);
    if (brush.grain > 0) grainTexture();
    stroke_->sampler = std::make_unique<StrokeSampler>(brush, [this](const Dab& d) { applyDab(d); });
}

void Document::strokeInput(const InputSample& s) {
    if (!stroke_) return;
    stroke_->sampler->add(s);
    stroke_->recent.push_back(s);
    if (stroke_->recent.size() > 8) stroke_->recent.pop_front();
}

uint8_t* Document::strokeTile(TileKey k, const uint8_t** original, uint16_t** coverage) {
    StrokeState& st = *stroke_;
    auto it = st.working.find(k);
    if (it == st.working.end()) {
        Layer* layer = layerById(st.layerId);
        TilePtr old = layer->tile(k, st.channel);
        std::shared_ptr<Tile> fresh;
        if (old) fresh = std::make_shared<Tile>(*old);
        else if (st.channel == Channel::Mask) fresh = std::make_shared<Tile>(fullTile());
        else fresh = std::make_shared<Tile>();
        Tile* raw = fresh.get();
        layer->exchange(k, std::move(fresh), st.channel);
        st.originals.emplace(k, old);
        it = st.working.emplace(k, raw).first;
        auto cov = std::make_unique<uint16_t[]>(kTilePixels);
        std::memset(cov.get(), 0, kTilePixels * sizeof(uint16_t));
        st.coverage.emplace(k, std::move(cov));
    }
    const TilePtr& orig = st.originals[k];
    if (orig) *original = orig->px.data();
    else *original = st.channel == Channel::Mask ? fullTile().px.data() : nullptr;
    *coverage = st.coverage[k].get();
    return it->second->px.data();
}

void Document::applyDab(const Dab& d) {
    DabShape sh;
    if (!sh.init(d, width_, height_)) return;
    StrokeState& st = *stroke_;
    const BrushParams& b = st.brush;
    const FalloffLut& lut = st.lut;
    const bool erase = b.tool == BlendTool::Erase;
    const bool mask = st.channel == Channel::Mask;
    const bool alphaLock = st.alphaLock;
    if (erase && alphaLock) return;  // nothing to erase without touching alpha
    const float cr = clamp01(b.color.r) * 255.0f;
    const float cg = clamp01(b.color.g) * 255.0f;
    const float cb = clamp01(b.color.b) * 255.0f;
    const float cap = sh.cap;
    const uint32_t lid = st.layerId;
    const float* grain = b.grain > 0 ? grainTexture() : nullptr;
    const float grainAmt = clamp01(b.grain);
    const float invGrainScale = 1.0f / std::clamp(b.grainScale, 0.25f, 4.0f);
    const bool useSel = sel_.active;

    for (int ty = sh.y0 / kTileSize; ty <= (sh.y1 - 1) / kTileSize; ++ty) {
        for (int tx = sh.x0 / kTileSize; tx <= (sh.x1 - 1) / kTileSize; ++tx) {
            const TileKey key{tx, ty};
            const int ox = tx * kTileSize, oy = ty * kTileSize;
            const int gy0 = std::max(sh.y0, oy), gy1 = std::min(sh.y1, oy + kTileSize);
            // Selection for this tile (nullptr = fully unselected unless inverted).
            const Tile* selTile = nullptr;
            if (useSel) {
                auto sit = sel_.tiles.find(key);
                selTile = sit == sel_.tiles.end() ? nullptr : sit->second.get();
                if (!selTile && !sel_.inverted) continue;  // nothing selected here
            }
            const uint8_t* orig = nullptr;
            uint16_t* cov = nullptr;
            uint8_t* dst = nullptr;
            int rx0 = kTileSize, rx1 = 0, ry0 = kTileSize, ry1 = 0;
            for (int gy = gy0; gy < gy1; ++gy) {
                const float dy = (gy + 0.5f) - sh.cy;
                int a, bb;
                sh.rowSpan(dy, a, bb);
                a = std::max(a, ox);
                bb = std::min(bb, ox + kTileSize);
                if (a >= bb) continue;
                const int ly = gy - oy;
                const float* bayerRow = &kBayer[(gy & 3) * 4];
                for (int gx = a; gx < bb; ++gx) {
                    float m = lut.at(sh.t2((gx + 0.5f) - sh.cx, dy)) * sh.flow;
                    if (m <= 0) continue;
                    const int lx = gx - ox;
                    const int i = ly * kTileSize + lx;
                    if (grain) {
                        const int gxx = int(gx * invGrainScale) & (kTileSize - 1);
                        const int gyy = int(gy * invGrainScale) & (kTileSize - 1);
                        m *= 1.0f - grainAmt * (1.0f - grain[gyy * kTileSize + gxx]);
                    }
                    if (useSel) {
                        float sv = selTile ? selTile->px[i * 4 + 3] * (1.0f / 255.0f) : 0.0f;
                        if (sel_.inverted) sv = 1.0f - sv;
                        m *= sv;
                    }
                    if (m <= 0) continue;
                    if (!dst) dst = strokeTile(key, &orig, &cov);  // allocate on first real hit
                    float c = cov[i] * (1.0f / 65535.0f);
                    if (c >= cap) continue;
                    c += (cap - c) * m;
                    cov[i] = uint16_t(c * 65535.0f + 0.5f);
                    if (lx < rx0) rx0 = lx;
                    if (lx >= rx1) rx1 = lx + 1;
                    if (ly < ry0) ry0 = ly;
                    if (ly >= ry1) ry1 = ly + 1;

                    uint8_t* p = dst + i * 4;
                    const float inv = 1.0f - c;
                    const float dth = c < 0.999f ? bayerRow[gx & 3] : 0.5f;
                    float o0 = 0, o1 = 0, o2 = 0, o3 = 0;
                    if (orig) {
                        const uint8_t* q = orig + i * 4;
                        o0 = q[0]; o1 = q[1]; o2 = q[2]; o3 = q[3];
                    }
                    if (mask) {
                        const uint8_t v = to8(o3 * inv + st.maskTarget * c, dth);
                        p[0] = p[1] = p[2] = p[3] = v;
                    } else if (erase) {
                        p[3] = to8(o3 * inv, dth);
                        p[0] = std::min(p[3], to8(o0 * inv, dth));
                        p[1] = std::min(p[3], to8(o1 * inv, dth));
                        p[2] = std::min(p[3], to8(o2 * inv, dth));
                    } else if (alphaLock) {
                        // colour changes, alpha stays exactly as it was
                        const float k = o3 * (1.0f / 255.0f) * c;
                        p[3] = uint8_t(o3);
                        p[0] = std::min(p[3], to8(cr * k + o0 * inv, dth));
                        p[1] = std::min(p[3], to8(cg * k + o1 * inv, dth));
                        p[2] = std::min(p[3], to8(cb * k + o2 * inv, dth));
                    } else {
                        p[3] = to8(255.0f * c + o3 * inv, dth);
                        p[0] = std::min(p[3], to8(cr * c + o0 * inv, dth));
                        p[1] = std::min(p[3], to8(cg * c + o1 * inv, dth));
                        p[2] = std::min(p[3], to8(cb * c + o2 * inv, dth));
                    }
                }
            }
            if (rx0 < rx1) markDirtyRect(lid, key, rx0, ry0, rx1, ry1, st.channel);
        }
    }
}

// Prediction dabs: plain "max coverage" into the overlay, colour premultiplied.
// It only has to look right for a frame or two before real input replaces it.
void Document::applyOverlayDab(const Dab& d) {
    DabShape sh;
    if (!sh.init(d, width_, height_)) return;
    const BrushParams& b = stroke_->brush;
    const float cr = clamp01(b.color.r), cg = clamp01(b.color.g), cb = clamp01(b.color.b);
    for (int ty = sh.y0 / kTileSize; ty <= (sh.y1 - 1) / kTileSize; ++ty) {
        for (int tx = sh.x0 / kTileSize; tx <= (sh.x1 - 1) / kTileSize; ++tx) {
            const TileKey key{tx, ty};
            if (sel_.active && !sel_.inverted && !sel_.tiles.count(key)) continue;
            const int ox = tx * kTileSize, oy = ty * kTileSize;
            const int gy0 = std::max(sh.y0, oy), gy1 = std::min(sh.y1, oy + kTileSize);
            TilePtr tile = overlay_.tile(key);
            if (!tile) {
                tile = std::make_shared<Tile>();
                overlay_.exchange(key, tile);
            }
            uint8_t* dst = tile->px.data();
            TileRect r;
            for (int gy = gy0; gy < gy1; ++gy) {
                const float dy = (gy + 0.5f) - sh.cy;
                int a, bb;
                sh.rowSpan(dy, a, bb);
                a = std::max(a, ox);
                bb = std::min(bb, ox + kTileSize);
                for (int gx = a; gx < bb; ++gx) {
                    float m = stroke_->lut.at(sh.t2((gx + 0.5f) - sh.cx, dy)) * sh.flow * sh.cap;
                    if (sel_.active) m *= sel_.value(gx, gy) * (1.0f / 255.0f);
                    if (m <= 0) continue;
                    uint8_t* p = dst + ((gy - oy) * kTileSize + (gx - ox)) * 4;
                    const uint8_t a8 = uint8_t(m * 255.0f + 0.5f);
                    if (a8 <= p[3]) continue;
                    p[3] = a8;
                    p[0] = uint8_t(cr * a8 + 0.5f);
                    p[1] = uint8_t(cg * a8 + 0.5f);
                    p[2] = uint8_t(cb * a8 + 0.5f);
                    r.add(gx - ox, gy - oy, gx - ox + 1, gy - oy + 1);
                }
            }
            if (!r.empty()) {
                markDirtyRect(kOverlayLayerId, key, r.x0, r.y0, r.x1, r.y1);
                overlayTouched_.emplace_back(key, r);
            }
        }
    }
}

void Document::clearPrediction() {
    for (auto& [key, r] : overlayTouched_) {
        TilePtr t = overlay_.tile(key);
        if (!t) continue;
        for (int y = r.y0; y < r.y1; ++y)
            std::memset(t->px.data() + (y * kTileSize + r.x0) * 4, 0, size_t(r.x1 - r.x0) * 4);
        markDirtyRect(kOverlayLayerId, key, r.x0, r.y0, r.x1, r.y1);
    }
    overlayTouched_.clear();
    overlayTarget_ = 0;
}

void Document::updatePrediction(float horizonMs) {
    clearPrediction();
    if (!stroke_ || horizonMs <= 0) return;
    // Erasing, masks and alpha-locked painting can't be previewed by an additive overlay.
    if (stroke_->brush.tool == BlendTool::Erase || stroke_->channel == Channel::Mask || stroke_->alphaLock) return;
    const auto& rec = stroke_->recent;
    if (rec.size() < 3) return;
    const InputSample& last = rec.back();
    const InputSample* ref = nullptr;
    for (auto it = rec.rbegin() + 1; it != rec.rend(); ++it) {
        ref = &*it;
        if (last.timeMs - it->timeMs >= 8.0) break;
    }
    const double dt = last.timeMs - ref->timeMs;
    if (dt <= 0.5) return;
    const Vec2 v((last.x - ref->x) / float(dt), (last.y - ref->y) / float(dt));
    Vec2 step = v * horizonMs;
    const float maxDist = std::max(8.0f, stroke_->brush.size * 2.0f);
    const float len = step.length();
    if (len < 0.5f) return;
    if (len > maxDist) step = step * (maxDist / len);

    StrokeSampler ghost = *stroke_->sampler;  // continue from the current stroke state
    ghost.setSink([this](const Dab& d) { applyOverlayDab(d); });
    for (int i = 1; i <= 2; ++i) {
        InputSample s = last;
        s.x = last.x + step.x * (i / 2.0f);
        s.y = last.y + step.y * (i / 2.0f);
        s.timeMs = last.timeMs + horizonMs * (i / 2.0f);
        ghost.add(s);
    }
    ghost.finish();
    overlayTarget_ = overlayTouched_.empty() ? 0 : stroke_->layerId;
}

void Document::endStroke() {
    if (!stroke_) return;
    clearPrediction();
    stroke_->sampler->finish();
    Layer* layer = layerById(stroke_->layerId);
    HistoryEntry entry;
    entry.kind = HistoryEntry::Kind::Tiles;
    entry.layerId = stroke_->layerId;
    entry.channel = stroke_->channel;
    entry.label = stroke_->channel == Channel::Mask ? "Máscara"
                  : stroke_->brush.tool == BlendTool::Erase ? "Borracha" : "Pincel";
    for (auto& kv : stroke_->originals) {
        // Keep layers sparse: an empty colour tile or a fully visible mask tile is dropped.
        TilePtr now = layer->tile(kv.first, stroke_->channel);
        const bool drop = now && (stroke_->channel == Channel::Color ? now->isEmpty() : now->isFull());
        if (drop) {
            layer->exchange(kv.first, nullptr, stroke_->channel);
            markDirty(stroke_->layerId, kv.first, stroke_->channel);
        }
        entry.tiles.emplace_back(kv.first, kv.second);
    }
    stroke_.reset();
    if (!entry.tiles.empty()) history_.push(std::move(entry));
}

void Document::cancelStroke() {
    if (!stroke_) return;
    clearPrediction();
    Layer* layer = layerById(stroke_->layerId);
    for (auto& kv : stroke_->originals) {
        layer->exchange(kv.first, kv.second, stroke_->channel);
        markDirty(stroke_->layerId, kv.first, stroke_->channel);
    }
    stroke_.reset();
}

}  // namespace drouin
