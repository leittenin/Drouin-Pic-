// Native project format (.dpic).
//
// Layout: 8-byte signature "DPIC\r\n\x1a\n", then chunks, PNG-style:
//   [type: 4 ASCII bytes][length: u32 LE][payload][crc32 of type+payload: u32 LE]
// Chunks (version 1):
//   HEAD  width i32, height i32, background 4xf32, activeLayerId u32, formatVersion u32
//   LAYR  id u32, opacity f32, visible u8, nameLen u32, name UTF-8,
//         [v2] blend u8, alphaLock u8, clipped u8, hasMask u8
//         [v3] isGroup u8, collapsed u8, parent u32
//   TILE  layerId u32, tx i32, ty i32, zlib-compressed premultiplied RGBA8 tile
//   MASK  [v2] same layout as TILE, for the layer mask
//   AUDI  [optional] animation soundtrack: the original audio file's bytes
//   META  [optional] app data as UTF-8 (animation settings, JSON)
//   IEND  empty
// Readers skip unknown chunk types, so newer files stay readable by older code
// where possible. Writing goes to "<path>.tmp" then renames, so a crash during save
// never destroys the previous file.
#pragma once

#include "document.h"

#include <memory>
#include <string>

namespace drouin {

constexpr uint32_t kFormatVersion = 3;

bool saveDocument(const DocumentSnapshot& snap, const std::string& path, std::string* error);
std::unique_ptr<Document> loadDocument(const std::string& path, std::string* error);

}  // namespace drouin
