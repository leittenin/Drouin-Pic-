// Drouin Pic engine — core types.
// This header has no Android or GPU dependency: the engine core is portable C++17
// and is unit-tested on the host (see engine/tests).
#pragma once

#include <cstdint>
#include <cmath>
#include <functional>

namespace drouin {

constexpr int kTileSize = 256;                       // pixels per tile side
constexpr int kTilePixels = kTileSize * kTileSize;
constexpr int kTileBytes = kTilePixels * 4;          // RGBA8, premultiplied alpha

struct Vec2 {
    float x = 0, y = 0;
    Vec2() = default;
    Vec2(float x_, float y_) : x(x_), y(y_) {}
    Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
    float length() const { return std::sqrt(x * x + y * y); }
};

// Straight (non-premultiplied) colour, components 0..1.
struct Color {
    float r = 0, g = 0, b = 0, a = 1;
};

// Integer tile coordinate. Tiles may exist outside the canvas bounds only
// transiently; the engine clips all painting to the document rectangle.
struct TileKey {
    int32_t tx = 0, ty = 0;
    bool operator==(const TileKey& o) const { return tx == o.tx && ty == o.ty; }
    bool operator<(const TileKey& o) const { return ty < o.ty || (ty == o.ty && tx < o.tx); }
};

struct TileKeyHash {
    size_t operator()(const TileKey& k) const {
        return std::hash<uint64_t>()((uint64_t(uint32_t(k.tx)) << 32) | uint32_t(k.ty));
    }
};

inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

}  // namespace drouin
