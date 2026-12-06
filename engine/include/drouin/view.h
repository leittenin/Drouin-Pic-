// Canvas <-> screen transform: zoom, rotation and pan.
// screen = pan + Rotate(rotation) * (canvas * zoom)
#pragma once

#include "core.h"

namespace drouin {

class ViewTransform {
public:
    float zoom() const { return zoom_; }
    float rotation() const { return rotation_; }  // radians
    Vec2 pan() const { return pan_; }

    Vec2 canvasToScreen(Vec2 c) const;
    Vec2 screenToCanvas(Vec2 s) const;

    // Fits the whole canvas in the screen with a margin, rotation reset.
    void fit(float screenW, float screenH, float canvasW, float canvasH, float marginPx = 24.0f);

    // Two-finger gesture step: the canvas point under `fromMid` moves to `toMid`,
    // zoom is multiplied by `scale` and rotation increases by `deltaRotation`.
    void applyGesture(Vec2 fromMid, Vec2 toMid, float scale, float deltaRotation);

    // Column-major 3x3 matrix mapping canvas pixels to normalized device coordinates.
    void toNdcMatrix(float screenW, float screenH, float out[9]) const;

    static constexpr float kMinZoom = 0.02f;
    static constexpr float kMaxZoom = 64.0f;

private:
    float zoom_ = 1.0f;
    float rotation_ = 0.0f;
    Vec2 pan_{0, 0};
};

}  // namespace drouin
