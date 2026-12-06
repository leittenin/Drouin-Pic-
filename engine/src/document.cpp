// Document core: layers, structural edits, history, snapshots.
#include "document_internal.h"

#include <cstring>
#include <unordered_set>

namespace drouin {

Affine Affine::inverse() const {
    const float det = a * d - b * c;
    if (std::fabs(det) < 1e-12f) return {};
    const float id = 1.0f / det;
    Affine r;
    r.a = d * id;
    r.b = -b * id;
    r.c = -c * id;
    r.d = a * id;
    r.tx = -(r.a * tx + r.c * ty);
    r.ty = -(r.b * tx + r.d * ty);
    return r;
}

uint8_t Selection::value(int x, int y) const {
    if (!active) return 255;
    auto it = tiles.find({x / kTileSize, y / kTileSize});
    uint8_t v = 0;
    if (it != tiles.end()) v = it->second->px[((y % kTileSize) * kTileSize + (x % kTileSize)) * 4 + 3];
    return inverted ? uint8_t(255 - v) : v;
}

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
    if (id == kFloatingLayerId) return &floating_;
    for (auto& l : layers_)
        if (l->id() == id) return l.get();
    return nullptr;
}

const Layer* Document::layerById(uint32_t id) const {
    return const_cast<Document*>(this)->layerById(id);
}

int Document::layerIndex(uint32_t id) const {
    for (size_t i = 0; i < layers_.size(); ++i)
        if (layers_[i]->id() == id) return int(i);
    return -1;
}

Layer& Document::addLayer(const std::string& name) {
    layers_.push_back(std::make_unique<Layer>(nextLayerId_++, name));
    activeIndex_ = layers_.size() - 1;
    ++structureVersion_;
    return *layers_.back();
}

Channel Document::paintTarget() const {
    if (layers_.empty()) return Channel::Color;
    return (paintTarget_ == Channel::Mask && layers_[activeIndex_]->hasMask()) ? Channel::Mask : Channel::Color;
}

// ---------------------------------------------------------------- state & history

std::shared_ptr<DocState> Document::captureState() const {
    auto s = std::make_shared<DocState>();
    s->layers.reserve(layers_.size());
    for (auto& l : layers_) s->layers.push_back(*l);
    s->activeIndex = activeIndex_;
    s->nextLayerId = nextLayerId_;
    s->selection = sel_;
    return s;
}

void Document::markLayerDirty(const Layer& l) {
    for (auto& kv : l.tiles(Channel::Color)) markDirty(l.id(), kv.first, Channel::Color);
    for (auto& kv : l.tiles(Channel::Mask)) markDirty(l.id(), kv.first, Channel::Mask);
}

// Marks tiles whose pointers differ between oldState and the current layers.
void Document::markDiff(const DocState& oldState) {
    std::unordered_map<uint32_t, const Layer*> old;
    for (auto& l : oldState.layers) old[l.id()] = &l;
    for (auto& cur : layers_) {
        auto it = old.find(cur->id());
        if (it == old.end()) { markLayerDirty(*cur); continue; }
        for (Channel ch : {Channel::Color, Channel::Mask}) {
            const TileMap& a = it->second->tiles(ch);
            const TileMap& b = cur->tiles(ch);
            for (auto& kv : b) {
                auto o = a.find(kv.first);
                if (o == a.end() || o->second != kv.second) markDirty(cur->id(), kv.first, ch);
            }
            for (auto& kv : a)
                if (!b.count(kv.first)) markDirty(cur->id(), kv.first, ch);
        }
    }
    ++structureVersion_;
}

void Document::restoreState(DocState& s) {
    DocState current;
    current.layers.reserve(layers_.size());
    for (auto& l : layers_) current.layers.push_back(std::move(*l));
    current.activeIndex = activeIndex_;
    current.nextLayerId = nextLayerId_;
    current.selection = std::move(sel_);

    layers_.clear();
    for (auto& l : s.layers) layers_.push_back(std::make_unique<Layer>(std::move(l)));
    activeIndex_ = std::min(s.activeIndex, layers_.empty() ? size_t(0) : layers_.size() - 1);
    nextLayerId_ = s.nextLayerId;
    sel_ = std::move(s.selection);
    ++selectionVersion_;

    s = std::move(current);
    markDiff(s);
}

