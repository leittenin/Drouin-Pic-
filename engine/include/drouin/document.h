// A drawing document: canvas, layer stack (with masks, blend modes, clipping),
// selection, transform, history and the active stroke.
// Not thread-safe by itself; the host (JNI layer) serializes calls.
#pragma once

#include "brush.h"
#include "history.h"
#include "layer.h"
#include "stroke.h"

#include <memory>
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
    Channel channel = Channel::Color;
};

// Pseudo layer ids drawn by the renderer but not part of the layer stack.
constexpr uint32_t kOverlayLayerId = 0xFFFFFFFFu;   // stroke prediction
constexpr uint32_t kFloatingLayerId = 0xFFFFFFFEu;  // content being transformed
constexpr size_t kMaxLayers = 100;

// 2D affine map: x' = a*x + c*y + tx, y' = b*x + d*y + ty
struct Affine {
    float a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
    Vec2 apply(Vec2 p) const { return {a * p.x + c * p.y + tx, b * p.x + d * p.y + ty}; }
    Affine inverse() const;
    bool isIdentity() const { return a == 1 && b == 0 && c == 0 && d == 1 && tx == 0 && ty == 0; }
};

struct CanvasRect { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; bool empty() const { return x1 <= x0 || y1 <= y0; } };

enum class SelectMode : uint8_t { Replace = 0, Add = 1, Subtract = 2 };

// Selection: an 8-bit coverage mask (value in the alpha byte of each tile; a
// missing tile = 0) plus the outline polygons used to draw it. When no selection
// is active everything is editable.
struct Selection {
    bool active = false;
    bool inverted = false;
    TileMap tiles;
    std::vector<std::vector<Vec2>> outline;
    // 0..255 at a pixel; 255 everywhere when inactive.
    uint8_t value(int x, int y) const;
};

// Everything structural edits can change. Copying it copies tile pointers only.
struct DocState {
    std::vector<Layer> layers;
    size_t activeIndex = 0;
    uint32_t nextLayerId = 1;
    Selection selection;
};

// Immutable view of a document for saving on another thread.
struct DocumentSnapshot {
    struct LayerData {
        uint32_t id;
        std::string name;
        float opacity;
        bool visible;
        BlendMode blend = BlendMode::Normal;
        bool alphaLock = false;
        bool clipped = false;
        bool hasMask = false;
        std::vector<std::pair<TileKey, TilePtr>> tiles;
        std::vector<std::pair<TileKey, TilePtr>> mask;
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

    // ---- Layers (index 0 = bottom) ----
    const std::vector<std::unique_ptr<Layer>>& layers() const { return layers_; }
    Layer* activeLayer();
    uint32_t activeLayerId() const { return layers_.empty() ? 0 : layers_[activeIndex_]->id(); }
    Layer* layerById(uint32_t id);
    const Layer* layerById(uint32_t id) const;
    int layerIndex(uint32_t id) const;
    Layer& addLayer(const std::string& name);  // no history (used while building)

    void setActiveLayer(uint32_t id);
    uint32_t newLayer();                        // above the active layer; 0 if at the limit
    bool deleteLayer(uint32_t id);              // keeps at least one layer
    uint32_t duplicateLayer(uint32_t id);
    bool moveLayer(uint32_t id, int toIndex);
    bool mergeDown(uint32_t id);
    bool clearLayer(uint32_t id);
    void setLayerName(uint32_t id, const std::string& name);
    void setLayerOpacity(uint32_t id, float opacity);
    void setLayerVisible(uint32_t id, bool v);
    void setLayerBlend(uint32_t id, BlendMode m);
    void setLayerAlphaLock(uint32_t id, bool v);
    void setLayerClipped(uint32_t id, bool v);
    bool addMask(uint32_t id);
    bool deleteMask(uint32_t id);
    bool applyMask(uint32_t id);                // bakes the mask into the pixels
    // Where brush strokes go on the active layer (mask only if it has one).
    void setPaintTarget(Channel c) { paintTarget_ = c; }
    Channel paintTarget() const;
    // Straight-alpha RGBA image placed at (x, y) as a new layer above the active one.
    uint32_t importImage(const uint8_t* rgba, int w, int h, int x, int y, const std::string& name);
    // Small straight-alpha ARGB preview of one layer (for the layers panel).
    std::vector<uint32_t> thumbnail(uint32_t layerId, int maxSize, int* outW, int* outH) const;

    // ---- Strokes ----
    void beginStroke(const BrushParams& brush);
    void strokeInput(const InputSample& s);
    void endStroke();     // commits to history
    void cancelStroke();  // reverts without touching history (e.g. stroke became a gesture)
    bool strokeActive() const { return stroke_ != nullptr; }

