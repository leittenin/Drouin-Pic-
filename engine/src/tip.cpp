#include "drouin/brush.h"

#include <algorithm>
#include <cmath>

namespace drouin {

std::shared_ptr<const BrushTip> BrushTip::fromGray(const uint8_t* gray, int w, int h, int maxSize) {
    if (!gray || w <= 0 || h <= 0) return nullptr;
    // Centre the image in a square, then reduce it (area average) if it is too big.
    const int n = std::max(w, h);
    std::vector<float> sq(size_t(n) * n, 0.0f);
    const int ox = (n - w) / 2, oy = (n - h) / 2;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) sq[size_t(y + oy) * n + x + ox] = gray[size_t(y) * w + x] * (1.0f / 255.0f);
    int size = n;
    std::vector<float> base = std::move(sq);
    if (n > maxSize) {
        size = maxSize;
        std::vector<float> out(size_t(size) * size, 0.0f);
        const float k = float(n) / float(size);
        for (int y = 0; y < size; ++y) {
            const float sy0 = y * k, sy1 = (y + 1) * k;
            for (int x = 0; x < size; ++x) {
                const float sx0 = x * k, sx1 = (x + 1) * k;
                double acc = 0, area = 0;
                for (int yy = int(sy0); yy < int(std::ceil(sy1)) && yy < n; ++yy) {
                    const float wy = std::min(sy1, float(yy + 1)) - std::max(sy0, float(yy));
                    for (int xx = int(sx0); xx < int(std::ceil(sx1)) && xx < n; ++xx) {
                        const float wx = std::min(sx1, float(xx + 1)) - std::max(sx0, float(xx));
                        acc += base[size_t(yy) * n + xx] * wx * wy;
                        area += wx * wy;
                    }
                }
                out[size_t(y) * size + x] = area > 0 ? float(acc / area) : 0.0f;
            }
        }
        base = std::move(out);
    }
    auto tip = std::make_shared<BrushTip>();
    tip->size = size;
    std::vector<float> cur = std::move(base);
    int s = size;
    while (true) {
        std::vector<uint8_t> lv(size_t(s) * s);
        for (size_t i = 0; i < lv.size(); ++i) lv[i] = uint8_t(std::clamp(cur[i], 0.0f, 1.0f) * 255.0f + 0.5f);
        tip->levels.push_back(std::move(lv));
        if (s <= 1) break;
        const int ns = std::max(1, s / 2);
        std::vector<float> nx(size_t(ns) * ns, 0.0f);
        for (int y = 0; y < ns; ++y)
            for (int x = 0; x < ns; ++x) {
                float a = 0;
                int c = 0;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dx = 0; dx < 2; ++dx) {
                        const int sx = x * 2 + dx, sy = y * 2 + dy;
                        if (sx < s && sy < s) { a += cur[size_t(sy) * s + sx]; ++c; }
                    }
                nx[size_t(y) * ns + x] = c ? a / c : 0.0f;
            }
        cur = std::move(nx);
        s = ns;
    }
    return tip;
}

int BrushTip::levelFor(float dabDiameter) const {
    if (levels.empty()) return 0;
    const float ratio = float(size) / std::max(1.0f, dabDiameter);
    int l = ratio > 1.0f ? int(std::floor(std::log2(ratio))) : 0;
    return std::clamp(l, 0, int(levels.size()) - 1);
}

float BrushTip::sample(float u, float v, int level) const {
    if (u <= -1.0f || u >= 1.0f || v <= -1.0f || v >= 1.0f || levels.empty()) return 0.0f;
    level = std::clamp(level, 0, int(levels.size()) - 1);
    const int s = std::max(1, size >> level);
    const std::vector<uint8_t>& px = levels[size_t(level)];
    const float x = (u + 1.0f) * 0.5f * s - 0.5f, y = (v + 1.0f) * 0.5f * s - 0.5f;
    const int x0 = int(std::floor(x)), y0 = int(std::floor(y));
    const float fx = x - x0, fy = y - y0;
    auto at = [&](int xx, int yy) -> float {
        if (xx < 0 || yy < 0 || xx >= s || yy >= s) return 0.0f;
        return px[size_t(yy) * s + xx];
    };
    const float top = at(x0, y0) + (at(x0 + 1, y0) - at(x0, y0)) * fx;
    const float bot = at(x0, y0 + 1) + (at(x0 + 1, y0 + 1) - at(x0, y0 + 1)) * fx;
    return (top + (bot - top) * fy) * (1.0f / 255.0f);
}

}  // namespace drouin
