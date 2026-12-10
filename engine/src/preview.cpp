#include "drouin/preview.h"

#include "drouin/document.h"

#include <algorithm>
#include <cmath>

namespace drouin {

std::vector<uint32_t> renderBrushPreview(const BrushParams& src, int w, int h, Color ink, Color under) {
    w = std::clamp(w, 8, kTileSize);
    h = std::clamp(h, 8, kTileSize);
    Document doc(w, h, {0, 0, 0, 0});

    // Fit the brush to the preview: keep its character, not its absolute size.
    BrushParams b = src;
    b.size = std::clamp(src.size, h * 0.10f, h * 0.42f);
    // Keep scattered dabs (spray) inside the preview.
    if (b.scatter > 0) b.scatter = std::min(b.scatter, (h * 0.22f) / std::max(1.0f, b.size));
    // Tapers keep their proportion to the brush, limited to the preview's width.
    const float k = b.size / std::max(0.5f, src.size);
    b.taperStart = std::min(src.taperStart * k, w * 0.3f);
    b.taperEnd = std::min(src.taperEnd * k, w * 0.12f);
    b.stabilization = 0;  // the sample path is already smooth
    b.color = ink;
    b.tool = BlendTool::Paint;
    const bool wet = b.wetMix > 0 || b.smudge;

    auto stroke = [&](const BrushParams& p, float y0, float amp, float tilt) {
        doc.beginStroke(p);
        const int n = 90;
        for (int i = 0; i <= n; ++i) {
            const float t = float(i) / n;
            const float x = w * (0.08f + 0.84f * t);
            const float y = h * 0.5f + y0 + std::sin(t * 6.2832f) * amp;
            // pressure ramps up then eases off, like a real stroke
            const float pressure = std::clamp(std::sin(t * 3.1416f) * 1.1f, 0.12f, 1.0f);
            doc.strokeInput({x, y, pressure, tilt, tilt * 0.4f, i * 7.0});
        }
        doc.endStroke();
    };

    if (wet) {
        // A short band of the same ink for the wet brush to pick up and drag, so every
        // icon in the library reads in one colour. Smudge-only brushes have no paint of
        // their own: the band is solid so the smear is clearly visible; paint brushes get
        // a faint band (their own stroke stays the main thing).
        BrushParams base;
        base.size = h * 0.42f;
        base.hardness = 0.85f;
        base.pressureSize = 0;
        base.stabilization = 0;
        base.color = under;
        base.opacity = src.smudge ? 1.0f : 0.3f;
        doc.beginStroke(base);
        for (int i = 0; i <= 20; ++i) doc.strokeInput({w * (0.30f + 0.25f * i / 20.0f), h * 0.5f, 1, 0, 0, i * 8.0});
        doc.endStroke();
    }
    stroke(b, 0, h * 0.18f, b.tiltRoundness > 0 ? 0.7f : 0.0f);

    std::vector<uint32_t> out(size_t(w) * h, 0);
    const Layer* layer = doc.layers().front().get();
    TilePtr t = layer->tile({0, 0});
    if (!t) return out;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t* p = &t->px[(y * kTileSize + x) * 4];
            const int a = p[3];
            if (!a) continue;
            const int r = std::min(255, p[0] * 255 / a), g = std::min(255, p[1] * 255 / a), bl = std::min(255, p[2] * 255 / a);
            out[size_t(y) * w + x] = (uint32_t(a) << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(bl);
        }
    return out;
}

}  // namespace drouin