void Document::pushState(std::shared_ptr<DocState> before, const std::string& label, const std::string& coalesce) {
    HistoryEntry e;
    e.kind = HistoryEntry::Kind::State;
    e.state = std::move(before);
    e.label = label;
    e.coalesceKey = coalesce;
    history_.push(std::move(e));
}

void swapEntryTiles(Document& doc, HistoryEntry& e, Layer* layer) {
    for (auto& kv : e.tiles) {
        kv.second = layer->exchange(kv.first, kv.second, e.channel);
        doc.markDirty(e.layerId, kv.first, e.channel);
    }
}

bool Document::undo() {
    if (stroke_) endStroke();
    if (xform_) { cancelTransform(); return true; }
    if (!history_.canUndo()) return false;
    HistoryEntry e = history_.popUndo();
    if (e.kind == HistoryEntry::Kind::State) restoreState(*e.state);
    else if (Layer* layer = layerById(e.layerId)) swapEntryTiles(*this, e, layer);
    history_.pushRedo(std::move(e));
    return true;
}

bool Document::redo() {
    if (stroke_) endStroke();
    if (xform_) return false;
    if (!history_.canRedo()) return false;
    HistoryEntry e = history_.popRedo();
    if (e.kind == HistoryEntry::Kind::State) restoreState(*e.state);
    else if (Layer* layer = layerById(e.layerId)) swapEntryTiles(*this, e, layer);
    history_.pushUndoKeepRedo(std::move(e));
    return true;
}

// ---------------------------------------------------------------- layer edits

void Document::setActiveLayer(uint32_t id) {
    const int i = layerIndex(id);
    if (i >= 0 && !stroke_ && !xform_) activeIndex_ = size_t(i);
}

uint32_t Document::newLayer() {
    if (layers_.size() >= kMaxLayers || stroke_ || xform_) return 0;
    auto before = captureState();
    const uint32_t newId = nextLayerId_++;
    auto layer = std::make_unique<Layer>(newId, "Camada " + std::to_string(newId));
    const uint32_t id = layer->id();
    layers_.insert(layers_.begin() + long(activeIndex_) + 1, std::move(layer));
    ++activeIndex_;
    ++structureVersion_;
    pushState(before, "Nova camada");
    return id;
}

bool Document::deleteLayer(uint32_t id) {
    const int i = layerIndex(id);
    if (i < 0 || layers_.size() <= 1 || stroke_ || xform_) return false;
    auto before = captureState();
    layers_.erase(layers_.begin() + i);
    // Deleting the active layer selects the one below it (or the new bottom).
    if (int(activeIndex_) > i || (int(activeIndex_) == i && i > 0)) --activeIndex_;
    activeIndex_ = std::min(activeIndex_, layers_.size() - 1);
    // A layer that now sits at the bottom can't be clipped.
    if (layers_[0]->clipped()) layers_[0]->setClipped(false);
    ++structureVersion_;
    pushState(before, "Excluir camada");
    return true;
}

uint32_t Document::duplicateLayer(uint32_t id) {
    const int i = layerIndex(id);
    if (i < 0 || layers_.size() >= kMaxLayers || stroke_ || xform_) return 0;
    auto before = captureState();
    Layer copy = *layers_[i];  // shares tiles: no pixels are copied
    Layer dup(nextLayerId_++, layers_[i]->name() + " cópia");
    dup.setOpacity(copy.opacity());
    dup.setVisible(copy.visible());
    dup.setBlend(copy.blend());
    dup.setAlphaLocked(copy.alphaLocked());
    dup.setClipped(copy.clipped());
    dup.setHasMask(copy.hasMask());
    for (auto& kv : copy.tiles(Channel::Color)) dup.exchange(kv.first, kv.second, Channel::Color);
    for (auto& kv : copy.tiles(Channel::Mask)) dup.exchange(kv.first, kv.second, Channel::Mask);
    const uint32_t newId = dup.id();
    layers_.insert(layers_.begin() + i + 1, std::make_unique<Layer>(std::move(dup)));
    activeIndex_ = size_t(i + 1);
    markLayerDirty(*layers_[i + 1]);
    ++structureVersion_;
    pushState(before, "Duplicar camada");
    return newId;
}

