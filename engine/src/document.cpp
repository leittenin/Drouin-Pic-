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
    ++layoutGen_;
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
    if (liquify_) { cancelLiquify(); return true; }
    if (!history_.canUndo()) return false;
    HistoryEntry e = history_.popUndo();
    if (e.kind == HistoryEntry::Kind::State) restoreState(*e.state);
    else if (Layer* layer = layerById(e.layerId)) swapEntryTiles(*this, e, layer);
    history_.pushRedo(std::move(e));
    ++layoutGen_;
    return true;
}

bool Document::redo() {
    if (stroke_) endStroke();
    if (xform_ || liquify_) return false;
    if (!history_.canRedo()) return false;
    HistoryEntry e = history_.popRedo();
    if (e.kind == HistoryEntry::Kind::State) restoreState(*e.state);
    else if (Layer* layer = layerById(e.layerId)) swapEntryTiles(*this, e, layer);
    history_.pushUndoKeepRedo(std::move(e));
    ++layoutGen_;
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
    layer->setParent(layers_[activeIndex_]->parent());
    const uint32_t id = layer->id();
    layers_.insert(layers_.begin() + long(activeIndex_) + 1, std::move(layer));
    ++activeIndex_;
    ++structureVersion_;
    pushState(before, "Nova camada");
    return id;
}

bool Document::deleteLayer(uint32_t id) {
    const int i = layerIndex(id);
    if (i < 0 || stroke_ || xform_ || liquify_) return false;
    const int s = subtreeStart(i);  // a group goes with everything inside it
    int plainLeft = 0;
    for (int j = 0; j < int(layers_.size()); ++j)
        if ((j < s || j > i) && !layers_[j]->isGroup()) ++plainLeft;
    if (plainLeft == 0) return false;  // always keep at least one paintable layer
    auto before = captureState();
    const uint32_t activeId = activeLayerId();
    layers_.erase(layers_.begin() + s, layers_.begin() + i + 1);
    const int a = layerIndex(activeId);
    if (a >= 0) activeIndex_ = size_t(a);
    else activeIndex_ = size_t(std::max(0, std::min(s, int(layers_.size())) - 1));  // the item below
    activeIndex_ = std::min(activeIndex_, layers_.size() - 1);
    // A layer that now sits at the bottom can't be clipped.
    if (layers_[0]->clipped()) layers_[0]->setClipped(false);
    ++structureVersion_;
    pushState(before, "Excluir camada");
    return true;
}

uint32_t Document::duplicateLayer(uint32_t id) {
    const int i = layerIndex(id);
    if (i < 0 || stroke_ || xform_ || liquify_) return 0;
    const int s = subtreeStart(i);
    if (layers_.size() + size_t(i - s + 1) > kMaxLayers) return 0;
    auto before = captureState();
    // Copy the whole block with fresh ids; tiles are shared, no pixels are copied.
    std::unordered_map<uint32_t, uint32_t> remap;
    std::vector<std::unique_ptr<Layer>> block;
    for (int j = s; j <= i; ++j) {
        const Layer& src = *layers_[j];
        auto dup = std::make_unique<Layer>(nextLayerId_++, j == i ? src.name() + " cópia" : src.name());
        remap[src.id()] = dup->id();
        dup->setOpacity(src.opacity());
        dup->setVisible(src.visible());
        dup->setBlend(src.blend());
        dup->setAlphaLocked(src.alphaLocked());
        dup->setClipped(src.clipped());
        dup->setHasMask(src.hasMask());
        dup->setGroup(src.isGroup());
        dup->setCollapsed(src.collapsed());
        dup->setParent(src.parent());
        for (auto& kv : src.tiles(Channel::Color)) dup->exchange(kv.first, kv.second, Channel::Color);
        for (auto& kv : src.tiles(Channel::Mask)) dup->exchange(kv.first, kv.second, Channel::Mask);
        block.push_back(std::move(dup));
    }
    for (auto& l : block) {
        auto it = remap.find(l->parent());
        if (it != remap.end()) l->setParent(it->second);
        markLayerDirty(*l);
    }
    const uint32_t newId = block.back()->id();
    layers_.insert(layers_.begin() + i + 1, std::make_move_iterator(block.begin()), std::make_move_iterator(block.end()));
    activeIndex_ = size_t(layerIndex(newId));
    ++structureVersion_;
    pushState(before, "Duplicar");
    return newId;
}