    // Motion prediction overlay (see engine docs). Never in history or files.
    void updatePrediction(float horizonMs);
    void clearPrediction();
    const Layer& overlay() const { return overlay_; }
    uint32_t overlayTargetLayer() const { return overlayTarget_; }

    // ---- Selection ----
    void selectPolygon(const std::vector<Vec2>& pts, SelectMode mode);
    void selectRect(float x0, float y0, float x1, float y1, SelectMode mode);
    void selectEllipse(float cx, float cy, float rx, float ry, SelectMode mode);
    void selectAll();
    void clearSelection();
    void invertSelection();
    const Selection& selection() const { return sel_; }

    // ---- Transform (move / scale / rotate / flip the active layer or selection) ----
    bool beginTransform();
    void setTransform(const Affine& t) { if (xform_) xform_->matrix = t; }
    const Affine& transform() const { static Affine id; return xform_ ? xform_->matrix : id; }
    bool transformActive() const { return xform_ != nullptr; }
    CanvasRect floatingBounds() const { return xform_ ? xform_->bounds : CanvasRect{}; }
    const Layer& floating() const { return floating_; }
    uint32_t floatingAboveLayer() const { return xform_ ? xform_->layerId : 0; }
    void commitTransform();
    void cancelTransform();

    // ---- History ----
    bool undo();
    bool redo();
    bool canUndo() const { return history_.canUndo(); }
    bool canRedo() const { return history_.canRedo(); }
    const History& history() const { return history_; }

    // ---- Rendering support ----
    std::vector<DirtyTile> takeDirtyTiles();
    void markAllDirty();
    bool hasDirtyTiles() const { return !dirty_.empty(); }
    // Bumped when layers appear/disappear, so the renderer can drop stale textures.
    uint32_t structureVersion() const { return structureVersion_; }
    uint32_t selectionVersion() const { return selectionVersion_; }

    DocumentSnapshot snapshot() const;  // safe mid-stroke: uses pre-stroke tiles
    static std::unique_ptr<Document> fromSnapshot(const DocumentSnapshot& s);

    // Final composited colour at a pixel (straight alpha) — eyedropper and tests.
    Color samplePixel(int x, int y) const;

private:
    struct StrokeState;
    struct TransformState {
        uint32_t layerId = 0;
        Affine matrix;
        CanvasRect bounds;
        std::shared_ptr<DocState> before;
    };
    struct DirtyKey {
        uint32_t layerId; TileKey key; Channel ch;
        bool operator==(const DirtyKey& o) const { return layerId == o.layerId && key == o.key && ch == o.ch; }
    };
    struct DirtyKeyHash {
        size_t operator()(const DirtyKey& d) const {
            return TileKeyHash()(d.key) * 31u + d.layerId * 2u + uint32_t(d.ch);
        }
    };

    // painting (paint.cpp)
    void applyDab(const Dab& d);
    void applyOverlayDab(const Dab& d);
    uint8_t* strokeTile(TileKey k, const uint8_t** original, uint16_t** coverage);

    // state & history (document.cpp)
    std::shared_ptr<DocState> captureState() const;
    void restoreState(DocState& s);  // swaps s with the current state
    void pushState(std::shared_ptr<DocState> before, const std::string& label, const std::string& coalesce = {});
    void markLayerDirty(const Layer& l);
    void markDiff(const DocState& oldState);
    friend void swapEntryTiles(Document&, HistoryEntry&, Layer*);

    // selection (selection.cpp)
    void rasterizeSelection(const std::vector<std::vector<Vec2>>& polys, SelectMode mode);
    void materializeInverted();

    void markDirty(uint32_t layerId, TileKey k, Channel ch = Channel::Color) {
        dirty_[{layerId, k, ch}] = TileRect::full();
    }
    void markDirtyRect(uint32_t layerId, TileKey k, int x0, int y0, int x1, int y1, Channel ch = Channel::Color) {
        dirty_[{layerId, k, ch}].add(x0, y0, x1, y1);
    }

    int width_, height_;
    Color background_;
    std::vector<std::unique_ptr<Layer>> layers_;
    size_t activeIndex_ = 0;
    uint32_t nextLayerId_ = 1;
    Channel paintTarget_ = Channel::Color;
    History history_;
    std::unique_ptr<StrokeState> stroke_;
    std::unordered_map<DirtyKey, TileRect, DirtyKeyHash> dirty_;
    Layer overlay_{kOverlayLayerId, "previsão"};
    uint32_t overlayTarget_ = 0;
    std::vector<std::pair<TileKey, TileRect>> overlayTouched_;
    Selection sel_;
    Layer floating_{kFloatingLayerId, "flutuante"};
    std::unique_ptr<TransformState> xform_;
    uint32_t structureVersion_ = 1;
    uint32_t selectionVersion_ = 1;
};

}  // namespace drouin
