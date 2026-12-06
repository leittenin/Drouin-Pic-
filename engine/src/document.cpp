#include "drouin/document.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <deque>
#include <unordered_map>

namespace drouin {

namespace {

// Dab falloff indexed by squared normalized distance (t^2 in [0,1)), so the inner
// loop needs no sqrt. 1024 steps are far below what 8-bit output can resolve.
struct FalloffLut {
    static constexpr int N = 1024;
    float v[N + 1];
    void build(float hardness) {
        for (int i = 0; i <= N; ++i) v[i] = dabFalloff(std::sqrt(float(i) / N), hardness);
        v[N] = 0;
    }
    float at(float t2) const { return t2 >= 1.0f ? 0.0f : v[int(t2 * N)]; }
};

// 4x4 ordered dither thresholds in (0,1). Used only where coverage is partial, so
// soft and transparent strokes don't band, while solid colour stays exact.
constexpr float kBayer[16] = {
    0.5f / 16, 8.5f / 16, 2.5f / 16, 10.5f / 16, 12.5f / 16, 4.5f / 16, 14.5f / 16, 6.5f / 16,
    3.5f / 16, 11.5f / 16, 1.5f / 16, 9.5f / 16, 15.5f / 16, 7.5f / 16, 13.5f / 16, 5.5f / 16};

// Geometry of one dab, shared by the real stroke and the prediction overlay.
struct DabShape {
    float cx, cy, R, invR2, cs, sn, invRound;
    bool round;
    int x0, y0, x1, y1;  // canvas pixel bbox, clipped, exclusive max
    float flow, cap;

    bool init(const Dab& d, int width, int height) {
        R = d.radius + 0.5f;                         // half a pixel of anti-aliasing
        float roundness = std::clamp(d.roundness, 0.05f, 1.0f);
        roundness = std::max(roundness, std::min(1.0f, 0.7f / R));  // keep >= ~1.4px wide
        round = roundness > 0.999f;
        cs = std::cos(d.angle);
        sn = std::sin(d.angle);
        invRound = 1.0f / roundness;
        invR2 = 1.0f / (R * R);
        cx = d.x;
        cy = d.y;
        const float r2 = R * roundness;
        const float hx = round ? R : std::sqrt(R * cs * R * cs + r2 * sn * r2 * sn);
        const float hy = round ? R : std::sqrt(R * sn * R * sn + r2 * cs * r2 * cs);
        x0 = std::max(0, int(std::floor(cx - hx)));
        y0 = std::max(0, int(std::floor(cy - hy)));
        x1 = std::min(width, int(std::ceil(cx + hx)) + 1);
        y1 = std::min(height, int(std::ceil(cy + hy)) + 1);
        cap = clamp01(d.opacityCap);
        flow = clamp01(d.flow) * (d.radius < 1.0f ? d.radius : 1.0f);
        return x0 < x1 && y0 < y1 && cap > 0 && flow > 0;
    }

    // Normalized squared distance of a pixel centre offset (dx, dy) from the dab centre.
    float t2(float dx, float dy) const {
        if (round) return (dx * dx + dy * dy) * invR2;
        const float u = dx * cs + dy * sn;
        const float v = (-dx * sn + dy * cs) * invRound;
        return (u * u + v * v) * invR2;
    }

