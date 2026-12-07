#include "drouin/stroke.h"

#include <algorithm>
#include <cmath>

namespace drouin {

namespace {
constexpr float kPi = 3.14159265358979f;
constexpr float kMaxTilt = 1.3f;        // ~75°, beyond that tilt readings are unreliable
constexpr float kFastSpeed = 2.5f;      // px/ms considered "fast" for velocity dynamics
}  // namespace

StrokeSampler::StrokeSampler(const BrushParams& brush, DabSink sink)
    : brush_(brush), sink_(std::move(sink)) {}

StrokeSampler::P StrokeSampler::lerp3(const P& a, const P& c, const P& b, float t) {
    const float u = 1.0f - t, wa = u * u, wc = 2 * u * t, wb = t * t;
    P p;
    p.pos = a.pos * wa + c.pos * wc + b.pos * wb;
    p.pressure = a.pressure * wa + c.pressure * wc + b.pressure * wb;
    p.tilt = a.tilt * wa + c.tilt * wc + b.tilt * wb;
    p.speed = a.speed * wa + c.speed * wc + b.speed * wb;
    return p;
}

float StrokeSampler::shapedPressure(float p) const {
    p = clamp01(p);
    const float g = std::max(0.1f, brush_.pressureGamma);
    return g == 1.0f ? p : std::pow(p, g);
}

float StrokeSampler::radiusAt(const P& p) const {
    const float minF = clamp01(brush_.minSizeFraction);
    const float k = clamp01(brush_.pressureSize);
    float f = (1.0f - k) + k * (minF + (1.0f - minF) * p.pressure);
    if (brush_.velocitySize != 0.0f) {
        const float v = std::clamp(brush_.velocitySize, -1.0f, 1.0f);
        const float norm = std::min(1.0f, p.speed / kFastSpeed);
        f *= std::max(0.15f, 1.0f - v * 0.85f * norm);
    }
    return std::max(0.25f, brush_.size * 0.5f * f * taperScale_);
}

float StrokeSampler::taperAt(float arc) const {
    if (brush_.taperStart <= 0.5f) return 1.0f;
    float t = std::min(1.0f, arc / brush_.taperStart);
    t = t * t * (3.0f - 2.0f * t);
    const float m = clamp01(brush_.taperMin);
    return m + (1.0f - m) * t;
}

// Fingers report no real pressure. Slow, deliberate movement presses "harder";
// quick movement is lighter, so pressure dynamics still shape the line.
float StrokeSampler::pressureFor(float raw, float speed) {
    if (!noPressure_) return shapedPressure(raw);
    const float k = clamp01(brush_.fingerPressure);
    const float norm = std::min(1.0f, speed / kFastSpeed);
    const float target = 1.0f - k * 0.75f * norm;
    simPressure_ += (target - simPressure_) * 0.25f;
    return shapedPressure(simPressure_);
}

float StrokeSampler::rand01() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return float(rng_ & 0xFFFFFF) / float(0x1000000);
}

void StrokeSampler::emitDab(const P& p) {
    const int n = std::clamp(brush_.dabsPerStep, 1, 16);
    const bool varied = brush_.scatter > 0 || brush_.sizeJitter > 0 || brush_.opacityJitter > 0 ||
                        brush_.angleJitter > 0 || n > 1;
    if (!varied) { emitOne(p); return; }
    for (int i = 0; i < n; ++i) emitOne(p);
}

