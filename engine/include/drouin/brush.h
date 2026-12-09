// Brush parameters and dab shape.
//
// Brushes are data, not code: every brush in the library will be a BrushParams
// (plus, later, texture references) that can be serialized, edited, imported and
// exported without touching the engine.
#pragma once

#include "core.h"

#include <memory>
#include <vector>

namespace drouin {

enum class BlendTool : uint8_t {
    Paint = 0,   // source-over with the brush colour
    Erase = 1,   // removes alpha (destination-out)
};

// Stamp brush tip: a grayscale image (255 = full paint) used as the dab shape instead
// of the round falloff. Stored square (padded) with a mip pyramid, so a big tip drawn
// small stays smooth instead of aliasing.
struct BrushTip {
    int size = 0;                              // level 0 is size x size
    std::vector<std::vector<uint8_t>> levels;  // level n is (size >> n) square
    // gray: w x h, one byte per pixel. Larger tips are reduced to maxSize.
    static std::shared_ptr<const BrushTip> fromGray(const uint8_t* gray, int w, int h, int maxSize = 512);
    // Coverage 0..1 at (u, v) in -1..1 across the tip, on the level for a dab of
    // `dabDiameter` pixels (bilinear, 0 outside).
    float sample(float u, float v, int level) const;
    int levelFor(float dabDiameter) const;
};

struct BrushParams {
    float size = 24.0f;            // diameter in canvas pixels at full pressure
    float opacity = 1.0f;          // maximum coverage a single stroke can reach (0..1)
    float flow = 1.0f;             // coverage added per dab (0..1)
    float hardness = 0.8f;         // 0 = very soft edge, 1 = hard edge
    float spacing = 0.12f;         // distance between dabs as a fraction of the diameter
    float pressureSize = 1.0f;     // how much pressure drives size (0..1)
    float pressureOpacity = 0.0f;  // how much pressure drives opacity (0..1)
    float minSizeFraction = 0.08f; // size at zero pressure, as a fraction of size
    float pressureGamma = 1.0f;    // pressure response curve (<1 softer, >1 firmer)
    float stabilization = 0.25f;   // 0 = raw input, 1 = heavy smoothing
    float angle = 0.0f;            // dab rotation in degrees (canvas space)
    float roundness = 1.0f;        // 1 = circle, smaller = flatter ellipse (min 0.05)
    float tiltRoundness = 0.0f;    // how much pen tilt flattens the dab (0..1)
    bool tiltFollowsAzimuth = true;// with tilt, the dab turns to where the pen points
    float velocitySize = 0.0f;     // -1..1: >0 faster strokes get thinner, <0 thicker
    // Texture and variation (pencil grain, charcoal, chalk, spray...)
    float grain = 0.0f;            // 0..1, how much the paper grain eats into the dab
    float grainScale = 1.0f;       // grain size multiplier (0.25..4)
    float scatter = 0.0f;          // random offset, in diameters (0..3)
    float sizeJitter = 0.0f;       // 0..1 random size reduction per dab
    float opacityJitter = 0.0f;    // 0..1 random flow reduction per dab
    float angleJitter = 0.0f;      // 0..1 => up to +-180 degrees
    int dabsPerStep = 1;           // extra dabs per spacing step (spray), 1..16
    // Wet media (oil / blending): the brush picks up colour already on the canvas.
    float wetMix = 0.0f;           // 0 = dry, 1 = the dab colour comes mostly from the canvas
    float paintLoad = 1.0f;        // 1 = never runs out; lower = paint fades along the stroke
    bool smudge = false;           // pure smudge: drags existing colour, adds none
    float bristles = 0.0f;         // 0..1 strength of bristle streaks across the tip
    bool angleFollowsStroke = false;  // the tip turns with the stroke direction
    // Colour dynamics: random variation of the brush colour (0..1 each).
    float hueJitter = 0.0f;        // up to +-180 degrees
    float satJitter = 0.0f;
    float valJitter = 0.0f;
    bool colorJitterPerStroke = false;  // vary once per stroke instead of every dab
    // Stroke shape: thin entry and exit, like a real pen or brush touching down and lifting.
    float taperStart = 0.0f;       // length of the entry taper, canvas px (0 = none)
    float taperEnd = 0.0f;         // length of the exit taper, canvas px (0 = none)
    float taperMin = 0.1f;         // size at the very tip, fraction of the full size
    // Devices without pressure (fingers): pressure is simulated from speed.
    float fingerPressure = 0.6f;   // 0 = constant, 1 = strong (slow = full, fast = light)
    std::shared_ptr<const BrushTip> tip;  // stamp shape (null = round brush with hardness)
    Color color{0.08f, 0.08f, 0.1f, 1.0f};
    BlendTool tool = BlendTool::Paint;
};

// Coverage of a round dab at normalized distance t = d / radius (0 centre, 1 edge),
// before anti-aliasing. Hardness moves the start of the falloff outwards.
inline float dabFalloff(float t, float hardness) {
    if (t >= 1.0f) return 0.0f;
    const float inner = clamp01(hardness) * 0.98f;
    if (t <= inner) return 1.0f;
    float u = (t - inner) / (1.0f - inner);  // 0..1 across the soft band
    u = 1.0f - u;
    return u * u * (3.0f - 2.0f * u);        // smoothstep
}

}  // namespace drouin