    // Horizontal pixel span of a row for round dabs; full bbox otherwise.
    void rowSpan(float dy, int& a, int& b) const {
        a = x0; b = x1;
        if (!round) return;
        const float h2 = R * R - dy * dy;
        if (h2 <= 0) { a = b = x0; return; }
        const float h = std::sqrt(h2);
        a = std::max(x0, int(std::floor(cx - h)));
        b = std::min(x1, int(std::ceil(cx + h)) + 1);
    }
};

inline uint8_t to8(float v, float dither) {
    v += dither;
    return uint8_t(v >= 255.0f ? 255.0f : (v <= 0.0f ? 0.0f : v));
}

}  // namespace

// Per-stroke working state.
//
// `coverage` is a 16-bit alpha buffer per touched tile. Dabs build coverage up to the
// stroke's opacity cap; the visible pixel is then recomputed from the *original* tile
// and the coverage. That is what makes opacity behave like a real stroke property:
// overlapping dabs of one stroke never darken past the chosen opacity.
struct Document::StrokeState {
    BrushParams brush;
    uint32_t layerId = 0;
    FalloffLut lut;
    std::unique_ptr<StrokeSampler> sampler;
    std::unordered_map<TileKey, TilePtr, TileKeyHash> originals;       // before the stroke
    std::unordered_map<TileKey, Tile*, TileKeyHash> working;           // owned by the layer
    std::unordered_map<TileKey, std::unique_ptr<uint16_t[]>, TileKeyHash> coverage;
    std::deque<InputSample> recent;                                    // for prediction
};

Document::Document(int width, int height, Color background)
    : width_(std::max(1, width)), height_(std::max(1, height)), background_(background) {
    addLayer("Camada 1");
}

Document::~Document() = default;

Layer* Document::activeLayer() {
    return layers_.empty() ? nullptr : layers_[activeIndex_].get();
}

Layer* Document::layerById(uint32_t id) {
    if (id == kOverlayLayerId) return &overlay_;
    for (auto& l : layers_)
        if (l->id() == id) return l.get();
    return nullptr;
}

Layer& Document::addLayer(const std::string& name) {
    layers_.push_back(std::make_unique<Layer>(nextLayerId_++, name));
    activeIndex_ = layers_.size() - 1;
    return *layers_.back();
}

void Document::beginStroke(const BrushParams& brush) {
    if (stroke_) endStroke();
    Layer* layer = activeLayer();
    if (!layer) return;
    stroke_ = std::make_unique<StrokeState>();
    stroke_->brush = brush;
    stroke_->layerId = layer->id();
    stroke_->lut.build(brush.hardness);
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
        TilePtr old = layer->tile(k);
        auto fresh = old ? std::make_shared<Tile>(*old) : std::make_shared<Tile>();
        Tile* raw = fresh.get();
        layer->exchange(k, std::move(fresh));
        st.originals.emplace(k, old);
        it = st.working.emplace(k, raw).first;
        auto cov = std::make_unique<uint16_t[]>(kTilePixels);
        std::memset(cov.get(), 0, kTilePixels * sizeof(uint16_t));
        st.coverage.emplace(k, std::move(cov));
    }
    const TilePtr& orig = st.originals[k];
    *original = orig ? orig->px.data() : nullptr;
    *coverage = st.coverage[k].get();
    return it->second->px.data();
}