void StrokeSampler::emitOne(const P& p) {
    Dab d;
    d.x = p.pos.x;
    d.y = p.pos.y;
    d.radius = radiusAt(p);
    const float k = clamp01(brush_.pressureOpacity);
    d.opacityCap = clamp01(brush_.opacity) * ((1.0f - k) + k * p.pressure);
    d.flow = clamp01(brush_.flow);

    // Shape: base angle/roundness, then pen tilt flattens the dab and turns it
    // toward the pen's azimuth, like the side of a pencil lead.
    float angle = brush_.angle * (kPi / 180.0f);
    float round = std::clamp(brush_.roundness, 0.05f, 1.0f);
    const float tiltMag = std::min(kMaxTilt, p.tilt.length());
    if (brush_.tiltRoundness > 0 && tiltMag > 0.05f) {
        const float t = tiltMag / kMaxTilt;                       // 0 upright .. 1 flat
        round *= 1.0f - clamp01(brush_.tiltRoundness) * 0.8f * t;
        if (brush_.tiltFollowsAzimuth) angle = std::atan2(p.tilt.y, p.tilt.x) + kPi * 0.5f;
    }
    if (brush_.angleFollowsStroke) angle = dirAngle_ + brush_.angle * (kPi / 180.0f);
    d.angle = angle;
    d.roundness = std::max(0.05f, round);

    // Random variation (deterministic for a given stroke).
    if (brush_.sizeJitter > 0) d.radius *= 1.0f - clamp01(brush_.sizeJitter) * rand01();
    if (brush_.opacityJitter > 0) d.flow *= 1.0f - clamp01(brush_.opacityJitter) * rand01();
    if (brush_.angleJitter > 0) d.angle += (rand01() * 2 - 1) * kPi * clamp01(brush_.angleJitter);
    if (brush_.scatter > 0) {
        const float r = brush_.scatter * radiusAt(p) * 2.0f * std::sqrt(rand01());
        const float a = rand01() * 2 * kPi;
        d.x += std::cos(a) * r;
        d.y += std::sin(a) * r;
    }
    d.radius = std::max(0.25f, d.radius);
    ++dabCount_;
    sink_(d);
}

// Walks a quadratic Bezier a -> b (control point `control`) and drops dabs every
// `spacing` pixels of arc length, carrying the remainder across segments.
void StrokeSampler::emitSegment(P a, P control, P b) {
    const float approxLen = (control.pos - a.pos).length() + (b.pos - control.pos).length();
    if (approxLen <= 1e-4f) return;
    const int steps = std::max(2, int(std::ceil(approxLen / 0.5f)));  // 0.5px resolution
    P prev = a;
    for (int i = 1; i <= steps; ++i) {
        const P cur = lerp3(a, control, b, float(i) / float(steps));
        float segLen = (cur.pos - prev.pos).length();
        float done = 0;  // fraction of this sub-step already consumed
        for (;;) {
            // Size at the current point decides the spacing (thin parts get denser dabs).
            // Flat tips are spaced by their thin side, or the stroke edge turns saw-toothed.
            const float flat = std::clamp(brush_.roundness, 0.15f, 1.0f);
            const float spacing = std::max(0.5f, brush_.spacing * 2.0f * radiusAt(cur) * flat);
            const float need = spacing - distSinceDab_;
            const float remaining = segLen * (1.0f - done);
            if (remaining < need) {
                distSinceDab_ += remaining;
                break;
            }
            if (segLen > 1e-4f) dirAngle_ = std::atan2(cur.pos.y - prev.pos.y, cur.pos.x - prev.pos.x);
            done += need / std::max(segLen, 1e-6f);
            const float f = std::min(1.0f, done);
            P at;
            at.pos = prev.pos + (cur.pos - prev.pos) * f;
            at.pressure = prev.pressure + (cur.pressure - prev.pressure) * f;
            at.tilt = prev.tilt + (cur.tilt - prev.tilt) * f;
            at.speed = prev.speed + (cur.speed - prev.speed) * f;
            arc_ += distSinceDab_ + need;  // total distance since the previous dab
            taperScale_ = taperAt(arc_);
            emitDab(at);
            distSinceDab_ = 0;
        }
        prev = cur;
    }
}