bool Document::moveLayer(uint32_t id, int toIndex) {
    const int i = layerIndex(id);
    toIndex = std::clamp(toIndex, 0, int(layers_.size()) - 1);
    if (i < 0 || i == toIndex || stroke_ || xform_) return false;
    auto before = captureState();
    const uint32_t activeId = activeLayerId();
    auto layer = std::move(layers_[i]);
    layers_.erase(layers_.begin() + i);
    layers_.insert(layers_.begin() + toIndex, std::move(layer));
    if (layers_[0]->clipped()) layers_[0]->setClipped(false);  // nothing below to clip to
    activeIndex_ = size_t(layerIndex(activeId));
    ++structureVersion_;
    pushState(before, "Mover camada");
    return true;
}

bool Document::clearLayer(uint32_t id) {
    Layer* l = layerById(id);
    if (!l || layerIndex(id) < 0 || stroke_ || xform_ || l->tileCount() == 0) return false;
    auto before = captureState();
    markLayerDirty(*l);
    l->clearPixels();
    pushState(before, "Limpar camada");
    return true;
}

void Document::setLayerName(uint32_t id, const std::string& name) {
    Layer* l = layerById(id);
    if (!l || layerIndex(id) < 0 || l->name() == name) return;
    auto before = captureState();
    l->setName(name);
    pushState(before, "Renomear camada");
}

void Document::setLayerOpacity(uint32_t id, float o) {
    Layer* l = layerById(id);
    if (!l || layerIndex(id) < 0 || l->opacity() == clamp01(o)) return;
    auto before = captureState();
    l->setOpacity(o);
    pushState(before, "Opacidade", "opacity:" + std::to_string(id));
}

void Document::setLayerVisible(uint32_t id, bool v) {
    Layer* l = layerById(id);
    if (!l || layerIndex(id) < 0 || l->visible() == v) return;
    auto before = captureState();
    l->setVisible(v);
    pushState(before, v ? "Mostrar camada" : "Ocultar camada");
}

void Document::setLayerBlend(uint32_t id, BlendMode m) {
    Layer* l = layerById(id);
    if (!l || layerIndex(id) < 0 || l->blend() == m) return;
    auto before = captureState();
    l->setBlend(m);
    pushState(before, "Modo de mesclagem");
}

void Document::setLayerAlphaLock(uint32_t id, bool v) {
    Layer* l = layerById(id);
    if (!l || layerIndex(id) < 0 || l->alphaLocked() == v) return;
    auto before = captureState();
    l->setAlphaLocked(v);
    pushState(before, "Bloquear transparência");
}

void Document::setLayerClipped(uint32_t id, bool v) {
    Layer* l = layerById(id);
    const int i = layerIndex(id);
    if (!l || i < 0 || l->clipped() == v) return;
    if (v && i == 0) return;  // the bottom layer has nothing to clip to
    auto before = captureState();
    l->setClipped(v);
    pushState(before, "Máscara de recorte");
}

bool Document::addMask(uint32_t id) {
    Layer* l = layerById(id);
    if (!l || layerIndex(id) < 0 || l->hasMask() || stroke_ || xform_) return false;
    auto before = captureState();
    l->setHasMask(true);  // empty mask = fully visible
    ++structureVersion_;
    pushState(before, "Adicionar máscara");
    return true;
}

