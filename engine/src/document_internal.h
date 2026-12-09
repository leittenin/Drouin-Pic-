// Private helpers shared by the Document implementation files.
#pragma once

#include "drouin/blend.h"
#include "drouin/document.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <unordered_map>

namespace drouin {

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

inline uint8_t to8(float v, float dither) {
    v += dither;
    return uint8_t(v >= 255.0f ? 255.0f : (v <= 0.0f ? 0.0f : v));
}

// Tileable 256x256 paper grain (value noise, several octaves), 0..1.
const float* grainTexture();

// A tile whose every byte is 255 — stands in for a missing mask tile.
const Tile& fullTile();

// Geometry of one dab, shared by the real stroke and the prediction overlay.
struct DabShape {
    float cx, cy, R, invR2, cs, sn, invRound;
    bool round;
    int x0, y0, x1, y1;  // canvas pixel bbox, clipped, exclusive max
    float flow, cap;
    const BrushTip* tip = nullptr;
    int tipLevel = 0;

    bool init(const Dab& d, int width, int height, const BrushTip* t = nullptr) {
        R = d.radius + 0.5f;                         // half a pixel of anti-aliasing
        float roundness = std::clamp(d.roundness, 0.05f, 1.0f);
        roundness = std::max(roundness, std::min(1.0f, 0.7f / R));  // keep >= ~1.4px wide
        tip = (t && t->size > 0) ? t : nullptr;
        round = roundness > 0.999f && !tip;          // a stamp needs its full square
        if (tip) tipLevel = tip->levelFor(2.0f * R * roundness);
        cs = std::cos(d.angle);
        sn = std::sin(d.angle);
        invRound = 1.0f / roundness;
        invR2 = 1.0f / (R * R);
        cx = d.x;
        cy = d.y;
        const float r2 = R * roundness;
        // A stamp fills its whole (rotated) square, not just the inscribed ellipse.
        const float k = tip ? 1.4143f : 1.0f;
        const float hx = round ? R : k * std::sqrt(R * cs * R * cs + r2 * sn * r2 * sn);
        const float hy = round ? R : k * std::sqrt(R * sn * R * sn + r2 * cs * r2 * cs);
        x0 = std::max(0, int(std::floor(cx - hx)));
        y0 = std::max(0, int(std::floor(cy - hy)));
        x1 = std::min(width, int(std::ceil(cx + hx)) + 1);
        y1 = std::min(height, int(std::ceil(cy + hy)) + 1);
        cap = clamp01(d.opacityCap);
        flow = clamp01(d.flow) * (d.radius < 1.0f ? d.radius : 1.0f);
        return x0 < x1 && y0 < y1 && cap > 0 && flow > 0;
    }

    float t2(float dx, float dy) const {
        if (round) return (dx * dx + dy * dy) * invR2;
        const float u = dx * cs + dy * sn;
        const float v = (-dx * sn + dy * cs) * invRound;
        return (u * u + v * v) * invR2;
    }

    // Dab coverage at an offset from the centre: the falloff of a round tip, or the stamp.
    template <class Lut>
    float mask(const Lut& lut, float dx, float dy) const {
        if (!tip) return lut.at(t2(dx, dy));
        const float u = (dx * cs + dy * sn) / R;
        const float v = (-dx * sn + dy * cs) * invRound / R;
        return tip->sample(u, v, tipLevel);
    }

    // Position across the tip (-1..1), perpendicular to its angle: for bristles.
    float across(float dx, float dy) const { return (-dx * sn + dy * cs) * invRound / R; }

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

// Liquify session: displacement field on a coarse grid (every kLiqCell px).
// The layer is always re-rendered as original(p + D(p)).
constexpr int kLiqCell = 4;
struct Document::LiquifyState {
    uint32_t layerId = 0;
    std::shared_ptr<DocState> before;
    TileMap original;            // the layer's tiles when the session began
    int gw = 0, gh = 0;          // grid size
    std::vector<Vec2> field;     // displacement in canvas pixels
    std::unordered_map<TileKey, Tile*, TileKeyHash> owned;  // tiles created by this session
};

// Per-stroke working state.
//
// `coverage` is a 16-bit alpha buffer per touched tile. Dabs build coverage up to the
// stroke's opacity cap; the visible pixel is then recomputed from the *original* tile
// and the coverage. That is what makes opacity behave like a real stroke property:
// overlapping dabs of one stroke never darken past the chosen opacity.
struct Document::StrokeState {
    BrushParams brush;
    uint32_t layerId = 0;
    Channel channel = Channel::Color;
    bool alphaLock = false;
    float maskTarget = 0;  // mask value the brush paints toward (0..255)
    FalloffLut lut;
    std::unique_ptr<StrokeSampler> sampler;
    std::unordered_map<TileKey, TilePtr, TileKeyHash> originals;       // before the stroke
    std::unordered_map<TileKey, Tile*, TileKeyHash> working;           // owned by the layer
    std::unordered_map<TileKey, std::unique_ptr<uint16_t[]>, TileKeyHash> coverage;
    std::deque<InputSample> recent;                                    // for prediction
    // Wet paint: colour carried by the brush (premultiplied) and how much paint is left.
    bool wet = false;
    float carried[4] = {0, 0, 0, 0};
    bool carriedInit = false;
    float load = 1.0f;
    float bristle[256];          // per-stroke bristle pattern across the tip
};

}  // namespace drouin
