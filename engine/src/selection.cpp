// Selection: polygon rasterization with anti-aliasing, combine modes, invert.
#include "document_internal.h"

#include <vector>

namespace drouin {

namespace {
constexpr int kSub = 4;  // vertical sub-samples per pixel row

std::vector<Vec2> ellipsePoints(float cx, float cy, float rx, float ry) {
    const int n = std::clamp(int(std::max(rx, ry) * 0.6f), 48, 256);
    std::vector<Vec2> pts;
    pts.reserve(n);
    for (int i = 0; i < n; ++i) {
        const float a = 6.2831853f * i / n;
        pts.emplace_back(cx + std::cos(a) * rx, cy + std::sin(a) * ry);
    }
    return pts;
}
}  // namespace

void Document::materializeInverted() {
    if (!sel_.inverted) return;
    TileMap out;
    for (int ty = 0; ty < tilesY(); ++ty)
        for (int tx = 0; tx < tilesX(); ++tx) {
            auto it = sel_.tiles.find({tx, ty});
            auto t = std::make_shared<Tile>(fullTile());
            if (it != sel_.tiles.end())
                for (int i = 0; i < kTilePixels; ++i) {
                    const uint8_t v = uint8_t(255 - it->second->px[i * 4 + 3]);
                    t->px[i * 4] = t->px[i * 4 + 1] = t->px[i * 4 + 2] = t->px[i * 4 + 3] = v;
                }
            if (!t->isEmpty()) out.emplace(TileKey{tx, ty}, t);
        }
    sel_.tiles = std::move(out);
    sel_.inverted = false;
}

// Scanline fill with exact horizontal coverage and kSub vertical samples (even-odd rule).
void Document::rasterizeSelection(const std::vector<std::vector<Vec2>>& polys, SelectMode mode) {
    float minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
    for (auto& poly : polys)
        for (auto& p : poly) {
            minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
            minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
        }
    const int x0 = std::max(0, int(std::floor(minX))), x1 = std::min(width_, int(std::ceil(maxX)) + 1);
    const int y0 = std::max(0, int(std::floor(minY))), y1 = std::min(height_, int(std::ceil(maxY)) + 1);

    if (mode == SelectMode::Replace || !sel_.active) {
        if (mode == SelectMode::Subtract) return;  // nothing to subtract from
        sel_.tiles.clear();
        sel_.outline.clear();
        sel_.inverted = false;
    } else {
        materializeInverted();
    }

    // Copy-on-write: tiles may be shared with history states.
    std::unordered_map<TileKey, std::shared_ptr<Tile>, TileKeyHash> touched;
    auto writable = [&](TileKey k) -> Tile* {
        auto it = touched.find(k);
        if (it != touched.end()) return it->second.get();
        auto old = sel_.tiles.find(k);
        auto t = old != sel_.tiles.end() ? std::make_shared<Tile>(*old->second) : std::make_shared<Tile>();
        Tile* raw = t.get();
        touched.emplace(k, std::move(t));
        return raw;
    };

    if (x0 < x1 && y0 < y1) {
        std::vector<float> acc(size_t(x1 - x0));
        std::vector<float> xs;
        for (int y = y0; y < y1; ++y) {
            std::fill(acc.begin(), acc.end(), 0.0f);
            bool any = false;
            for (int sub = 0; sub < kSub; ++sub) {
                const float sy = y + (sub + 0.5f) / kSub;
                xs.clear();
                for (auto& poly : polys) {
                    const size_t n = poly.size();
                    for (size_t i = 0; i < n; ++i) {
                        const Vec2 a = poly[i], b = poly[(i + 1) % n];
                        if ((a.y <= sy) == (b.y <= sy)) continue;
                        xs.push_back(a.x + (sy - a.y) / (b.y - a.y) * (b.x - a.x));
                    }
                }
                std::sort(xs.begin(), xs.end());
                for (size_t i = 0; i + 1 < xs.size(); i += 2) {
                    const float l = std::max(float(x0), xs[i]), r = std::min(float(x1), xs[i + 1]);
                    if (r <= l) continue;
                    any = true;
                    const int il = int(l), ir = int(r);
                    const float w = 1.0f / kSub;
                    if (il == ir) { acc[il - x0] += (r - l) * w; continue; }
                    acc[il - x0] += (il + 1 - l) * w;
                    for (int x = il + 1; x < ir && x < x1; ++x) acc[x - x0] += w;
                    if (ir < x1) acc[ir - x0] += (r - ir) * w;
                }
            }
            if (!any && mode != SelectMode::Replace) continue;
            for (int x = x0; x < x1; ++x) {
                const float v = std::min(1.0f, acc[x - x0]);
                if (v <= 0 && mode != SelectMode::Subtract) continue;
                if (v <= 0) continue;
                const TileKey k{x / kTileSize, y / kTileSize};
                Tile* t = writable(k);
                uint8_t* p = &t->px[((y % kTileSize) * kTileSize + (x % kTileSize)) * 4];
                const float old = p[3] / 255.0f;
                float nv = v;
                if (mode == SelectMode::Add) nv = old + v - old * v;
                else if (mode == SelectMode::Subtract) nv = old * (1 - v);
                p[0] = p[1] = p[2] = p[3] = uint8_t(nv * 255.0f + 0.5f);
            }
        }
    }
    for (auto& [k, t] : touched) {
        if (t->isEmpty()) sel_.tiles.erase(k);
        else sel_.tiles[k] = t;
    }
    for (auto& poly : polys) sel_.outline.push_back(poly);
    sel_.active = !sel_.tiles.empty() || sel_.inverted;
    if (!sel_.active) sel_.outline.clear();
    ++selectionVersion_;
}

void Document::selectPolygon(const std::vector<Vec2>& pts, SelectMode mode) {
    if (pts.size() < 3 || stroke_ || xform_) return;
    auto before = captureState();
    rasterizeSelection({pts}, mode);
    pushState(before, "Seleção");
}

void Document::selectRect(float x0, float y0, float x1, float y1, SelectMode mode) {
    if (x0 > x1) std::swap(x0, x1);
    if (y0 > y1) std::swap(y0, y1);
    selectPolygon({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}, mode);
}

void Document::selectEllipse(float cx, float cy, float rx, float ry, SelectMode mode) {
    if (std::fabs(rx) < 0.5f || std::fabs(ry) < 0.5f) return;
    selectPolygon(ellipsePoints(cx, cy, std::fabs(rx), std::fabs(ry)), mode);
}

void Document::selectAll() {
    if (stroke_ || xform_) return;
    auto before = captureState();
    sel_.tiles.clear();
    sel_.inverted = true;  // inverted empty selection = everything
    sel_.active = true;
    sel_.outline = {{{0, 0}, {float(width_), 0}, {float(width_), float(height_)}, {0, float(height_)}}};
    ++selectionVersion_;
    pushState(before, "Selecionar tudo");
}

void Document::clearSelection() {
    if (!sel_.active || stroke_ || xform_) return;
    auto before = captureState();
    sel_ = Selection{};
    ++selectionVersion_;
    pushState(before, "Remover seleção");
}

void Document::invertSelection() {
    if (!sel_.active || stroke_ || xform_) return;
    auto before = captureState();
    sel_.inverted = !sel_.inverted;
    ++selectionVersion_;
    pushState(before, "Inverter seleção");
}

}  // namespace drouin
