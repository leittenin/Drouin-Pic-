// File export: PSD (layers, groups, masks, blend modes, clipping, opacity,
// visibility; PackBits-compressed) and TIFF (baseline RGBA, PackBits).
// PNG/JPEG/WebP/PDF are produced on Android from flattenRGBA() with the platform
// encoders; these two formats have no platform encoder, so the engine writes them.
#pragma once

#include "document.h"

#include <cstdint>
#include <string>
#include <vector>

namespace drouin {

bool writePsd(const Document& doc, const std::string& path, float dpi, std::string* error);

// rgba: straight-alpha RGBA8, w*h*4 bytes.
bool writeTiff(const uint8_t* rgba, int w, int h, float dpi, const std::string& path, std::string* error);

// PackBits (Apple/TIFF/PSD RLE) of one row; exposed for tests.
void packBits(const uint8_t* src, int n, std::vector<uint8_t>& out);

}  // namespace drouin
