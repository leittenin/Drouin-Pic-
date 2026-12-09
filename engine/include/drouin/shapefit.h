// Shape correction ("hold to snap"): recognises a hand-drawn line, ellipse or circle.
#pragma once

#include "core.h"

#include <vector>

namespace drouin {

struct ShapeFit {
    enum Kind { None = 0, Line = 1, Ellipse = 2, Circle = 3 };
    Kind kind = None;
    Vec2 a, b;            // line: end points
    Vec2 center;          // ellipse/circle
    float rx = 0, ry = 0; // radii (circle: rx == ry)
    float angle = 0;      // rotation of the rx axis, radians
    float startAngle = 0; // parametric angle where the stroke began (so the shape starts there)
    int direction = 1;    // +1 / -1: the way the stroke went around
    float error = 0;      // mean relative distance of the stroke from the shape
};

// strict = automatic correction on release: only clearly intended shapes are accepted.
// Otherwise (the pen was held still at the end) the user asked for a shape: be lenient.
ShapeFit fitShape(const std::vector<Vec2>& points, bool strict);

}  // namespace drouin