void StrokeSampler::add(const InputSample& s) {
    if (count_ == 0) noPressure_ = s.pressure < 0.0f;
    P raw{{s.x, s.y}, noPressure_ ? 1.0f : shapedPressure(s.pressure), {s.tiltX, s.tiltY}, 0.0f};
    if (count_ == 0) {
        lastRaw_ = s;
        speed_ = 0;
        simPressure_ = 1.0f;
        arc_ = 0;
        taperScale_ = taperAt(0);
        smooth_ = raw;
        prev_ = cur_ = lastMid_ = raw;
        count_ = 1;
        emitDab(raw);  // a tap leaves a dot
        return;
    }
    // Speed from raw samples, smoothed so a single noisy sample can't spike the size.
    const double dt = s.timeMs - lastRaw_.timeMs;
    if (dt > 0.1) {
        const float inst = Vec2(s.x - lastRaw_.x, s.y - lastRaw_.y).length() / float(dt);
        speed_ += (std::min(inst, 20.0f) - speed_) * 0.3f;
    }
    lastRaw_ = s;
    raw.speed = speed_;
    if (noPressure_) raw.pressure = pressureFor(1.0f, speed_);

    // Stabilizer: the stabilized point follows the pen like it's pulled on a spring.
    const float st = clamp01(brush_.stabilization);
    const float k = 1.0f - 0.92f * std::sqrt(st);
    const float kp = std::max(k, 0.35f);
    smooth_.pos = smooth_.pos + (raw.pos - smooth_.pos) * k;
    smooth_.pressure = smooth_.pressure + (raw.pressure - smooth_.pressure) * kp;
    smooth_.tilt = smooth_.tilt + (raw.tilt - smooth_.tilt) * kp;
    smooth_.speed = raw.speed;

    prev_ = cur_;
    cur_ = smooth_;
    ++count_;
    P mid;  // midpoint of prev..cur
    mid.pos = (prev_.pos + cur_.pos) * 0.5f;
    mid.pressure = (prev_.pressure + cur_.pressure) * 0.5f;
    mid.tilt = (prev_.tilt + cur_.tilt) * 0.5f;
    mid.speed = (prev_.speed + cur_.speed) * 0.5f;
    emitSegment(lastMid_, prev_, mid);
    lastMid_ = mid;
}

void StrokeSampler::finish(bool exitTaper) {
    if (count_ == 0) return;
    P end{{lastRaw_.x, lastRaw_.y}, cur_.pressure, {lastRaw_.tiltX, lastRaw_.tiltY}, speed_};
    // (the pen lifting reports a pressure drop; the last reading is ignored)
    if (count_ > 1) emitSegment(lastMid_, cur_, end);
    if (count_ > 1 && exitTaper) emitTail();
    count_ = 0;
}

// Exit taper: the tip keeps travelling a little in the stroke's direction while it
// thins out, like a pen flicked off the paper. Its length grows with the lift speed,
// so a slow stop gets a short rounded tip and a quick flick a long fine one.
void StrokeSampler::emitTail() {
    if (brush_.taperEnd <= 0.5f || arc_ < 2.0f) return;
    const float speedK = std::clamp(speed_ / 1.2f, 0.2f, 1.0f);
    const float len = std::min(brush_.taperEnd * speedK, arc_ * 0.6f + 4.0f);
    if (len < 1.0f) return;
    const Vec2 dir{std::cos(dirAngle_), std::sin(dirAngle_)};
    P p = cur_;
    p.pos = Vec2(lastRaw_.x, lastRaw_.y);
    p.speed = speed_;
    const float startScale = taperScale_;
    const float m = clamp01(brush_.taperMin);
    float travelled = 0;
    for (int guard = 0; guard < 4096; ++guard) {
        const float t = travelled / len;
        const float s = 1.0f - t * t * (3.0f - 2.0f * t);
        taperScale_ = startScale * (m + (1.0f - m) * s);
        const float flat = std::clamp(brush_.roundness, 0.15f, 1.0f);
        const float step = std::max(0.5f, brush_.spacing * 2.0f * radiusAt(p) * flat);
        travelled += step;
        if (travelled > len) break;
        p.pos = p.pos + dir * step;
        emitDab(p);
    }
    taperScale_ = startScale;
}

}  // namespace drouin
