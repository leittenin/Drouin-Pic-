// Canvas <-> screen transform: zoom, rotation, pan and horizontal mirroring.
// screen = pan + Rotate(rotation) * (M(canvas) * zoom), where M mirrors x around
// the canvas centre when the view is flipped. Mirroring is a view setting only:
// the document is never changed.
#pragma once

#include "core.h"

namespace drouin {

class ViewTransform {
public:
    float zoom() const { return zoom_; }
    float rotation() const { return rotation_; }  // radians, as displayed (after snapping)
    Vec2 pan() const { return pan_; }
    bool mirrored() const { return mirrored_; }

    void setCanvasSize(float w, float h) { canvasW_ = w; canvasH_ = h; }

    Vec2 canvasToScreen(Vec2 c) const;
    Vec2 screenToCanvas(Vec2 s) const;

    // Fits the whole canvas in the screen with a margin, rotation reset.
    void fit(float screenW, float screenH, float marginPx = 24.0f);
    // Sets an absolute zoom keeping the canvas point under `screenAnchor` fixed.
    void setZoomAt(float zoom, Vec2 screenAnchor);
    // Rotation back to 0 keeping the canvas point under `screenAnchor` fixed.
    void resetRotationAt(Vec2 screenAnchor);
    // Flips the view; what is under `screenAnchor` stays there.
    void setMirroredAt(bool mirrored, Vec2 screenAnchor);

    // Two-finger gesture step: the canvas point under `fromMid` moves to `toMid`,
    // zoom is multiplied by `scale` and rotation increases by `deltaRotation`.
    // Rotation snaps to multiples of 90° within kSnap while the gesture lasts.
    void applyGesture(Vec2 fromMid, Vec2 toMid, float scale, float deltaRotation);
    void endGesture() { rawRotation_ = rotation_; }

    // Column-major 3x3 matrix mapping canvas pixels to normalized device coordinates.
    void toNdcMatrix(float screenW, float screenH, float out[9]) const;

    static constexpr float kMinZoom = 0.02f;
    static constexpr float kMaxZoom = 64.0f;
    static constexpr float kSnap = 0.07f;  // ~4°

private:
    Vec2 mirror(Vec2 c) const { return mirrored_ ? Vec2(canvasW_ - c.x, c.y) : c; }
    void keepAnchor(Vec2 canvasPoint, Vec2 screenPoint);

    float zoom_ = 1.0f;
    float rotation_ = 0.0f;
    float rawRotation_ = 0.0f;  // unsnapped accumulation during a gesture
    Vec2 pan_{0, 0};
    bool mirrored_ = false;
    float canvasW_ = 1, canvasH_ = 1;
};

}  // namespace drouin
