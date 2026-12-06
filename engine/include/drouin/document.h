// A drawing document: canvas size, background, layer stack, history, and the
// active stroke. Not thread-safe by itself; the host (JNI layer) serializes calls.
#pragma once

#include "brush.h"
#include "history.h"
#include "layer.h"
#include "stroke.h"

#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace drouin {

struct DirtyTile {
    uint32_t layerId;
    TileKey key;
    bool operator==(const DirtyTile& o) const { return layerId == o.layerId && key == o.key; }
};
struct DirtyTileHash {
    size_t operator()(const DirtyTile& d) const { return TileKeyHash()(d.key) * 31u + d.layerId; }
};

// Immutable view of a document for saving on another thread. Holding the tile
// pointers is enough: tiles are never modified once they are outside a stroke.
struct DocumentSnapshot {
    struct LayerData {
        uint32_t id;
        std::string name;
        float opacity;
        bool visible;
        std::vector<std::pair<TileKey, TilePtr>> tiles;
    };
    int width = 0, height = 0;
    Color background;
    std::vector<LayerData> layers;
    uint32_t activeLayerId = 0;
};

class Document {
public:
    Document(int width, int height, Color background = {1, 1, 1, 1});
    ~Document();
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    int width() const { return width_; }
    int height() const { return height_; }
    int tilesX() const { return (width_ + kTileSize - 1) / kTileSize; }
    int tilesY() const { return (height_ + kTileSize - 1) / kTileSize; }
    const Color& background() const { return background_; }

    // Layers (bottom to top).
    const std::vector<std::unique_ptr<Layer>>& layers() const { return layers_; }
    Layer* activeLayer();
    Layer* layerById(uint32_t id);
    Layer& addLayer(const std::string& name);

    // Stroke lifecycle. Only one stroke can be active.
    void beginStroke(const BrushParams& brush);
    void strokeInput(const InputSample& s);
    void endStroke();     // commits to history
    void cancelStroke();  // reverts without touching history (e.g. stroke became a gesture)
    bool strokeActive() const { return stroke_ != nullptr; }

    bool undo();
    bool redo();
    bool canUndo() const { return history_.canUndo(); }
    bool canRedo() const { return history_.canRedo(); }
    const History& history() const { return history_; }

    // Tiles changed since the last call (for the renderer to re-upload).
    std::vector<DirtyTile> takeDirtyTiles();
    void markAllDirty();

    DocumentSnapshot snapshot() const;  // safe mid-stroke: uses pre-stroke tiles
    static std::unique_ptr<Document> fromSnapshot(const DocumentSnapshot& s);

    // Reads a composited, straight-alpha pixel (for tests and the eyedropper later).
    Color samplePixel(int x, int y) const;

private:
    struct StrokeState;
    void applyDab(const Dab& d);
    uint8_t* strokeTile(TileKey k, const uint8_t** original, uint16_t** coverage);
    void markDirty(uint32_t layerId, TileKey k) { dirty_.insert({layerId, k}); }

    int width_, height_;
    Color background_;
    std::vector<std::unique_ptr<Layer>> layers_;
    size_t activeIndex_ = 0;
    uint32_t nextLayerId_ = 1;
    History history_;
    std::unique_ptr<StrokeState> stroke_;
    std::unordered_set<DirtyTile, DirtyTileHash> dirty_;
};

}  // namespace drouin
