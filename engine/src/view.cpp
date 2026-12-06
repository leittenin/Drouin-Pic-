#include "drouin/view.h"

#include <algorithm>
#include <cmath>

namespace drouin {

Vec2 ViewTransform::canvasToScreen(Vec2 c) const {
    const float cs = std::cos(rotation_), sn = std::sin(rotation_);
    const float x = c.x * zoom_, y = c.y * zoom_;
    return {pan_.x + x * cs - y * sn, pan_.y + x * sn + y * cs};
}

Vec2 ViewTransform::screenToCanvas(Vec2 s) const {
    const float cs = std::cos(rotation_), sn = std::sin(rotation_);
    const float x = s.x - pan_.x, y = s.y - pan_.y;
    return {(x * cs + y * sn) / zoom_, (-x * sn + y * cs) / zoom_};
}

void ViewTransform::fit(float sw, float sh, float cw, float ch, float margin) {
    const float aw = std::max(1.0f, sw - 2 * margin), ah = std::max(1.0f, sh - 2 * margin);
    zoom_ = std::clamp(std::min(aw / cw, ah / ch), kMinZoom, kMaxZoom);
    rotation_ = 0;
    pan_ = {(sw - cw * zoom_) * 0.5f, (sh - ch * zoom_) * 0.5f};
}

void ViewTransform::applyGesture(Vec2 fromMid, Vec2 toMid, float scale, float dRot) {
    const Vec2 anchor = screenToCanvas(fromMid);
    zoom_ = std::clamp(zoom_ * scale, kMinZoom, kMaxZoom);
    rotation_ += dRot;
    // keep rotation in (-pi, pi]
    const float pi = 3.14159265358979f;
    while (rotation_ > pi) rotation_ -= 2 * pi;
    while (rotation_ <= -pi) rotation_ += 2 * pi;
    // Solve pan so that anchor lands on toMid.
    pan_ = {0, 0};
    const Vec2 p = canvasToScreen(anchor);
    pan_ = toMid - p;
}

void ViewTransform::toNdcMatrix(float sw, float sh, float m[9]) const {
    const float cs = std::cos(rotation_) * zoom_, sn = std::sin(rotation_) * zoom_;
    // canvas -> screen: [cs -sn px; sn cs py]
    // screen -> ndc: x' = 2x/sw - 1, y' = 1 - 2y/sh
    const float ax = 2.0f / sw, ay = -2.0f / sh;
    m[0] = cs * ax;  m[1] = sn * ay;  m[2] = 0;
    m[3] = -sn * ax; m[4] = cs * ay;  m[5] = 0;
    m[6] = pan_.x * ax - 1.0f; m[7] = pan_.y * ay + 1.0f; m[8] = 1;
}

}  // namespace drouin