bool Document::deleteMask(uint32_t id) {
    Layer* l = layerById(id);
    if (!l || layerIndex(id) < 0 || !l->hasMask() || stroke_ || xform_) return false;
    auto before = captureState();
    for (auto& kv : l->tiles(Channel::Mask)) markDirty(id, kv.first, Channel::Mask);
    l->setHasMask(false);
    ++structureVersion_;
    pushState(before, "Excluir máscara");
    return true;
}

bool Document::applyMask(uint32_t id) {
    Layer* l = layerById(id);
    if (!l || layerIndex(id) < 0 || !l->hasMask() || stroke_ || xform_) return false;
    auto before = captureState();
    std::vector<TileKey> keys;
    for (auto& kv : l->tiles(Channel::Color)) keys.push_back(kv.first);
    for (const TileKey& k : keys) {
        TilePtr m = l->tile(k, Channel::Mask);
        if (!m) continue;  // fully visible
        auto t = std::make_shared<Tile>(*l->tile(k));
        for (int i = 0; i < kTilePixels; ++i) {
            const int mv = m->px[i * 4 + 3];
            for (int c = 0; c < 4; ++c) t->px[i * 4 + c] = uint8_t((t->px[i * 4 + c] * mv + 127) / 255);
        }
        l->exchange(k, t->isEmpty() ? nullptr : t);
        markDirty(id, k);
    }
    for (auto& kv : l->tiles(Channel::Mask)) markDirty(id, kv.first, Channel::Mask);
    l->setHasMask(false);
    ++structureVersion_;
    pushState(before, "Aplicar máscara");
    return true;
}

uint32_t Document::importImage(const uint8_t* rgba, int w, int h, int x0, int y0, const std::string& name) {
    if (layers_.size() >= kMaxLayers || stroke_ || xform_ || w <= 0 || h <= 0) return 0;
    auto before = captureState();
    auto layer = std::make_unique<Layer>(nextLayerId_++, name);
    const int cx0 = std::max(0, x0), cy0 = std::max(0, y0);
    const int cx1 = std::min(width_, x0 + w), cy1 = std::min(height_, y0 + h);
    for (int ty = cy0 / kTileSize; cy1 > cy0 && ty <= (cy1 - 1) / kTileSize; ++ty) {
        for (int tx = cx0 / kTileSize; cx1 > cx0 && tx <= (cx1 - 1) / kTileSize; ++tx) {
            auto t = std::make_shared<Tile>();
            const int ox = tx * kTileSize, oy = ty * kTileSize;
            for (int gy = std::max(cy0, oy); gy < std::min(cy1, oy + kTileSize); ++gy) {
                for (int gx = std::max(cx0, ox); gx < std::min(cx1, ox + kTileSize); ++gx) {
                    const uint8_t* s = rgba + (size_t(gy - y0) * w + (gx - x0)) * 4;
                    uint8_t* d = &t->px[((gy - oy) * kTileSize + (gx - ox)) * 4];
                    const int a = s[3];
                    d[0] = uint8_t((s[0] * a + 127) / 255);
                    d[1] = uint8_t((s[1] * a + 127) / 255);
                    d[2] = uint8_t((s[2] * a + 127) / 255);
                    d[3] = uint8_t(a);
                }
            }
            if (!t->isEmpty()) layer->exchange({tx, ty}, t);
        }
    }
    const uint32_t id = layer->id();
    markLayerDirty(*layer);
    layers_.insert(layers_.begin() + long(activeIndex_) + 1, std::move(layer));
    ++activeIndex_;
    ++structureVersion_;
    pushState(before, "Importar imagem");
    return id;
}