bool Document::moveBlock(int s, int e, int insertAt) {
    std::vector<std::unique_ptr<Layer>> block;
    for (int j = s; j <= e; ++j) block.push_back(std::move(layers_[j]));
    layers_.erase(layers_.begin() + s, layers_.begin() + e + 1);
    if (insertAt > s) insertAt -= (e - s + 1);
    insertAt = std::clamp(insertAt, 0, int(layers_.size()));
    layers_.insert(layers_.begin() + insertAt, std::make_move_iterator(block.begin()), std::make_move_iterator(block.end()));
    return true;
}

bool Document::moveLayerUp(uint32_t id) {
    const int e = layerIndex(id);
    if (e < 0 || stroke_ || xform_ || liquify_) return false;
    const int s = subtreeStart(e);
    Layer& item = *layers_[e];
    const uint32_t activeId = activeLayerId();
    auto before = captureState();
    const int n = e + 1;
    if (n >= int(layers_.size())) return false;
    Layer& above = *layers_[n];
    if (above.id() == item.parent()) {
        // Top child of its group: step out, above the group entry.
        item.setParent(above.parent());
        moveBlock(s, e, n + 1);
    } else if (above.parent() != item.parent()) {
        // Bottom of a sibling group's block: enter that group as its lowest child.
        uint32_t p = above.parent();
        while (p != 0) {
            const Layer* g = layerById(p);
            if (!g || g->parent() == item.parent()) break;
            p = g->parent();
        }
        item.setParent(p);
    } else if (above.isGroup()) {
        item.setParent(above.id());  // empty sibling group right above: enter it
    } else {
        moveBlock(s, e, n + 1);  // plain sibling: swap
    }
    if (item.clipped() && clipBaseIndex(layerIndex(id)) < 0) item.setClipped(false);
    activeIndex_ = size_t(layerIndex(activeId));
    ++structureVersion_;
    pushState(before, "Mover camada");
    return true;
}

bool Document::moveLayerDown(uint32_t id) {
    const int e = layerIndex(id);
    if (e < 0 || stroke_ || xform_ || liquify_) return false;
    const int s = subtreeStart(e);
    Layer& item = *layers_[e];
    const uint32_t activeId = activeLayerId();
    const int b = s - 1;
    const bool lowestInGroup = item.parent() != 0 && (b < 0 || !isDescendantOf(*layers_[b], item.parent()));
    if (b < 0 && !lowestInGroup) return false;
    auto before = captureState();
    if (lowestInGroup) {
        // Lowest child: step out below the group (no index change needed).
        const Layer* g = layerById(item.parent());
        item.setParent(g ? g->parent() : 0);
    } else {
        Layer& below = *layers_[b];
        if (below.parent() == item.parent() && below.isGroup()) {
            // Sibling group below: enter it as its top child.
            item.setParent(below.id());
            moveBlock(s, e, b);
        } else {
            const int bs = subtreeStart(b);
            moveBlock(s, e, bs);  // swap with the sibling block below
        }
    }
    if (item.clipped() && clipBaseIndex(layerIndex(id)) < 0) item.setClipped(false);
    activeIndex_ = size_t(layerIndex(activeId));
    ++structureVersion_;
    pushState(before, "Mover camada");
    return true;
}

uint32_t Document::newGroup(uint32_t aroundId) {
    const int i = layerIndex(aroundId);
    if (i < 0 || layers_.size() >= kMaxLayers || stroke_ || xform_ || liquify_) return 0;
    auto before = captureState();
    const uint32_t newId = nextLayerId_++;
    auto g = std::make_unique<Layer>(newId, "Grupo " + std::to_string(newId));
    g->setGroup(true);
    g->setParent(layers_[i]->parent());
    const uint32_t gid = g->id();
    layers_[i]->setParent(gid);
    layers_[i]->setClipped(false);
    const uint32_t activeId = activeLayerId();
    layers_.insert(layers_.begin() + i + 1, std::move(g));
    activeIndex_ = size_t(layerIndex(activeId));
    ++structureVersion_;
    pushState(before, "Agrupar");
    return gid;
}

