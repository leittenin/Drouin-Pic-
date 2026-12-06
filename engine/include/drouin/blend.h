// Blend mode formulas (W3C Compositing and Blending Level 1), on premultiplied
// colour:  co = cs*(1-ab) + cb*(1-as) + as*ab*B(Cs, Cb),  ao = as + ab*(1-as)
// where cs/cb are premultiplied and Cs/Cb straight. The GPU compositor shader
// (app/src/main/cpp/gl_renderer.cpp) implements exactly the same functions.
#pragma once

#include "layer.h"

#include <algorithm>
#include <cmath>

namespace drouin {

namespace blend_detail {

inline float hardLight(float s, float b) { return s <= 0.5f ? b * 2 * s : b + (2 * s - 1) - b * (2 * s - 1); }
inline float softLight(float s, float b) {
    if (s <= 0.5f) return b - (1 - 2 * s) * b * (1 - b);
    const float d = b <= 0.25f ? ((16 * b - 12) * b + 4) * b : std::sqrt(b);
    return b + (2 * s - 1) * (d - b);
}
inline float dodge(float s, float b) {
    if (b <= 0) return 0;
    if (s >= 1) return 1;
    return std::min(1.0f, b / (1 - s));
}
inline float burn(float s, float b) {
    if (b >= 1) return 1;
    if (s <= 0) return 0;
    return 1 - std::min(1.0f, (1 - b) / s);
}

inline float sep(BlendMode m, float s, float b) {
    switch (m) {
        case BlendMode::Normal: return s;
        case BlendMode::Multiply: return s * b;
        case BlendMode::Screen: return s + b - s * b;
        case BlendMode::Add: return std::min(1.0f, s + b);
        case BlendMode::Lighten: return std::max(s, b);
        case BlendMode::Darken: return std::min(s, b);
        case BlendMode::Overlay: return hardLight(b, s);
        case BlendMode::SoftLight: return softLight(s, b);
        case BlendMode::HardLight: return hardLight(s, b);
        case BlendMode::ColorDodge: return dodge(s, b);
        case BlendMode::ColorBurn: return burn(s, b);
        case BlendMode::LinearBurn: return std::max(0.0f, s + b - 1);
        case BlendMode::Difference: return std::fabs(b - s);
        case BlendMode::Exclusion: return s + b - 2 * s * b;
        case BlendMode::Subtract: return std::max(0.0f, b - s);
        case BlendMode::Divide: return s <= 0 ? 1.0f : std::min(1.0f, b / s);
        default: return s;
    }
}

inline float lum(const float c[3]) { return 0.3f * c[0] + 0.59f * c[1] + 0.11f * c[2]; }
inline void clipColor(float c[3]) {
    const float l = lum(c);
    const float n = std::min(c[0], std::min(c[1], c[2]));
    const float x = std::max(c[0], std::max(c[1], c[2]));
    for (int i = 0; i < 3; ++i) {
        if (n < 0) c[i] = l + (c[i] - l) * l / std::max(1e-6f, l - n);
        if (x > 1) c[i] = l + (c[i] - l) * (1 - l) / std::max(1e-6f, x - l);
    }
}
inline void setLum(float c[3], float l) {
    const float d = l - lum(c);
    for (int i = 0; i < 3; ++i) c[i] += d;
    clipColor(c);
}
inline float sat(const float c[3]) {
    return std::max(c[0], std::max(c[1], c[2])) - std::min(c[0], std::min(c[1], c[2]));
}
inline void setSat(float c[3], float s) {
    const float mx = std::max(c[0], std::max(c[1], c[2]));
    const float mn = std::min(c[0], std::min(c[1], c[2]));
    if (mx > mn) {
        for (int i = 0; i < 3; ++i) c[i] = (c[i] - mn) * s / (mx - mn);
    } else {
        c[0] = c[1] = c[2] = 0;
    }
}

}  // namespace blend_detail

inline bool isNonSeparable(BlendMode m) { return m >= BlendMode::Hue; }

// Straight-colour blend result B(Cs, Cb) for all three channels.
inline void blendStraight(BlendMode m, const float s[3], const float b[3], float out[3]) {
    using namespace blend_detail;
    if (!isNonSeparable(m)) {
        for (int i = 0; i < 3; ++i) out[i] = sep(m, s[i], b[i]);
        return;
    }
    float c[3];
    switch (m) {
        case BlendMode::Hue:
            c[0] = s[0]; c[1] = s[1]; c[2] = s[2];
            setSat(c, sat(b)); setLum(c, lum(b)); break;
        case BlendMode::Saturation:
            c[0] = b[0]; c[1] = b[1]; c[2] = b[2];
            setSat(c, sat(s)); setLum(c, lum(b)); break;
        case BlendMode::Color:
            c[0] = s[0]; c[1] = s[1]; c[2] = s[2];
            setLum(c, lum(b)); break;
        default:  // Luminosity
            c[0] = b[0]; c[1] = b[1]; c[2] = b[2];
            setLum(c, lum(s)); break;
    }
    for (int i = 0; i < 3; ++i) out[i] = std::clamp(c[i], 0.0f, 1.0f);
}

// Premultiplied source over backdrop with a blend mode; result written to d.
inline void blendPremul(BlendMode m, const float s[4], float d[4]) {
    const float sa = s[3], da = d[3];
    if (sa <= 0) return;
    if (m == BlendMode::Normal || da <= 0) {
        for (int i = 0; i < 3; ++i) d[i] = s[i] + d[i] * (1 - sa);
        d[3] = sa + da * (1 - sa);
        return;
    }
    const float cs[3] = {s[0] / sa, s[1] / sa, s[2] / sa};
    const float cb[3] = {d[0] / da, d[1] / da, d[2] / da};
    float bm[3];
    blendStraight(m, cs, cb, bm);
    for (int i = 0; i < 3; ++i) d[i] = s[i] * (1 - da) + d[i] * (1 - sa) + sa * da * bm[i];
    d[3] = sa + da * (1 - sa);
}

}  // namespace drouin