std::vector<uint32_t> Document::thumbnail(uint32_t layerId, int maxSize, int* outW, int* outH) const {
    const Layer* l = layerById(layerId);
    const float scale = float(maxSize) / float(std::max(width_, height_));
    const int w = std::max(1, int(width_ * scale)), h = std::max(1, int(height_ * scale));
    *outW = w;
    *outH = h;
    std::vector<uint32_t> out(size_t(w) * h, 0);
    if (!l) return out;
    for (int y = 0; y < h; ++y) {
        const int sy = std::min(height_ - 1, int((y + 0.5f) / scale));
        for (int x = 0; x < w; ++x) {
            const int sx = std::min(width_ - 1, int((x + 0.5f) / scale));
            TilePtr t = l->tile({sx / kTileSize, sy / kTileSize});
            if (!t) continue;
            const uint8_t* p = &t->px[((sy % kTileSize) * kTileSize + (sx % kTileSize)) * 4];
            const int a = p[3];
            if (!a) continue;
            const int r = std::min(255, p[0] * 255 / a), g = std::min(255, p[1] * 255 / a), b = std::min(255, p[2] * 255 / a);
            out[size_t(y) * w + x] = (uint32_t(a) << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
        }
    }
    return out;
}

// ---------------------------------------------------------------- render support

std::vector<DirtyTile> Document::takeDirtyTiles() {
    std::vector<DirtyTile> out;
    out.reserve(dirty_.size());
    for (auto& [k, r] : dirty_) out.push_back({k.layerId, k.key, r, k.ch});
    dirty_.clear();
    return out;
}

void Document::markAllDirty() {
    for (auto& l : layers_) markLayerDirty(*l);
    for (auto& kv : overlay_.tiles()) markDirty(kOverlayLayerId, kv.first);
    for (auto& kv : floating_.tiles()) markDirty(kFloatingLayerId, kv.first);
}

// ---------------------------------------------------------------- snapshots

DocumentSnapshot Document::snapshot() const {
    DocumentSnapshot s;
    s.width = width_;
    s.height = height_;
    s.background = background_;
    s.activeLayerId = activeLayerId();
    // While transforming, save the state from before the transform began.
    std::vector<const Layer*> src;
    if (xform_) for (auto& l : xform_->before->layers) src.push_back(&l);
    else for (auto& l : layers_) src.push_back(l.get());
    for (const Layer* l : src) {
        DocumentSnapshot::LayerData ld;
        ld.id = l->id();
        ld.name = l->name();
        ld.opacity = l->opacity();
        ld.visible = l->visible();
        ld.blend = l->blend();
        ld.alphaLock = l->alphaLocked();
        ld.clipped = l->clipped();
        ld.hasMask = l->hasMask();
        // During a stroke, tiles being painted are still changing: save their
        // pre-stroke version instead, so a save never interrupts or tears a stroke.
        for (Channel ch : {Channel::Color, Channel::Mask}) {
            auto& outTiles = ch == Channel::Color ? ld.tiles : ld.mask;
            const bool inStroke = stroke_ && stroke_->layerId == l->id() && stroke_->channel == ch;
            for (auto& kv : l->tiles(ch)) {
                if (inStroke) {
                    auto it = stroke_->originals.find(kv.first);
                    if (it != stroke_->originals.end()) {
                        if (it->second) outTiles.emplace_back(kv.first, it->second);
                        continue;
                    }
                }
                outTiles.emplace_back(kv.first, kv.second);
            }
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
        layer->setBlend(ld.blend);
        layer->setAlphaLocked(ld.alphaLock);
        layer->setClipped(ld.clipped && !doc->layers_.empty());
        layer->setHasMask(ld.hasMask);
        for (auto& kv : ld.tiles)
            if (kv.second) layer->exchange(kv.first, kv.second, Channel::Color);
        if (ld.hasMask)
            for (auto& kv : ld.mask)
                if (kv.second) layer->exchange(kv.first, kv.second, Channel::Mask);
        if (ld.id == s.activeLayerId) doc->activeIndex_ = doc->layers_.size();
        maxId = std::max(maxId, ld.id);
        doc->layers_.push_back(std::move(layer));
    }
    if (doc->layers_.empty()) doc->addLayer("Camada 1");
    doc->nextLayerId_ = maxId + 1;
    doc->markAllDirty();
    return doc;
}

}  // namespace drouin