bool Document::ungroup(uint32_t groupId) {
    const int g = layerIndex(groupId);
    if (g < 0 || !layers_[g]->isGroup() || stroke_ || xform_ || liquify_) return false;
    auto before = captureState();
    const uint32_t parent = layers_[g]->parent();
    for (auto& l : layers_)
        if (l->parent() == groupId) l->setParent(parent);
    const uint32_t activeId = activeLayerId();
    layers_.erase(layers_.begin() + g);
    const int a = layerIndex(activeId);
    activeIndex_ = size_t(a >= 0 ? a : std::max(0, g - 1));
    activeIndex_ = std::min(activeIndex_, layers_.size() - 1);
    ++structureVersion_;
    pushState(before, "Desagrupar");
    return true;
}

void Document::setGroupCollapsed(uint32_t groupId, bool v) {
    Layer* l = layerById(groupId);
    if (l && l->isGroup()) l->setCollapsed(v);  // UI state only: not an undo step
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
    if (!l || layerIndex(id) < 0 || stroke_ || xform_ || liquify_ || l->isGroup() || l->tileCount() == 0) return false;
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
    if (!l || i < 0 || l->clipped() == v || l->isGroup()) return;
    if (v) {  // needs a plain sibling layer below to clip to
        bool found = false;
        for (int j = i - 1; j >= 0; --j) {
            if (layers_[j]->parent() == l->parent()) {
                if (layers_[j]->clipped()) continue;
                found = !layers_[j]->isGroup();
                break;
            }
            if (l->parent() != 0 && !isDescendantOf(*layers_[j], l->parent())) break;
        }
        if (!found) return;
    }
    auto before = captureState();
    l->setClipped(v);
    pushState(before, "Máscara de recorte");
}

bool Document::addMask(uint32_t id) {
    Layer* l = layerById(id);
    if (!l || layerIndex(id) < 0 || l->hasMask() || l->isGroup() || stroke_ || xform_ || liquify_) return false;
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
    layer->setParent(layers_[activeIndex_]->parent());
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
    if (layerId == 0) {  // whole picture over the paper (gallery thumbnails)
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const Color c = samplePixel(std::min(width_ - 1, int((x + 0.5f) / scale)), std::min(height_ - 1, int((y + 0.5f) / scale)));
                auto c8 = [](float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
                out[size_t(y) * w + x] = (c8(c.a) << 24) | (c8(c.r) << 16) | (c8(c.g) << 8) | c8(c.b);
            }
        return out;
    }
    if (!l) return out;
    const int gi = l->isGroup() ? layerIndex(layerId) : -1;
    const int gs = gi >= 0 ? subtreeStart(gi) : -1;
    for (int y = 0; y < h; ++y) {
        const int sy = std::min(height_ - 1, int((y + 0.5f) / scale));
        for (int x = 0; x < w; ++x) {
            const int sx = std::min(width_ - 1, int((x + 0.5f) / scale));
            if (gi >= 0) {
                float g[4] = {0, 0, 0, 0};
                compositeRange(gs, gi - 1, layerId, {sx / kTileSize, sy / kTileSize},
                               (sy % kTileSize) * kTileSize + (sx % kTileSize), g);
                if (g[3] <= 0) continue;
                auto c8 = [&](float v) { return uint32_t(std::clamp(v / g[3], 0.0f, 1.0f) * 255.0f + 0.5f); };
                out[size_t(y) * w + x] = (uint32_t(std::min(1.0f, g[3]) * 255.0f + 0.5f) << 24) | (c8(g[0]) << 16) | (c8(g[1]) << 8) | c8(g[2]);
                continue;
            }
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
    s.meta = meta_;
    s.audio = audio_;
    // While transforming, save the state from before the transform began.
    std::vector<const Layer*> src;
    const DocState* frozen = xform_ ? xform_->before.get() : liquifyBefore();
    if (frozen) for (auto& l : frozen->layers) src.push_back(&l);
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
        ld.isGroup = l->isGroup();
        ld.collapsed = l->collapsed();
        ld.parent = l->parent();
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
        layer->setHasMask(ld.hasMask && !ld.isGroup);
        layer->setGroup(ld.isGroup);
        layer->setCollapsed(ld.collapsed);
        layer->setParent(ld.parent);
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
    doc->meta_ = s.meta;
    doc->audio_ = s.audio;
    doc->nextLayerId_ = maxId + 1;
    doc->markAllDirty();
    return doc;
}

}  // namespace drouin
