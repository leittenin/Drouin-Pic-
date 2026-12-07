// Turns raw pointer samples into evenly spaced brush dabs.
//
// Pipeline: raw input -> stabilizer (exponential pull) -> quadratic midpoint curve
// -> arc-length sampling at the brush spacing -> dabs. Pressure is shaped by the
// brush's pressure curve and interpolated along the curve, so dabs between two
// input samples get smoothly varying size and opacity.
#pragma once

#include "brush.h"

#include <functional>

namespace drouin {

struct InputSample {
    float x = 0, y = 0;        // canvas pixels
    float pressure = 1.0f;     // 0..1; negative = the device has no pressure (finger)
    float tiltX = 0, tiltY = 0;// radians, 0 when the device has no tilt
    double timeMs = 0;
};

struct Dab {
    float x = 0, y = 0;
    float radius = 1.0f;       // canvas pixels (major semi-axis)
    float angle = 0.0f;        // radians
    float roundness = 1.0f;    // minor/major axis ratio
    float opacityCap = 1.0f;   // max coverage for this stroke at this point
    float flow = 1.0f;         // coverage added by this dab
};

class StrokeSampler {
public:
    using DabSink = std::function<void(const Dab&)>;

    StrokeSampler(const BrushParams& brush, DabSink sink);

    void add(const InputSample& s);
    // Finishes the stroke: catches up from the stabilized position to the last raw
    // sample so heavy stabilization does not leave the end of the line short.
    void finish(bool exitTaper = true);  // prediction ghosts finish without the exit taper

    int dabCount() const { return dabCount_; }

private:
    // A point on the stabilized path. tilt is (x, y) tilt vector, speed in px/ms.
    struct P { Vec2 pos; float pressure; Vec2 tilt; float speed; };
    float dirAngle_ = 0;     // current stroke direction (radians)
    static P lerp3(const P& a, const P& c, const P& b, float t);

    float shapedPressure(float p) const;
    float radiusAt(const P& p) const;
    void emitSegment(P a, P control, P b);
    void emitDab(const P& p);
    void emitOne(const P& p);

public:
    // Replaces where dabs go (used to run a copy of the sampler for prediction).
    void setSink(DabSink sink) { sink_ = std::move(sink); }
    StrokeSampler(const StrokeSampler&) = default;
    StrokeSampler& operator=(const StrokeSampler&) = default;

private:
    float rand01();          // deterministic per stroke (xorshift)
    uint32_t rng_ = 0x9E3779B9u;
    float speed_ = 0;        // smoothed raw speed, px/ms
    bool noPressure_ = false;// finger: pressure comes from speed
    float simPressure_ = 1;  // smoothed simulated pressure
    float taperScale_ = 1;   // current taper multiplier on the radius
    float arc_ = 0;          // arc length travelled by the dab cursor (for the entry taper)
    float taperAt(float arc) const;
    float pressureFor(float raw, float speed);
    void emitTail();

    BrushParams brush_;
    DabSink sink_;
    int count_ = 0;          // stabilized points received
    P smooth_{};             // stabilizer state
    P prev_{}, cur_{};       // last two stabilized points
    P lastMid_{};            // where the previous curve segment ended
    InputSample lastRaw_{};
    float distSinceDab_ = 0; // arc length travelled since the last dab
    int dabCount_ = 0;
};

}  // namespace drouin
