// Brush painting: stroke lifecycle, dab rasterization, prediction overlay.
#include "document_internal.h"

#include <cstring>

namespace drouin {

namespace {
void rgbToHsv(float r, float g, float b, float& h, float& s, float& v) {
    const float mx = std::max(r, std::max(g, b)), mn = std::min(r, std::min(g, b)), d = mx - mn;
    v = mx;
    s = mx > 0 ? d / mx : 0;
    if (d <= 0) { h = 0; return; }
    if (mx == r) h = 60.0f * std::fmod((g - b) / d, 6.0f);
    else if (mx == g) h = 60.0f * ((b - r) / d + 2);
    else h = 60.0f * ((r - g) / d + 4);
    if (h < 0) h += 360;
}
void hsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
    h = std::fmod(std::fmod(h, 360.0f) + 360.0f, 360.0f) / 60.0f;
    const float c = v * s, x = c * (1 - std::fabs(std::fmod(h, 2.0f) - 1)), m = v - c;
    float rr = 0, gg = 0, bb = 0;
    switch (int(h)) {
        case 0: rr = c; gg = x; break;
        case 1: rr = x; gg = c; break;
        case 2: gg = c; bb = x; break;
        case 3: gg = x; bb = c; break;
        case 4: rr = x; bb = c; break;
        default: rr = c; bb = x; break;
    }
    r = rr + m; g = gg + m; b = bb + m;
}
uint32_t g_jitterSeed = 0x1234567u;
float jrand() {  // -1..1
    g_jitterSeed ^= g_jitterSeed << 13; g_jitterSeed ^= g_jitterSeed >> 17; g_jitterSeed ^= g_jitterSeed << 5;
    return float(g_jitterSeed & 0xFFFFFF) / float(0x800000) - 1.0f;
}
// Brush colour with colour dynamics applied.
Color jitterColor(const BrushParams& b) {
    if (b.hueJitter <= 0 && b.satJitter <= 0 && b.valJitter <= 0) return b.color;
    float h, s, v;
    rgbToHsv(clamp01(b.color.r), clamp01(b.color.g), clamp01(b.color.b), h, s, v);
    h += jrand() * 180.0f * clamp01(b.hueJitter);
    s = clamp01(s + jrand() * clamp01(b.satJitter));
    v = clamp01(v + jrand() * clamp01(b.valJitter));
    Color out = b.color;
    hsvToRgb(h, s, v, out.r, out.g, out.b);
    return out;
}
bool hasColorJitter(const BrushParams& b) { return b.hueJitter > 0 || b.satJitter > 0 || b.valJitter > 0; }
}  // namespace

