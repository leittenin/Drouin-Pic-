// Raster layer stored as sparse 256x256 tiles, with an optional mask.
//
// Tiles are immutable once a stroke ends: a stroke never writes into a tile that
// history or a save snapshot may be holding. On the first touch of a tile during a
// stroke the engine records the old pointer in history and installs a fresh copy
// (see Document). This gives cheap undo (only touched tiles are kept), cheap layer
// snapshots (copying a layer copies pointers, not pixels) and lets the autosave
// thread compress a snapshot without locking the painting thread.
//
// Mask tiles reuse the Tile type; the mask value is stored in every channel
// (grey). A missing mask tile means "fully visible" (255).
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
    bool isFull() const;                   // every alpha byte == 255
};

using TilePtr = std::shared_ptr<Tile>;
using TileMap = std::unordered_map<TileKey, TilePtr, TileKeyHash>;

// Layer blend modes. Values are stored in files: only append, never reorder.
// Formulas follow the W3C Compositing spec (separable modes B(Cs, Cd) and the
// non-separable Hue/Saturation/Color/Luminosity), on premultiplied colour —
// see blend.h; the GPU shader implements the very same functions.
enum class BlendMode : uint8_t {
    Normal = 0, Multiply = 1, Screen = 2, Add = 3, Lighten = 4,
    Darken = 5, Overlay = 6, SoftLight = 7, HardLight = 8, ColorDodge = 9, ColorBurn = 10,
    LinearBurn = 11, Difference = 12, Exclusion = 13, Subtract = 14, Divide = 15,
    Hue = 16, Saturation = 17, Color = 18, Luminosity = 19,
};
constexpr int kBlendModeCount = 20;

enum class Channel : uint8_t { Color = 0, Mask = 1 };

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
    BlendMode blend() const { return blend_; }
    void setBlend(BlendMode b) { blend_ = b; }
    bool alphaLocked() const { return alphaLock_; }
    void setAlphaLocked(bool v) { alphaLock_ = v; }
    // Clipping: this layer only shows where the nearest non-clipped layer below has alpha.
    bool clipped() const { return clip_; }
    void setClipped(bool v) { clip_ = v; }
    bool hasMask() const { return hasMask_; }
    void setHasMask(bool v) { hasMask_ = v; if (!v) mask_.clear(); }
    // Groups: a group is an entry with no pixels; its children sit directly below
    // it in the document's flat list and point to it through parent().
    bool isGroup() const { return group_; }
    void setGroup(bool v) { group_ = v; }
    uint32_t parent() const { return parent_; }  // 0 = top level
    void setParent(uint32_t p) { parent_ = p; }
    bool collapsed() const { return collapsed_; }  // UI state, saved with the file
    void setCollapsed(bool v) { collapsed_ = v; }

    // Returns nullptr when the tile does not exist (transparent / mask fully visible).
    TilePtr tile(TileKey k, Channel ch = Channel::Color) const;
    // Replaces the tile pointer (nullptr removes it). Returns the previous pointer.
    TilePtr exchange(TileKey k, TilePtr t, Channel ch = Channel::Color);

    const TileMap& tiles(Channel ch = Channel::Color) const { return ch == Channel::Color ? tiles_ : mask_; }
    size_t tileCount() const { return tiles_.size(); }
    void clearPixels() { tiles_.clear(); }

private:
    TileMap& map(Channel ch) { return ch == Channel::Color ? tiles_ : mask_; }
    uint32_t id_;
    std::string name_;
    float opacity_ = 1.0f;
    bool visible_ = true;
    BlendMode blend_ = BlendMode::Normal;
    bool alphaLock_ = false;
    bool clip_ = false;
    bool hasMask_ = false;
    bool group_ = false;
    bool collapsed_ = false;
    uint32_t parent_ = 0;
    TileMap tiles_;
    TileMap mask_;
};

}  // namespace drouin
