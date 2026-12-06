#include "drouin/document.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace drouin {

// Per-stroke working state.
//
// `coverage` is a 16-bit alpha buffer per touched tile. Dabs build coverage up to the
// stroke's opacity cap; the visible pixel is then recomputed from the *original* tile
// and the coverage. That is what makes opacity behave like a real stroke property:
// overlapping dabs of one stroke never darken past the chosen opacity.
struct Document::StrokeState {
    BrushParams brush;
    uint32_t layerId = 0;
    std::unique_ptr<StrokeSampler> sampler;
    std::unordered_map<TileKey, TilePtr, TileKeyHash> originals;       // before the stroke
    std::unordered_map<TileKey, Tile*, TileKeyHash> working;           // owned by the layer
    std::unordered_map<TileKey, std::unique_ptr<uint16_t[]>, TileKeyHash> coverage;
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
    stroke_->sampler = std::make_unique<StrokeSampler>(brush, [this](const Dab& d) { applyDab(d); });
}

void Document::strokeInput(const InputSample& s) {
    if (stroke_) stroke_->sampler->add(s);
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
    const float R = d.radius + 0.5f;  // half a pixel of anti-aliasing
    const int x0 = std::max(0, int(std::floor(d.x - R)));
    const int y0 = std::max(0, int(std::floor(d.y - R)));
    const int x1 = std::min(width_, int(std::ceil(d.x + R)) + 1);
    const int y1 = std::min(height_, int(std::ceil(d.y + R)) + 1);
    if (x0 >= x1 || y0 >= y1) return;

    const BrushParams& b = stroke_->brush;
    const float cap = clamp01(d.opacityCap);
    if (cap <= 0) return;
    const float flow = clamp01(d.flow) * (d.radius < 1.0f ? d.radius : 1.0f);
    const float invR = 1.0f / R;
    const bool erase = b.tool == BlendTool::Erase;
    const float cr = clamp01(b.color.r) * 255.0f;
    const float cg = clamp01(b.color.g) * 255.0f;
    const float cb = clamp01(b.color.b) * 255.0f;

    for (int ty = y0 / kTileSize; ty <= (y1 - 1) / kTileSize; ++ty) {
        for (int tx = x0 / kTileSize; tx <= (x1 - 1) / kTileSize; ++tx) {
            const TileKey key{tx, ty};
            const uint8_t* orig = nullptr;
            uint16_t* cov = nullptr;
            uint8_t* dst = strokeTile(key, &orig, &cov);
            const int ox = tx * kTileSize, oy = ty * kTileSize;
            const int lx0 = std::max(x0, ox) - ox, lx1 = std::min(x1, ox + kTileSize) - ox;
            const int ly0 = std::max(y0, oy) - oy, ly1 = std::min(y1, oy + kTileSize) - oy;
            bool touched = false;
            for (int ly = ly0; ly < ly1; ++ly) {
                const float dy = (oy + ly + 0.5f) - d.y;
                for (int lx = lx0; lx < lx1; ++lx) {
                    const float dx = (ox + lx + 0.5f) - d.x;
                    const float dist2 = dx * dx + dy * dy;
                    if (dist2 >= R * R) continue;
                    const float m = dabFalloff(std::sqrt(dist2) * invR, b.hardness) * flow;
                    if (m <= 0) continue;
                    const int i = ly * kTileSize + lx;
                    float c = cov[i] * (1.0f / 65535.0f);
                    if (c >= cap) continue;
                    c += (cap - c) * m;
                    cov[i] = uint16_t(std::lround(c * 65535.0f));
                    touched = true;

                    uint8_t* p = dst + i * 4;
                    const float inv = 1.0f - c;
                    const float o0 = orig ? orig[i * 4 + 0] : 0.0f;
                    const float o1 = orig ? orig[i * 4 + 1] : 0.0f;
                    const float o2 = orig ? orig[i * 4 + 2] : 0.0f;
                    const float o3 = orig ? orig[i * 4 + 3] : 0.0f;
                    if (erase) {
                        p[0] = uint8_t(o0 * inv + 0.5f);
                        p[1] = uint8_t(o1 * inv + 0.5f);
                        p[2] = uint8_t(o2 * inv + 0.5f);
                        p[3] = uint8_t(o3 * inv + 0.5f);
                    } else {
                        p[0] = uint8_t(std::min(255.0f, cr * c + o0 * inv + 0.5f));
                        p[1] = uint8_t(std::min(255.0f, cg * c + o1 * inv + 0.5f));
                        p[2] = uint8_t(std::min(255.0f, cb * c + o2 * inv + 0.5f));
                        p[3] = uint8_t(std::min(255.0f, 255.0f * c + o3 * inv + 0.5f));
                    }
                }
            }
            if (touched) markDirty(stroke_->layerId, key);
        }
    }
}

void Document::endStroke() {
    if (!stroke_) return;
    stroke_->sampler->finish();
    Layer* layer = layerById(stroke_->layerId);
    HistoryEntry entry;
    entry.layerId = stroke_->layerId;
    entry.label = stroke_->brush.tool == BlendTool::Erase ? "Borracha" : "Pincel";
    for (auto& kv : stroke_->originals) {
        // Keep the layer sparse: a tile erased to nothing is dropped.
        TilePtr now = layer->tile(kv.first);
        if (now && now->isEmpty()) layer->exchange(kv.first, nullptr);
        entry.tiles.emplace_back(kv.first, kv.second);
    }
    stroke_.reset();
    if (!entry.tiles.empty()) history_.push(std::move(entry));
}

void Document::cancelStroke() {
    if (!stroke_) return;
    Layer* layer = layerById(stroke_->layerId);
    for (auto& kv : stroke_->originals) {
        layer->exchange(kv.first, kv.second);
        markDirty(stroke_->layerId, kv.first);
    }
    stroke_.reset();
}

static void swapEntry(Document& doc, HistoryEntry& e, Layer* layer,
                      std::unordered_set<DirtyTile, DirtyTileHash>& dirty) {
    (void)doc;
    for (auto& kv : e.tiles) {
        kv.second = layer->exchange(kv.first, kv.second);
        dirty.insert({e.layerId, kv.first});
    }
}

bool Document::undo() {
    if (stroke_) endStroke();
    if (!history_.canUndo()) return false;
    HistoryEntry e = history_.popUndo();
    if (Layer* layer = layerById(e.layerId)) swapEntry(*this, e, layer, dirty_);
    history_.pushRedo(std::move(e));
    return true;
}

bool Document::redo() {
    if (stroke_) endStroke();
    if (!history_.canRedo()) return false;
    HistoryEntry e = history_.popRedo();
    if (Layer* layer = layerById(e.layerId)) swapEntry(*this, e, layer, dirty_);
    history_.pushUndoKeepRedo(std::move(e));
    return true;
}

std::vector<DirtyTile> Document::takeDirtyTiles() {
    std::vector<DirtyTile> out(dirty_.begin(), dirty_.end());
    dirty_.clear();
    return out;
}

void Document::markAllDirty() {
    for (auto& l : layers_)
        for (auto& kv : l->tiles()) markDirty(l->id(), kv.first);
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
    // work premultiplied
    r *= a; g *= a; b *= a;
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
