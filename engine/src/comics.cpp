// Comic page panels: borders on their own layer, optional clipped layer per panel.
#include "document_internal.h"

#include <algorithm>
#include <cmath>

namespace drouin {

namespace {

// Exact coverage of pixel (px, py) by an axis-aligned rectangle.
inline float cover(float px, float py, float x0, float y0, float x1, float y1) {
    const float w = std::min(px + 1.0f, x1) - std::max(px, x0);
    const float h = std::min(py + 1.0f, y1) - std::max(py, y0);
    return (w > 0 && h > 0) ? w * h : 0.0f;
}

// Writes premultiplied colour * coverage over a region of a layer (replacing pixels).
template <class Fn>
void paintRegion(Layer& layer, int width, int height, int x0, int y0, int x1, int y1, const Color& c, Fn coverage) {
    x0 = std::max(0, x0); y0 = std::max(0, y0); x1 = std::min(width, x1); y1 = std::min(height, y1);
    if (x1 <= x0 || y1 <= y0) return;
    for (int ty = y0 / kTileSize; ty <= (y1 - 1) / kTileSize; ++ty)
        for (int tx = x0 / kTileSize; tx <= (x1 - 1) / kTileSize; ++tx) {
            TilePtr old = layer.tile({tx, ty});
            auto t = old ? std::make_shared<Tile>(*old) : std::make_shared<Tile>();
            const int ox = tx * kTileSize, oy = ty * kTileSize;
            bool any = false;
            for (int gy = std::max(y0, oy); gy < std::min(y1, oy + kTileSize); ++gy)
                for (int gx = std::max(x0, ox); gx < std::min(x1, ox + kTileSize); ++gx) {
                    const float k = std::clamp(coverage(float(gx), float(gy)), 0.0f, 1.0f);
                    if (k <= 0) continue;
                    uint8_t* d = &t->px[((gy - oy) * kTileSize + (gx - ox)) * 4];
                    // "over" onto what's there, so touching panels share clean edges
                    const float a = c.a * k, inv = 1.0f - a;
                    d[0] = uint8_t(std::clamp(c.r * a * 255.0f + d[0] * inv, 0.0f, 255.0f) + 0.5f);
                    d[1] = uint8_t(std::clamp(c.g * a * 255.0f + d[1] * inv, 0.0f, 255.0f) + 0.5f);
                    d[2] = uint8_t(std::clamp(c.b * a * 255.0f + d[2] * inv, 0.0f, 255.0f) + 0.5f);
                    d[3] = uint8_t(std::clamp(a * 255.0f + d[3] * inv, 0.0f, 255.0f) + 0.5f);
                    any = true;
                }
            if (any) layer.exchange({tx, ty}, t);
        }
}

}  // namespace

uint32_t Document::applyComicPanels(const std::vector<PanelRect>& panels, float border, const Color& borderColor,
                                    bool layerPerPanel, const Color& panelFill, uint32_t bordersLayer,
                                    std::vector<uint32_t>* groups) {
    if (stroke_ || xform_ || liquify_ || panels.empty() || panels.size() > 64) return 0;
    std::vector<uint32_t> localGroups;
    std::vector<uint32_t>& gids = groups ? *groups : localGroups;
    // The base of a panel group: its first plain, non-clipped child.
    auto baseOf = [&](uint32_t gid) -> Layer* {
        const Layer* g = layerById(gid);
        if (!g || !g->isGroup()) return nullptr;
        for (auto& l : layers_)
            if (l->parent() == gid && !l->isGroup() && !l->clipped()) return l.get();
        return nullptr;
    };
    size_t missing = 0;
    for (size_t i = 0; i < panels.size(); ++i) if (i >= gids.size() || !baseOf(gids[i])) ++missing;
    const size_t extra = (layerPerPanel ? missing * 3 : 0) + (layerById(bordersLayer) ? 0 : 1);
    if (layers_.size() + extra > kMaxLayers) return 0;
    auto before = captureState();
    border = std::clamp(border, 0.0f, 200.0f);

    // Borders layer: reuse (cleared) or create at the very top.
    Layer* bl = layerById(bordersLayer);
    if (bl && (bl->isGroup() || bl->parent() != 0)) bl = nullptr;
    if (bl) {
        for (auto& kv : bl->tiles()) markDirty(bl->id(), kv.first, Channel::Color);
        bl->clearPixels();
    } else {
        auto layer = std::make_unique<Layer>(nextLayerId_++, "Bordas dos quadros");
        bl = layer.get();
        layers_.push_back(std::move(layer));
    }
    const uint32_t bordersId = bl->id();
    for (const PanelRect& p : panels) {
        const float x0 = p.x, y0 = p.y, x1 = p.x + p.w, y1 = p.y + p.h;
        const float t = std::min(border, std::min(p.w, p.h) * 0.5f);
        if (p.w <= 0 || p.h <= 0 || t <= 0) continue;
        paintRegion(*bl, width_, height_, int(std::floor(x0)), int(std::floor(y0)), int(std::ceil(x1)), int(std::ceil(y1)),
                    borderColor, [&](float px, float py) {
                        // outer rectangle minus the inner one = a band of width t inside the edge
                        return cover(px, py, x0, y0, x1, y1) - cover(px, py, x0 + t, y0 + t, x1 - t, y1 - t);
                    });
    }
    markLayerDirty(*bl);

    if (layerPerPanel) {
        // One group per panel, below the borders: [base, drawing (clipped), group].
        // Existing groups keep their drawings; only the base follows the panel's shape.
        gids.resize(std::max(gids.size(), panels.size()), 0);
        uint32_t firstDrawing = 0;
        for (size_t i = 0; i < panels.size(); ++i) {
            const PanelRect& p = panels[i];
            if (p.w <= 0 || p.h <= 0) continue;
            auto fillBase = [&](Layer& base) {
                for (auto& kv : base.tiles()) markDirty(base.id(), kv.first, Channel::Color);
                base.clearPixels();
                paintRegion(base, width_, height_, int(std::floor(p.x)), int(std::floor(p.y)), int(std::ceil(p.x + p.w)),
                            int(std::ceil(p.y + p.h)), panelFill,
                            [&](float px, float py) { return cover(px, py, p.x, p.y, p.x + p.w, p.y + p.h); });
                markLayerDirty(base);
            };
            if (Layer* base = baseOf(gids[i])) {
                fillBase(*base);
                continue;
            }
            const int at = layerIndex(bordersId);
            const uint32_t gid = nextLayerId_++;
            auto base = std::make_unique<Layer>(nextLayerId_++, "Fundo");
            auto draw = std::make_unique<Layer>(nextLayerId_++, "Desenho");
            auto group = std::make_unique<Layer>(gid, "Quadro " + std::to_string(i + 1));
            group->setGroup(true);
            base->setParent(gid);
            draw->setParent(gid);
            draw->setClipped(true);
            fillBase(*base);
            if (!firstDrawing) firstDrawing = draw->id();
            layers_.insert(layers_.begin() + at, std::move(group));
            layers_.insert(layers_.begin() + at, std::move(draw));
            layers_.insert(layers_.begin() + at, std::move(base));
            gids[i] = gid;
        }
        if (firstDrawing) activeIndex_ = size_t(std::max(0, layerIndex(firstDrawing)));
        else if (activeIndex_ >= layers_.size()) activeIndex_ = layers_.size() - 1;
    } else {
        activeIndex_ = size_t(std::max(0, layerIndex(bordersId)));
    }
    ++structureVersion_;
    pushState(before, "Quadros de quadrinhos");
    return bordersId;
}

}  // namespace drouin
