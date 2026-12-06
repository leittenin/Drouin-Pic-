// Transform: lifts the active layer (or its selected part) into a floating layer,
// previews it with an affine matrix on the GPU, and resamples it on commit.
#include "document_internal.h"

namespace drouin {

Homography Homography::fromAffine(const Affine& a) {
    Homography h;
    h.m[0] = a.a; h.m[1] = a.c; h.m[2] = a.tx;
    h.m[3] = a.b; h.m[4] = a.d; h.m[5] = a.ty;
    h.m[6] = 0;   h.m[7] = 0;   h.m[8] = 1;
    return h;
}

Vec2 Homography::apply(Vec2 p) const {
    const float w = m[6] * p.x + m[7] * p.y + m[8];
    const float iw = std::fabs(w) < 1e-9f ? 0.0f : 1.0f / w;
    return {(m[0] * p.x + m[1] * p.y + m[2]) * iw, (m[3] * p.x + m[4] * p.y + m[5]) * iw};
}

Homography Homography::inverse() const {
    const float* a = m;
    const float c00 = a[4] * a[8] - a[5] * a[7], c01 = a[5] * a[6] - a[3] * a[8], c02 = a[3] * a[7] - a[4] * a[6];
    const float det = a[0] * c00 + a[1] * c01 + a[2] * c02;
    Homography r;
    if (std::fabs(det) < 1e-12f) return r;
    const float id = 1.0f / det;
    r.m[0] = c00 * id;
    r.m[1] = (a[2] * a[7] - a[1] * a[8]) * id;
    r.m[2] = (a[1] * a[5] - a[2] * a[4]) * id;
    r.m[3] = c01 * id;
    r.m[4] = (a[0] * a[8] - a[2] * a[6]) * id;
    r.m[5] = (a[2] * a[3] - a[0] * a[5]) * id;
    r.m[6] = c02 * id;
    r.m[7] = (a[1] * a[6] - a[0] * a[7]) * id;
    r.m[8] = (a[0] * a[4] - a[1] * a[3]) * id;
    return r;
}

Homography Homography::then(const Homography& n) const {
    Homography r;
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r.m[i * 3 + j] = n.m[i * 3 + 0] * m[0 * 3 + j] + n.m[i * 3 + 1] * m[1 * 3 + j] + n.m[i * 3 + 2] * m[2 * 3 + j];
    return r;
}

bool Homography::isIdentity() const {
    static const float id[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    for (int i = 0; i < 9; ++i)
        if (std::fabs(m[i] - id[i]) > 1e-7f) return false;
    return true;
}

// Unit square -> quad (Heckbert), composed with rect -> unit square.
Homography Homography::rectToQuad(const CanvasRect& r, const Vec2 q[4]) {
    const float sx = q[0].x - q[1].x + q[2].x - q[3].x, sy = q[0].y - q[1].y + q[2].y - q[3].y;
    float a, b, c, d, e, f, g, h;
    if (std::fabs(sx) < 1e-6f && std::fabs(sy) < 1e-6f) {
        a = q[1].x - q[0].x; b = q[3].x - q[0].x; c = q[0].x;
        d = q[1].y - q[0].y; e = q[3].y - q[0].y; f = q[0].y;
        g = h = 0;
    } else {
        const float dx1 = q[1].x - q[2].x, dx2 = q[3].x - q[2].x, dy1 = q[1].y - q[2].y, dy2 = q[3].y - q[2].y;
        const float den = dx1 * dy2 - dx2 * dy1;
        if (std::fabs(den) < 1e-9f) return {};
        g = (sx * dy2 - dx2 * sy) / den;
        h = (dx1 * sy - sx * dy1) / den;
        a = q[1].x - q[0].x + g * q[1].x; b = q[3].x - q[0].x + h * q[3].x; c = q[0].x;
        d = q[1].y - q[0].y + g * q[1].y; e = q[3].y - q[0].y + h * q[3].y; f = q[0].y;
    }
    Homography sq;
    sq.m[0] = a; sq.m[1] = b; sq.m[2] = c;
    sq.m[3] = d; sq.m[4] = e; sq.m[5] = f;
    sq.m[6] = g; sq.m[7] = h; sq.m[8] = 1;
    const float w = std::max(1e-6f, r.x1 - r.x0), hh = std::max(1e-6f, r.y1 - r.y0);
    Homography norm;
    norm.m[0] = 1 / w; norm.m[2] = -r.x0 / w;
    norm.m[4] = 1 / hh; norm.m[5] = -r.y0 / hh;
    return norm.then(sq);
}

void Document::setTransformQuad(const Vec2 quad[4]) {
    if (!xform_) return;
    // Reject folded/concave quads: they have no sensible projective mapping.
    float sign = 0;
    for (int i = 0; i < 4; ++i) {
        const Vec2 a = quad[i], b = quad[(i + 1) % 4], c = quad[(i + 2) % 4];
        const float cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
        if (std::fabs(cross) < 1e-3f) return;
        if (sign == 0) sign = cross;
        else if ((cross > 0) != (sign > 0)) return;
    }
    xform_->matrix = Homography::rectToQuad(xform_->bounds, quad);
}

bool Document::beginTransform() {
    if (stroke_) endStroke();
    if (xform_) return true;
    Layer* layer = activeLayer();
    if (!layer || layer->isGroup() || layer->tileCount() == 0 || liquify_) return false;

    auto state = std::make_unique<TransformState>();
    state->layerId = layer->id();
    state->before = captureState();
    floating_.clearPixels();

    float minX = 1e30f, minY = 1e30f, maxX = -1e30f, maxY = -1e30f;
    std::vector<TileKey> keys;
    for (auto& kv : layer->tiles()) keys.push_back(kv.first);
    for (const TileKey& k : keys) {
        TilePtr src = layer->tile(k);
        TilePtr lifted, remaining;
        if (!sel_.active) {
            lifted = src;  // whole tile moves; shared pointer, no copy
        } else {
            auto up = std::make_shared<Tile>();
            auto rest = std::make_shared<Tile>();
            const int ox = k.tx * kTileSize, oy = k.ty * kTileSize;
            for (int y = 0; y < kTileSize; ++y)
                for (int x = 0; x < kTileSize; ++x) {
                    const int i = (y * kTileSize + x) * 4;
                    if (!src->px[i + 3]) continue;
                    const int gx = ox + x, gy = oy + y;
                    const int s = (gx < width_ && gy < height_) ? sel_.value(gx, gy) : 0;
                    for (int c = 0; c < 4; ++c) {
                        const int v = src->px[i + c];
                        const int u = (v * s + 127) / 255;
                        up->px[i + c] = uint8_t(u);
                        rest->px[i + c] = uint8_t(v - u);
                    }
                }
            if (!up->isEmpty()) lifted = up;
            remaining = rest->isEmpty() ? nullptr : rest;
            if (!lifted) continue;  // nothing selected in this tile: leave it alone
        }
        layer->exchange(k, remaining);
        markDirty(layer->id(), k);
        floating_.exchange(k, lifted);
        markDirty(kFloatingLayerId, k);
        // Exact content bounds for the transform handles.
        for (int y = 0; y < kTileSize; ++y)
            for (int x = 0; x < kTileSize; ++x)
                if (lifted->px[(y * kTileSize + x) * 4 + 3]) {
                    const float gx = float(k.tx * kTileSize + x), gy = float(k.ty * kTileSize + y);
                    minX = std::min(minX, gx); maxX = std::max(maxX, gx + 1);
                    minY = std::min(minY, gy); maxY = std::max(maxY, gy + 1);
                }
    }
    if (floating_.tileCount() == 0) {
        // Selection did not cover any pixel: nothing to transform.
        restoreState(*state->before);
        return false;
    }
    state->bounds = {minX, minY, maxX, maxY};
    xform_ = std::move(state);
    ++structureVersion_;
    return true;
}

namespace {
// Bilinear sample of premultiplied pixels from a sparse layer, with a 1-tile cache.
struct Sampler {
    const Layer& layer;
    TileKey cachedKey{INT32_MIN, INT32_MIN};
    const Tile* cached = nullptr;
    const uint8_t* px(int x, int y) {
        if (x < 0 || y < 0) return nullptr;
        const TileKey k{x / kTileSize, y / kTileSize};
        if (!(k == cachedKey)) {
            cachedKey = k;
            TilePtr t = layer.tile(k);
            cached = t.get();  // the layer keeps it alive
        }
        return cached ? &cached->px[((y % kTileSize) * kTileSize + (x % kTileSize)) * 4] : nullptr;
    }
    void sample(float x, float y, float out[4]) {
        x -= 0.5f;
        y -= 0.5f;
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

void Document::commitTransform() {
    if (!xform_) return;
    Layer* layer = layerById(xform_->layerId);
    const Homography T = xform_->matrix;
    if (layer && !T.isIdentity()) {
        const Homography inv = T.inverse();
        const CanvasRect b = xform_->bounds;
        const Vec2 corners[4] = {T.apply({b.x0, b.y0}), T.apply({b.x1, b.y0}), T.apply({b.x0, b.y1}),
                                 T.apply({b.x1, b.y1})};
        float minX = corners[0].x, maxX = minX, minY = corners[0].y, maxY = minY;
        for (auto& c : corners) {
            minX = std::min(minX, c.x); maxX = std::max(maxX, c.x);
            minY = std::min(minY, c.y); maxY = std::max(maxY, c.y);
        }
        const int x0 = std::max(0, int(std::floor(minX)) - 1), x1 = std::min(width_, int(std::ceil(maxX)) + 1);
        const int y0 = std::max(0, int(std::floor(minY)) - 1), y1 = std::min(height_, int(std::ceil(maxY)) + 1);
        Sampler smp{floating_};
        for (int ty = y0 / kTileSize; x0 < x1 && y0 < y1 && ty <= (y1 - 1) / kTileSize; ++ty) {
            for (int tx = x0 / kTileSize; tx <= (x1 - 1) / kTileSize; ++tx) {
                TilePtr old = layer->tile({tx, ty});
                auto t = old ? std::make_shared<Tile>(*old) : std::make_shared<Tile>();
                bool changed = false;
                const int ox = tx * kTileSize, oy = ty * kTileSize;
                for (int gy = std::max(y0, oy); gy < std::min(y1, oy + kTileSize); ++gy) {
                    for (int gx = std::max(x0, ox); gx < std::min(x1, ox + kTileSize); ++gx) {
                        const Vec2 src = inv.apply({gx + 0.5f, gy + 0.5f});
                        if (src.x < b.x0 - 1 || src.y < b.y0 - 1 || src.x > b.x1 + 1 || src.y > b.y1 + 1) continue;
                        float s[4];
                        smp.sample(src.x, src.y, s);
                        if (s[3] < 0.5f) continue;
                        uint8_t* d = &t->px[((gy - oy) * kTileSize + (gx - ox)) * 4];
                        const float inv255 = 1.0f - s[3] / 255.0f;
                        d[3] = uint8_t(std::min(255.0f, s[3] + d[3] * inv255 + 0.5f));
                        for (int c = 0; c < 3; ++c) d[c] = std::min(d[3], uint8_t(std::min(255.0f, s[c] + d[c] * inv255 + 0.5f)));
                        changed = true;
                    }
                }
                if (changed) {
                    layer->exchange({tx, ty}, t);
                    markDirty(layer->id(), {tx, ty});
                }
            }
        }
        // The selection follows the moved content.
        if (sel_.active && !sel_.inverted && !sel_.outline.empty()) {
            auto polys = sel_.outline;
            for (auto& poly : polys)
                for (auto& p : poly) p = T.apply(p);
            rasterizeSelection(polys, SelectMode::Replace);
        }
    } else if (layer) {
        // Identity: put the lifted pixels back exactly (no resampling blur).
        for (auto& kv : floating_.tiles()) {
            TilePtr cur = layer->tile(kv.first);
            if (!cur) { layer->exchange(kv.first, kv.second); }
            else {
                auto t = std::make_shared<Tile>(*cur);
                for (int i = 0; i < kTileBytes; ++i) t->px[i] = uint8_t(std::min(255, t->px[i] + kv.second->px[i]));
                layer->exchange(kv.first, t);
            }
            markDirty(layer->id(), kv.first);
        }
    }
    for (auto& kv : floating_.tiles()) markDirty(kFloatingLayerId, kv.first);
    floating_.clearPixels();
    auto before = xform_->before;
    xform_.reset();
    ++structureVersion_;
    if (!T.isIdentity()) pushState(before, "Transformar");
    else markDiff(*before);  // nothing changed: no history entry
}

void Document::cancelTransform() {
    if (!xform_) return;
    for (auto& kv : floating_.tiles()) markDirty(kFloatingLayerId, kv.first);
    floating_.clearPixels();
    auto before = xform_->before;
    xform_.reset();
    restoreState(*before);
}

}  // namespace drouin
