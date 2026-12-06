#include "drouin/view.h"

#include <algorithm>
#include <cmath>

namespace drouin {

namespace {
constexpr float kPi = 3.14159265358979f;

float wrapAngle(float a) {
    while (a > kPi) a -= 2 * kPi;
    while (a <= -kPi) a += 2 * kPi;
    return a;
}

float snapAngle(float a, float snap) {
    const float quarter = kPi * 0.5f;
    const float nearest = std::round(a / quarter) * quarter;
    return std::fabs(a - nearest) <= snap ? wrapAngle(nearest) : a;
}
}  // namespace

Vec2 ViewTransform::canvasToScreen(Vec2 c) const {
    c = mirror(c);
    const float cs = std::cos(rotation_), sn = std::sin(rotation_);
    const float x = c.x * zoom_, y = c.y * zoom_;
    return {pan_.x + x * cs - y * sn, pan_.y + x * sn + y * cs};
}

Vec2 ViewTransform::screenToCanvas(Vec2 s) const {
    const float cs = std::cos(rotation_), sn = std::sin(rotation_);
    const float x = s.x - pan_.x, y = s.y - pan_.y;
    return mirror({(x * cs + y * sn) / zoom_, (-x * sn + y * cs) / zoom_});
}

void ViewTransform::keepAnchor(Vec2 canvasPoint, Vec2 screenPoint) {
    pan_ = {0, 0};
    pan_ = screenPoint - canvasToScreen(canvasPoint);
}

void ViewTransform::fit(float sw, float sh, float margin) {
    const float aw = std::max(1.0f, sw - 2 * margin), ah = std::max(1.0f, sh - 2 * margin);
    zoom_ = std::clamp(std::min(aw / canvasW_, ah / canvasH_), kMinZoom, kMaxZoom);
    rotation_ = rawRotation_ = 0;
    keepAnchor({canvasW_ * 0.5f, canvasH_ * 0.5f}, {sw * 0.5f, sh * 0.5f});
}

void ViewTransform::setZoomAt(float z, Vec2 anchor) {
    const Vec2 c = screenToCanvas(anchor);
    zoom_ = std::clamp(z, kMinZoom, kMaxZoom);
    keepAnchor(c, anchor);
}

void ViewTransform::resetRotationAt(Vec2 anchor) {
    const Vec2 c = screenToCanvas(anchor);
    rotation_ = rawRotation_ = 0;
    keepAnchor(c, anchor);
}

void ViewTransform::setMirroredAt(bool m, Vec2 anchor) {
    const Vec2 c = screenToCanvas(anchor);
    mirrored_ = m;
    keepAnchor(c, anchor);
}

void ViewTransform::applyGesture(Vec2 fromMid, Vec2 toMid, float scale, float dRot) {
    const Vec2 anchor = screenToCanvas(fromMid);
    zoom_ = std::clamp(zoom_ * scale, kMinZoom, kMaxZoom);
    rawRotation_ = wrapAngle(rawRotation_ + dRot);
    rotation_ = snapAngle(rawRotation_, kSnap);
    keepAnchor(anchor, toMid);
}

void ViewTransform::toNdcMatrix(float sw, float sh, float m[9]) const {
    const float cs = std::cos(rotation_) * zoom_, sn = std::sin(rotation_) * zoom_;
    // canvas -> mirrored canvas: x' = s*x + t   (s = -1, t = canvasW when mirrored)
    const float s = mirrored_ ? -1.0f : 1.0f, t = mirrored_ ? canvasW_ : 0.0f;
    // mirrored canvas -> screen: [cs -sn px; sn cs py]; screen -> ndc: 2x/sw-1, 1-2y/sh
    const float ax = 2.0f / sw, ay = -2.0f / sh;
    m[0] = cs * s * ax;  m[1] = sn * s * ay;  m[2] = 0;
    m[3] = -sn * ax;     m[4] = cs * ay;      m[5] = 0;
    m[6] = (pan_.x + cs * t) * ax - 1.0f;
    m[7] = (pan_.y + sn * t) * ay + 1.0f;
    m[8] = 1;
}

}  // namespace drouin
