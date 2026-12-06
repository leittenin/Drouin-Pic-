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
#include <unordered_map>
#include <vector>

namespace drouin {

// Pixel rectangle inside a tile, [x0, x1) x [y0, y1).
struct TileRect {
    int x0 = kTileSize, y0 = kTileSize, x1 = 0, y1 = 0;
    bool empty() const { return x0 >= x1 || y0 >= y1; }
    void add(int ax0, int ay0, int ax1, int ay1) {
        if (ax0 < x0) x0 = ax0;
        if (ay0 < y0) y0 = ay0;
        if (ax1 > x1) x1 = ax1;
        if (ay1 > y1) y1 = ay1;
    }
    static TileRect full() { TileRect r; r.x0 = 0; r.y0 = 0; r.x1 = kTileSize; r.y1 = kTileSize; return r; }
};

struct DirtyTile {
    uint32_t layerId;
    TileKey key;
    TileRect rect;  // the part of the tile that changed
};

// Pseudo layer id of the prediction overlay (drawn right above the stroke's layer).
constexpr uint32_t kOverlayLayerId = 0xFFFFFFFFu;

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

    // Motion prediction: paints where the pen is expected to be `horizonMs` from
    // now into a throw-away overlay. Replaced on every update, never in history,
    // never saved. Disabled for the eraser.
    void updatePrediction(float horizonMs);
    void clearPrediction();
    const Layer& overlay() const { return overlay_; }
    // Layer the overlay belongs above, or 0 when there is nothing predicted.
    uint32_t overlayTargetLayer() const { return overlayTarget_; }

    // Tiles changed since the last call (for the renderer to re-upload).
    std::vector<DirtyTile> takeDirtyTiles();
    void markAllDirty();
    bool hasDirtyTiles() const { return !dirty_.empty(); }

    DocumentSnapshot snapshot() const;  // safe mid-stroke: uses pre-stroke tiles
    static std::unique_ptr<Document> fromSnapshot(const DocumentSnapshot& s);

    // Reads a composited, straight-alpha pixel (for tests and the eyedropper later).
    Color samplePixel(int x, int y) const;

private:
    struct StrokeState;
    struct DirtyKey {
        uint32_t layerId; TileKey key;
        bool operator==(const DirtyKey& o) const { return layerId == o.layerId && key == o.key; }
    };
    struct DirtyKeyHash {
        size_t operator()(const DirtyKey& d) const { return TileKeyHash()(d.key) * 31u + d.layerId; }
    };
    void applyDab(const Dab& d);
    void applyOverlayDab(const Dab& d);
    uint8_t* strokeTile(TileKey k, const uint8_t** original, uint16_t** coverage);
    void markDirty(uint32_t layerId, TileKey k) { dirty_[{layerId, k}] = TileRect::full(); }
    void markDirtyRect(uint32_t layerId, TileKey k, int x0, int y0, int x1, int y1) {
        dirty_[{layerId, k}].add(x0, y0, x1, y1);
    }
    friend void swapEntryTiles(Document&, HistoryEntry&, Layer*);

    int width_, height_;
    Color background_;
    std::vector<std::unique_ptr<Layer>> layers_;
    size_t activeIndex_ = 0;
    uint32_t nextLayerId_ = 1;
    History history_;
    std::unique_ptr<StrokeState> stroke_;
    std::unordered_map<DirtyKey, TileRect, DirtyKeyHash> dirty_;
    Layer overlay_{kOverlayLayerId, "previsão"};
    uint32_t overlayTarget_ = 0;
    std::vector<std::pair<TileKey, TileRect>> overlayTouched_;
};

}  // namespace drouin
