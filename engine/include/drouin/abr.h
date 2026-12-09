// Photoshop brush files (.abr): old v1/v2 and CS+ (v6, v7, v10) with sampled tips.
// Reads the tip images and, when the file has them, names and basic settings.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace drouin {

struct AbrBrush {
    std::string name;            // UTF-8 ("" when the file has none)
    int width = 0, height = 0;   // tip image (0 = computed round brush)
    std::vector<uint8_t> gray;   // 255 = full paint
    float diameter = -1;         // pixels (-1 = not in the file)
    float spacing = -1;          // fraction of the diameter (-1 = not in the file)
    float angle = 0;             // degrees
    float roundness = 1;         // 0..1
    float hardness = -1;         // computed brushes, 0..1
};

// Returns false when the data isn't a brush file this reader understands.
bool readAbr(const uint8_t* data, size_t len, std::vector<AbrBrush>& out, std::string* error);

}  // namespace drouin
