#include "drouin/stroke.h"

#include <algorithm>
#include <cmath>

namespace drouin {

StrokeSampler::StrokeSampler(const BrushParams& brush, DabSink sink)
    : brush_(brush), sink_(std::move(sink)) {}

float StrokeSampler::shapedPressure(float p) const {
    p = clamp01(p);
    const float g = std::max(0.1f, brush_.pressureGamma);
    return g == 1.0f ? p : std::pow(p, g);
}

float StrokeSampler::radiusAt(float pressure) const {
    const float minF = clamp01(brush_.minSizeFraction);
    const float k = clamp01(brush_.pressureSize);
    const float f = (1.0f - k) + k * (minF + (1.0f - minF) * pressure);
    return std::max(0.25f, brush_.size * 0.5f * f);
}

void StrokeSampler::emitDab(Vec2 pos, float pressure) {
    Dab d;
    d.x = pos.x;
    d.y = pos.y;
    d.radius = radiusAt(pressure);
    const float k = clamp01(brush_.pressureOpacity);
    d.opacityCap = clamp01(brush_.opacity) * ((1.0f - k) + k * pressure);
    d.flow = clamp01(brush_.flow);
    ++dabCount_;
    sink_(d);
}

// Walks a quadratic Bezier a -> b (control point `control`) and drops dabs every
// `spacing` pixels of arc length, carrying the remainder across segments.
void StrokeSampler::emitSegment(P a, P control, P b) {
    const float approxLen = (control.pos - a.pos).length() + (b.pos - control.pos).length();
    if (approxLen <= 1e-4f) return;
    const int steps = std::max(2, int(std::ceil(approxLen / 0.5f)));  // 0.5px resolution
    Vec2 prev = a.pos;
    for (int i = 1; i <= steps; ++i) {
        const float t = float(i) / float(steps);
        const float u = 1.0f - t;
        const Vec2 p = a.pos * (u * u) + control.pos * (2 * u * t) + b.pos * (t * t);
        const float pr = a.pressure * (u * u) + control.pressure * (2 * u * t) + b.pressure * (t * t);
        float segLen = (p - prev).length();
        Vec2 from = prev;
        // A long sub-step can hold several dabs.
        for (;;) {
            const float spacing = std::max(0.5f, brush_.spacing * 2.0f * radiusAt(pr));
            const float need = spacing - distSinceDab_;
            if (segLen < need) {
                distSinceDab_ += segLen;
                break;
            }
            const float f = need / segLen;
            const Vec2 at = from + (p - from) * f;
            emitDab(at, pr);
            distSinceDab_ = 0;
            segLen -= need;
            from = at;
        }
        prev = p;
    }
}

void StrokeSampler::add(const InputSample& s) {
    lastRaw_ = s;
    const P raw{{s.x, s.y}, shapedPressure(s.pressure)};
    if (count_ == 0) {
        smooth_ = raw;
        prev_ = cur_ = lastMid_ = raw;
        count_ = 1;
        emitDab(raw.pos, raw.pressure);  // a tap leaves a dot
        return;
    }
    // Stabilizer: the stabilized point follows the pen like it's pulled on a spring.
    const float st = clamp01(brush_.stabilization);
    const float k = 1.0f - 0.92f * std::sqrt(st);
    smooth_.pos = smooth_.pos + (raw.pos - smooth_.pos) * k;
    smooth_.pressure = smooth_.pressure + (raw.pressure - smooth_.pressure) * std::max(k, 0.35f);

    prev_ = cur_;
    cur_ = smooth_;
    ++count_;
    const P mid{(prev_.pos + cur_.pos) * 0.5f, (prev_.pressure + cur_.pressure) * 0.5f};
    emitSegment(lastMid_, prev_, mid);
    lastMid_ = mid;
}

void StrokeSampler::finish() {
    if (count_ == 0) return;
    const P end{{lastRaw_.x, lastRaw_.y}, shapedPressure(lastRaw_.pressure)};
    if (count_ > 1) emitSegment(lastMid_, cur_, end);
    count_ = 0;
}

}  // namespace drouin
