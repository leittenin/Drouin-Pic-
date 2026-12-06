// Brush previews rendered by the real engine.
//
// The brush library shows each brush with a sample stroke painted by the same
// code that paints on the canvas, so grain, bristles, scatter, tilt and wet
// mixing all show up exactly as they will behave.
#pragma once

#include "brush.h"

#include <cstdint>
#include <vector>

namespace drouin {

// Paints an S-shaped sample stroke with rising/falling pressure into a w x h
// transparent image (w, h <= 256) and returns straight-alpha ARGB pixels.
// `ink` is the stroke colour; wet and smudge brushes get a base stroke in
// `under` first so their mixing is visible.
std::vector<uint32_t> renderBrushPreview(const BrushParams& brush, int w, int h, Color ink, Color under);

}  // namespace drouin