void Document::applyDab(const Dab& d) {
    DabShape sh;
    if (!sh.init(d, width_, height_)) return;
    const BrushParams& b = stroke_->brush;
    const FalloffLut& lut = stroke_->lut;
    const bool erase = b.tool == BlendTool::Erase;
    const float cr = clamp01(b.color.r) * 255.0f;
    const float cg = clamp01(b.color.g) * 255.0f;
    const float cb = clamp01(b.color.b) * 255.0f;
    const float cap = sh.cap;
    const uint32_t lid = stroke_->layerId;

    for (int ty = sh.y0 / kTileSize; ty <= (sh.y1 - 1) / kTileSize; ++ty) {
        for (int tx = sh.x0 / kTileSize; tx <= (sh.x1 - 1) / kTileSize; ++tx) {
            const TileKey key{tx, ty};
            const int ox = tx * kTileSize, oy = ty * kTileSize;
            const int gy0 = std::max(sh.y0, oy), gy1 = std::min(sh.y1, oy + kTileSize);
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
                    const float m = lut.at(sh.t2((gx + 0.5f) - sh.cx, dy)) * sh.flow;
                    if (m <= 0) continue;
                    if (!dst) dst = strokeTile(key, &orig, &cov);  // allocate on first real hit
                    const int lx = gx - ox;
                    const int i = ly * kTileSize + lx;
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
                    if (erase) {
                        p[3] = to8(o3 * inv, dth);
                        p[0] = std::min(p[3], to8(o0 * inv, dth));
                        p[1] = std::min(p[3], to8(o1 * inv, dth));
                        p[2] = std::min(p[3], to8(o2 * inv, dth));
                    } else {
                        p[3] = to8(255.0f * c + o3 * inv, dth);
                        p[0] = std::min(p[3], to8(cr * c + o0 * inv, dth));
                        p[1] = std::min(p[3], to8(cg * c + o1 * inv, dth));
                        p[2] = std::min(p[3], to8(cb * c + o2 * inv, dth));
                    }
                }
            }
            if (rx0 < rx1) markDirtyRect(lid, key, rx0, ry0, rx1, ry1);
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
                    const float m = stroke_->lut.at(sh.t2((gx + 0.5f) - sh.cx, dy)) * sh.flow * sh.cap;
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
    if (!stroke_ || horizonMs <= 0 || stroke_->brush.tool == BlendTool::Erase) return;
    const auto& rec = stroke_->recent;
    if (rec.size() < 3) return;
    // Velocity over the last ~8+ ms (single-sample deltas are too noisy).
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
    entry.layerId = stroke_->layerId;
    entry.label = stroke_->brush.tool == BlendTool::Erase ? "Borracha" : "Pincel";
    for (auto& kv : stroke_->originals) {
        // Keep the layer sparse: a tile erased to nothing is dropped.
        TilePtr now = layer->tile(kv.first);
        if (now && now->isEmpty()) {
            layer->exchange(kv.first, nullptr);
            markDirty(stroke_->layerId, kv.first);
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
        layer->exchange(kv.first, kv.second);
        markDirty(stroke_->layerId, kv.first);
    }
    stroke_.reset();
}

void swapEntryTiles(Document& doc, HistoryEntry& e, Layer* layer) {
    for (auto& kv : e.tiles) {
        kv.second = layer->exchange(kv.first, kv.second);
        doc.markDirty(e.layerId, kv.first);
    }
}

bool Document::undo() {
    if (stroke_) endStroke();
    if (!history_.canUndo()) return false;
    HistoryEntry e = history_.popUndo();
    if (Layer* layer = layerById(e.layerId)) swapEntryTiles(*this, e, layer);
    history_.pushRedo(std::move(e));
    return true;
}

bool Document::redo() {
    if (stroke_) endStroke();
    if (!history_.canRedo()) return false;
    HistoryEntry e = history_.popRedo();
    if (Layer* layer = layerById(e.layerId)) swapEntryTiles(*this, e, layer);
    history_.pushUndoKeepRedo(std::move(e));
    return true;
}

std::vector<DirtyTile> Document::takeDirtyTiles() {
    std::vector<DirtyTile> out;
    out.reserve(dirty_.size());
    for (auto& [k, r] : dirty_) out.push_back({k.layerId, k.key, r});
    dirty_.clear();
    return out;
}

void Document::markAllDirty() {
    for (auto& l : layers_)
        for (auto& kv : l->tiles()) markDirty(l->id(), kv.first);
    for (auto& kv : overlay_.tiles()) markDirty(kOverlayLayerId, kv.first);
}

DocumentSnapshot Document::snapshot() const {
    DocumentSnapshot s;
    s.width = width_;
    s.height = height_;
    s.background = background_;
    s.activeLayerId = layers_.empty() ? 0 : layers_[activeIndex_]->id();
    for (auto& l : layers_) {
        DocumentSnapshot::LayerData ld{l->id(), l->name(), l->opacity(), l->visible(), {}};
        ld.tiles.reserve(l->tileCount());
        // During a stroke, tiles being painted are still changing: save their
        // pre-stroke version instead, so a save never interrupts or tears a stroke.
        const bool inStroke = stroke_ && stroke_->layerId == l->id();
        for (auto& kv : l->tiles()) {
            if (inStroke) {
                auto it = stroke_->originals.find(kv.first);
                if (it != stroke_->originals.end()) {
                    if (it->second) ld.tiles.emplace_back(kv.first, it->second);
                    continue;
                }
            }
            ld.tiles.emplace_back(kv.first, kv.second);
        }
        s.layers.push_back(std::move(ld));
    }
    return s;
}

std::unique_ptr<Document> Document::fromSnapshot(const DocumentSnapshot& s) {
    auto doc = std::make_unique<Document>(s.width, s.height, s.background);
    doc->layers_.clear();
    doc->activeIndex_ = 0;
    uint32_t maxId = 0;
    for (auto& ld : s.layers) {
        auto layer = std::make_unique<Layer>(ld.id, ld.name);
        layer->setOpacity(ld.opacity);
        layer->setVisible(ld.visible);
        for (auto& kv : ld.tiles)
            if (kv.second) layer->exchange(kv.first, kv.second);
        if (ld.id == s.activeLayerId) doc->activeIndex_ = doc->layers_.size();
        maxId = std::max(maxId, ld.id);
        doc->layers_.push_back(std::move(layer));
    }
    if (doc->layers_.empty()) doc->addLayer("Camada 1");
    doc->nextLayerId_ = maxId + 1;
    doc->markAllDirty();
    return doc;
}

Color Document::samplePixel(int x, int y) const {
    float r = background_.r, g = background_.g, b = background_.b, a = background_.a;
    r *= a; g *= a; b *= a;  // work premultiplied
    if (x >= 0 && y >= 0 && x < width_ && y < height_) {
        const TileKey k{x / kTileSize, y / kTileSize};
        const int i = ((y % kTileSize) * kTileSize + (x % kTileSize)) * 4;
        for (auto& l : layers_) {
            if (!l->visible()) continue;
            TilePtr t = l->tile(k);
            if (!t) continue;
            const float op = l->opacity();
            const float sa = t->px[i + 3] / 255.0f * op;
            r = t->px[i + 0] / 255.0f * op + r * (1 - sa);
            g = t->px[i + 1] / 255.0f * op + g * (1 - sa);
            b = t->px[i + 2] / 255.0f * op + b * (1 - sa);
            a = sa + a * (1 - sa);
        }
    }
    if (a > 0) { r /= a; g /= a; b /= a; }
    return {r, g, b, a};
}

}  // namespace drouin
