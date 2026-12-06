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
    float pressure = 1.0f;     // 0..1 (fingers report 1.0)
    float tiltX = 0, tiltY = 0;// radians, 0 when the device has no tilt
    double timeMs = 0;
};

struct Dab {
    float x = 0, y = 0;
    float radius = 1.0f;       // canvas pixels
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
    void finish();

    int dabCount() const { return dabCount_; }

private:
    struct P { Vec2 pos; float pressure; };

    float shapedPressure(float p) const;
    float radiusAt(float pressure) const;
    void emitSegment(P a, P control, P b);
    void emitDab(Vec2 pos, float pressure);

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
