// Raster layer stored as sparse 256x256 tiles.
//
// Tiles are immutable once a stroke ends: a stroke never writes into a tile that
// history or a save snapshot may be holding. On the first touch of a tile during a
// stroke the engine records the old pointer in history and installs a fresh copy
// (see Document). This gives cheap undo (only touched tiles are kept) and lets the
// autosave thread compress a snapshot without locking the painting thread.
#pragma once

#include "core.h"

#include <array>
#include <memory>
#include <string>
#include <unordered_map>

namespace drouin {

struct Tile {
    std::array<uint8_t, kTileBytes> px{};  // premultiplied RGBA8, zero = transparent
    bool isEmpty() const;
};

using TilePtr = std::shared_ptr<Tile>;
using TileMap = std::unordered_map<TileKey, TilePtr, TileKeyHash>;

class Layer {
public:
    explicit Layer(uint32_t id, std::string name) : id_(id), name_(std::move(name)) {}

    uint32_t id() const { return id_; }
    const std::string& name() const { return name_; }
    void setName(std::string n) { name_ = std::move(n); }

    float opacity() const { return opacity_; }
    void setOpacity(float o) { opacity_ = clamp01(o); }
    bool visible() const { return visible_; }
    void setVisible(bool v) { visible_ = v; }

    // Returns nullptr when the tile has never been painted (fully transparent).
    TilePtr tile(TileKey k) const;
    // Replaces the tile pointer (nullptr removes it). Returns the previous pointer.
    TilePtr exchange(TileKey k, TilePtr t);

    const TileMap& tiles() const { return tiles_; }
    size_t tileCount() const { return tiles_.size(); }

private:
    uint32_t id_;
    std::string name_;
    float opacity_ = 1.0f;
    bool visible_ = true;
    TileMap tiles_;
};

}  // namespace drouin