// Calls f for the dab and each of its symmetric copies.
template <class F>
void Document::forEachSymmetric(const Dab& d, F&& f) const {
    const Symmetry& s = symmetry_;
    f(d);
    if (s.mode == SymmetryMode::None) return;
    const float pi = 3.14159265358979f;
    auto mirrorX = [&](Dab m) { m.x = 2 * s.cx - m.x; m.angle = pi - m.angle; return m; };
    auto mirrorY = [&](Dab m) { m.y = 2 * s.cy - m.y; m.angle = -m.angle; return m; };
    auto rotate = [&](Dab m, float a) {
        const float c = std::cos(a), sn = std::sin(a), x = m.x - s.cx, y = m.y - s.cy;
        m.x = s.cx + x * c - y * sn;
        m.y = s.cy + x * sn + y * c;
        m.angle += a;
        return m;
    };
    switch (s.mode) {
        case SymmetryMode::Vertical: f(mirrorX(d)); break;
        case SymmetryMode::Horizontal: f(mirrorY(d)); break;
        case SymmetryMode::Quadrant: f(mirrorX(d)); f(mirrorY(d)); f(mirrorY(mirrorX(d))); break;
        case SymmetryMode::Radial:
        case SymmetryMode::Kaleidoscope: {
            const int n = std::clamp(s.count, 2, 32);
            const Dab mirrored = mirrorY(d);  // reflection across the horizontal axis
            for (int k = 0; k < n; ++k) {
                const float a = 2 * pi * k / n;
                if (k > 0) f(rotate(d, a));
                if (s.mode == SymmetryMode::Kaleidoscope) f(rotate(mirrored, a));
            }
            break;
        }
        default: break;
    }
}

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
    if (!layer || layer->isGroup() || liquify_) return;  // groups hold no pixels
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
    if (hasColorJitter(brush) && brush.colorJitterPerStroke) stroke_->brush.color = jitterColor(brush);
    const bool perDabColor = hasColorJitter(brush) && !brush.colorJitterPerStroke;
    // Per-dab colour changes need dabs laid one over another (the "wet" path), not the
    // single-colour coverage model.
    stroke_->wet = (brush.wetMix > 0 || brush.smudge || perDabColor) && brush.tool == BlendTool::Paint &&
                   stroke_->channel == Channel::Color;
    if (brush.bristles > 0) {
        // Bristle pattern across the tip: random strands, lightly smoothed, fixed for
        // the whole stroke so the streaks stay continuous along it.
        uint32_t h = 0x2545F491u ^ uint32_t(brush.size * 131.0f);
        float raw[256];
        for (float& v : raw) {
            h ^= h << 13; h ^= h >> 17; h ^= h << 5;
            v = float(h & 0xFFFF) / 65535.0f;
        }
        for (int i = 0; i < 256; ++i) {
            const float v = (raw[(i + 255) % 256] + 2 * raw[i] + raw[(i + 1) % 256]) * 0.25f;
            stroke_->bristle[i] = std::clamp((v - 0.25f) * 1.8f, 0.0f, 1.0f);
        }
    }
    stroke_->sampler = std::make_unique<StrokeSampler>(brush, [this](const Dab& d) {
        forEachSymmetric(d, [this](const Dab& s) {
            if (stroke_->wet) applyWetDab(s); else applyDab(s);
        });
    });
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
    if (!sh.init(d, width_, height_, stroke_->brush.tip.get())) return;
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
                    float m = sh.mask(lut, (gx + 0.5f) - sh.cx, dy) * sh.flow;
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
                    if (b.bristles > 0) {
                        const float a = sh.across((gx + 0.5f) - sh.cx, dy);
                        const int bi = std::clamp(int((a + 1.0f) * 127.5f), 0, 255);
                        m *= 1.0f - clamp01(b.bristles) * (1.0f - st.bristle[bi]);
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

// Wet paint / smudge: the dab colour is mixed with colour picked up from the
// canvas under the brush, and each dab is laid directly over what is there
// (no per-stroke opacity cap: wet paint builds up and drags like the real thing).
void Document::applyWetDab(const Dab& d) {
    DabShape sh;
    if (!sh.init(d, width_, height_, stroke_->brush.tip.get())) return;
    StrokeState& st = *stroke_;
    const BrushParams& b = st.brush;
    Layer* layer = layerById(st.layerId);
    const float* grain = b.grain > 0 ? grainTexture() : nullptr;
    const float grainAmt = clamp01(b.grain);
    const float invGrainScale = 1.0f / std::clamp(b.grainScale, 0.25f, 4.0f);

    // 1) What colour is under the brush right now (premultiplied, mask-weighted)?
    float acc[4] = {0, 0, 0, 0}, wsum = 0;
    const int step = std::max(1, int(sh.R / 5));
    for (int gy = sh.y0; gy < sh.y1; gy += step) {
        for (int gx = sh.x0; gx < sh.x1; gx += step) {
            const float m = sh.mask(st.lut, (gx + 0.5f) - sh.cx, (gy + 0.5f) - sh.cy);
            if (m <= 0) continue;
            TilePtr t = layer->tile({gx / kTileSize, gy / kTileSize});
            if (t) {
                const uint8_t* p = &t->px[((gy % kTileSize) * kTileSize + (gx % kTileSize)) * 4];
                for (int c = 0; c < 4; ++c) acc[c] += p[c] * (1.0f / 255.0f) * m;
            }
            wsum += m;
        }
    }
    float sampled[4] = {0, 0, 0, 0};
    if (wsum > 0) for (int c = 0; c < 4; ++c) sampled[c] = acc[c] / wsum;

    // 2) Update the paint on the brush.
    const Color jc = (hasColorJitter(b) && !b.colorJitterPerStroke) ? jitterColor(b) : b.color;
    const float fresh[3] = {clamp01(jc.r), clamp01(jc.g), clamp01(jc.b)};
    float col[4];
    if (b.smudge) {
        if (!st.carriedInit) { for (int c = 0; c < 4; ++c) st.carried[c] = sampled[c]; st.carriedInit = true; }
        for (int c = 0; c < 4; ++c) col[c] = st.carried[c];
        const float pick = 0.15f + 0.5f * (1.0f - clamp01(b.flow));
        for (int c = 0; c < 4; ++c) st.carried[c] += (sampled[c] - st.carried[c]) * pick;
    } else {
        if (!st.carriedInit) { for (int c = 0; c < 3; ++c) st.carried[c] = fresh[c]; st.carried[3] = 1; st.carriedInit = true; }
        // pick up canvas colour (straight), weighted by how much paint is there
        if (sampled[3] > 0.01f) {
            const float pick = clamp01(b.wetMix) * sampled[3] * 0.6f;
            for (int c = 0; c < 3; ++c) st.carried[c] += (sampled[c] / sampled[3] - st.carried[c]) * pick;
        }
        const float mix = clamp01(b.wetMix);
        for (int c = 0; c < 3; ++c) col[c] = fresh[c] * (1 - mix) + st.carried[c] * mix;
        col[3] = 1.0f;
        // the brush keeps some of what it just laid down
        for (int c = 0; c < 3; ++c) st.carried[c] += (col[c] - st.carried[c]) * 0.25f;
        st.load = std::max(0.0f, st.load - (1.0f - clamp01(b.paintLoad)) * 0.015f);
    }
    // opacityCap already includes pressure -> opacity; paint fades as the load runs out.
    const float strength = clamp01(d.opacityCap) * (b.smudge ? 1.0f : (0.08f + 0.92f * st.load) * clamp01(d.flow));
    if (strength <= 0 || col[3] <= 0.001f) return;

    // 3) Lay the dab directly over the working pixels.
    for (int ty = sh.y0 / kTileSize; ty <= (sh.y1 - 1) / kTileSize; ++ty) {
        for (int tx = sh.x0 / kTileSize; tx <= (sh.x1 - 1) / kTileSize; ++tx) {
            const TileKey key{tx, ty};
            const int ox = tx * kTileSize, oy = ty * kTileSize;
            const uint8_t* orig = nullptr;
            uint16_t* cov = nullptr;
            uint8_t* dst = nullptr;
            int rx0 = kTileSize, rx1 = 0, ry0 = kTileSize, ry1 = 0;
            for (int gy = std::max(sh.y0, oy); gy < std::min(sh.y1, oy + kTileSize); ++gy) {
                const float dy = (gy + 0.5f) - sh.cy;
                int a0, a1;
                sh.rowSpan(dy, a0, a1);
                a0 = std::max(a0, ox);
                a1 = std::min(a1, ox + kTileSize);
                const float* bayerRow = &kBayer[(gy & 3) * 4];
                for (int gx = a0; gx < a1; ++gx) {
                    float m = sh.mask(st.lut, (gx + 0.5f) - sh.cx, dy) * strength;
                    if (m <= 0) continue;
                    if (grain) {
                        const int gxx = int(gx * invGrainScale) & (kTileSize - 1);
                        const int gyy = int(gy * invGrainScale) & (kTileSize - 1);
                        m *= 1.0f - grainAmt * (1.0f - grain[gyy * kTileSize + gxx]);
                    }
                    if (b.bristles > 0) {
                        const int bi = std::clamp(int((sh.across((gx + 0.5f) - sh.cx, dy) + 1.0f) * 127.5f), 0, 255);
                        m *= 1.0f - clamp01(b.bristles) * (1.0f - st.bristle[bi]);
                    }
                    if (sel_.active) m *= sel_.value(gx, gy) * (1.0f / 255.0f);
                    if (m <= 0.002f) continue;
                    if (!dst) dst = strokeTile(key, &orig, &cov);
                    const int lx = gx - ox, ly = gy - oy;
                    uint8_t* p = dst + (ly * kTileSize + lx) * 4;
                    const float dth = bayerRow[gx & 3];
                    const float ca = col[3] * m;  // premultiplied colour alpha for this pixel
                    if (st.alphaLock) {
                        const float oa = p[3] / 255.0f;
                        for (int c = 0; c < 3; ++c) {
                            const float straight = col[c] / std::max(col[3], 1e-4f);
                            p[c] = std::min(p[3], to8(p[c] * (1 - m) + straight * oa * 255.0f * m, dth));
                        }
                    } else {
                        for (int c = 0; c < 3; ++c) p[c] = to8(p[c] * (1 - ca) + col[c] * m * 255.0f, dth);
                        p[3] = to8(p[3] * (1 - ca) + ca * 255.0f, dth);
                        for (int c = 0; c < 3; ++c) p[c] = std::min(p[c], p[3]);
                    }
                    if (lx < rx0) rx0 = lx;
                    if (lx >= rx1) rx1 = lx + 1;
                    if (ly < ry0) ry0 = ly;
                    if (ly >= ry1) ry1 = ly + 1;
                }
            }
            if (rx0 < rx1) markDirtyRect(st.layerId, key, rx0, ry0, rx1, ry1);
        }
    }
}

// Prediction dabs: plain "max coverage" into the overlay, colour premultiplied.
// It only has to look right for a frame or two before real input replaces it.
void Document::applyOverlayDab(const Dab& d) {
    DabShape sh;
    if (!sh.init(d, width_, height_, stroke_->brush.tip.get())) return;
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
                    float m = sh.mask(stroke_->lut, (gx + 0.5f) - sh.cx, dy) * sh.flow * sh.cap;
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
    if (stroke_->brush.tool == BlendTool::Erase || stroke_->channel == Channel::Mask || stroke_->alphaLock ||
        stroke_->wet)
        return;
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
    ghost.setSink([this](const Dab& d) { forEachSymmetric(d, [this](const Dab& s) { applyOverlayDab(s); }); });
    for (int i = 1; i <= 2; ++i) {
        InputSample s = last;
        s.x = last.x + step.x * (i / 2.0f);
        s.y = last.y + step.y * (i / 2.0f);
        s.timeMs = last.timeMs + horizonMs * (i / 2.0f);
        ghost.add(s);
    }
    ghost.finish(false);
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
