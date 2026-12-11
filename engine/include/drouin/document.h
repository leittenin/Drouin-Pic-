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
constexpr size_t kMaxLayers = 300;  // animations use one layer per frame

// 2D affine map: x' = a*x + c*y + tx, y' = b*x + d*y + ty
struct Affine {
    float a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
    Vec2 apply(Vec2 p) const { return {a * p.x + c * p.y + tx, b * p.x + d * p.y + ty}; }
    Affine inverse() const;
    bool isIdentity() const { return a == 1 && b == 0 && c == 0 && d == 1 && tx == 0 && ty == 0; }
};

struct CanvasRect { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; bool empty() const { return x1 <= x0 || y1 <= y0; } };

// Projective map (row-major 3x3): x' = (m0 x + m1 y + m2) / (m6 x + m7 y + m8), same for y'
// with m3..m5. Affine maps are the special case m6 = m7 = 0, m8 = 1.
struct Homography {
    float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    static Homography fromAffine(const Affine& a);
    // Maps the rectangle's corners (x0,y0),(x1,y0),(x1,y1),(x0,y1) onto quad[0..3].
    static Homography rectToQuad(const CanvasRect& r, const Vec2 quad[4]);
    Vec2 apply(Vec2 p) const;
    Homography inverse() const;
    Homography then(const Homography& next) const;  // next ∘ this
    bool isIdentity() const;
    bool isAffine() const { return m[6] == 0 && m[7] == 0 && m[8] == 1; }
};

enum class SymmetryMode : uint8_t { None = 0, Vertical = 1, Horizontal = 2, Quadrant = 3, Radial = 4, Kaleidoscope = 5 };

struct Symmetry {
    SymmetryMode mode = SymmetryMode::None;
    float cx = 0, cy = 0;  // centre / axis position (canvas px)
    int count = 6;         // radial segments
};

struct FillParams {
    float x = 0, y = 0;          // seed (canvas px)
    Color color{0, 0, 0, 1};
    float tolerance = 0.1f;      // 0..1 colour distance accepted as "same region"
    bool allLayers = false;      // reference = visible composite (else the active layer)
    int gapClose = 0;            // smart fill: close line gaps up to this many px
    int expand = 1;              // grow the fill under anti-aliased edges (px)
};

enum class LiquifyMode : uint8_t { Push = 0, TwirlCW = 1, TwirlCCW = 2, Pinch = 3, Expand = 4, Restore = 5 };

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
// Animation mode: every top-level item (layer or group) is one frame, bottom = frame 0.
// Only the current frame is shown, with optional onion skins around it.
struct Animation {
    bool enabled = false;
    int playFrame = -1;          // frame shown during playback/export (-1 = the active layer's frame)
    int onionCount = 2;          // frames shown before and after the current one
    float onionOpacity = 0.4f;   // opacity of the nearest onion frame (farther ones fade)
    bool onionTint = true;       // previous frames red, next frames green
    bool firstIsBackground = false;  // frame 0 always visible underneath
    bool lastIsForeground = false;   // last frame always visible on top
    // Pinned frames (top-level item ids): drawing references. Shown faded, like an onion
    // skin, on every frame after them however far, while drawing (not in playback/export).
    std::vector<uint32_t> pinned;
    float pinnedOpacity = 0.25f;     // the whole reference frame, evenly, in its own colours
};

// A comic panel on the page, in canvas pixels.
struct PanelRect {
    float x = 0, y = 0, w = 0, h = 0;
};

// How one top-level item is drawn in animation mode.
struct FrameLook {
    bool show = true;
    float opacity = 1.0f;   // multiplies the item's own opacity
    float tint[4] = {0, 0, 0, 0};  // rgb + amount (onion colouring)
};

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
        bool isGroup = false;
        bool collapsed = false;
        uint32_t parent = 0;
        std::vector<std::pair<TileKey, TilePtr>> tiles;
        std::vector<std::pair<TileKey, TilePtr>> mask;
    };
    int width = 0, height = 0;
    Color background;
    std::vector<LayerData> layers;
    uint32_t activeLayerId = 0;
    std::string meta;  // app data saved with the file (e.g. animation settings, JSON)
    std::shared_ptr<const std::vector<uint8_t>> audio;  // soundtrack file bytes (any format), may be null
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
    bool moveLayer(uint32_t id, int toIndex);   // plain reorder (top-level only use)
    // Moves a layer/group one step up or down among its siblings, entering and
    // leaving groups along the way like a layer panel does.
    bool moveLayerUp(uint32_t id);
    bool moveLayerDown(uint32_t id);
    uint32_t newGroup(uint32_t aroundId);        // wraps the item in a new group
    bool ungroup(uint32_t groupId);
    bool flattenGroup(uint32_t groupId);          // group -> one layer with the same look
    void setGroupCollapsed(uint32_t groupId, bool v);
    // Index of the first (lowest) item of a group's block; the item itself otherwise.
    int subtreeStart(int index) const;
    bool isDescendantOf(const Layer& l, uint32_t groupId) const;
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

    // ---- Symmetry (applies to brush strokes) ----
    void setSymmetry(const Symmetry& s) { symmetry_ = s; }
    const Symmetry& symmetry() const { return symmetry_; }

    // ---- Fill (bucket). Returns false when nothing was filled. ----
    bool fill(const FillParams& p);

    // ---- Export support ----
    // Composited image, straight-alpha RGBA8, row-major. withPaper=false keeps the
    // background transparent (for PNG/WebP/TIFF/PSD); true composites over the paper.
    std::vector<uint8_t> flattenRGBA(bool withPaper) const;
    // One item's own pixels as straight RGBA in its bounding box (for PSD layers).
    // Returns false when the layer is empty.
    bool layerPixels(uint32_t id, Channel ch, int* x0, int* y0, int* w, int* h, std::vector<uint8_t>* rgba) const;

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
    void setTransform(const Affine& t) { if (xform_) xform_->matrix = Homography::fromAffine(t); }
    void setTransform(const Homography& h) { if (xform_) xform_->matrix = h; }
    // Distort: moves the content box corners to `quad` (canvas coordinates).
    void setTransformQuad(const Vec2 quad[4]);
    const Homography& transform() const { static Homography id; return xform_ ? xform_->matrix : id; }
    bool transformActive() const { return xform_ != nullptr; }
    CanvasRect floatingBounds() const { return xform_ ? xform_->bounds : CanvasRect{}; }
    const Layer& floating() const { return floating_; }
    uint32_t floatingAboveLayer() const { return xform_ ? xform_->layerId : 0; }
    void commitTransform();
    void cancelTransform();

    // ---- Liquify (on the active layer; the result is always resampled from the
    // original pixels through a displacement field, so it never gets blurrier) ----
    bool beginLiquify();
    // One brush dab at canvas (x, y); (dx, dy) = pen movement since the last dab.
    void liquifyDab(LiquifyMode mode, float x, float y, float dx, float dy, float radius, float strength);
    void commitLiquify();
    void cancelLiquify();
    bool liquifyActive() const { return liquify_ != nullptr; }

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

    // ---- Animation ----
    void setAnimation(const Animation& a);
    const Animation& animation() const { return anim_; }
    // Indices (into layers()) of the top-level items, bottom first: one per frame.
    std::vector<int> frameIndices() const;
    int frameCount() const;
    int frameOfLayer(uint32_t id) const;   // frame containing the layer (-1 if none)
    int currentFrame() const;              // playFrame, or the active layer's frame
    // Look of frame `f` among `count` with `current` on screen; onion only when asked.
    FrameLook frameLook(int f, int count, int current, bool onion) const;
    uint32_t frameItemId(int f) const;     // id of the frame's top-level item (0 if none)
    uint32_t newFrame();                   // new top-level layer above the current frame
    bool moveFrame(int from, int to);      // reorders whole frames
    // Selects the frame for painting: its layer, or the top plain layer inside a group.
    bool selectFrame(int f);
    // Erases everything drawn in the frame (every layer in it). One undo step.
    bool clearFrame(int f);
    // ---- Comic panels ----
    // Draws the panel borders (inside each rectangle, anti-aliased) on a layer at the top:
    // `bordersLayer` if it still exists (its pixels are replaced), else a new one.
    // layerPerPanel: each panel also gets a group (filled base + clipped drawing layer) so
    // painting stays inside it. `groups` (in/out) holds the group id of each panel by
    // index: existing groups get their base redrawn to the panel's new shape (drawings
    // are kept), missing ones are created. One undo step. Returns the borders layer id.
    uint32_t applyComicPanels(const std::vector<PanelRect>& panels, float border, const Color& borderColor,
                              bool layerPerPanel, const Color& panelFill, uint32_t bordersLayer,
                              std::vector<uint32_t>* groups = nullptr);

    // Opaque app data stored in the file.
    const std::string& meta() const { return meta_; }
    void setMeta(const std::string& m) { meta_ = m; }
    // Animation soundtrack: the original audio file, kept inside the project file.
    // Shared and immutable, so saving never copies it.
    std::shared_ptr<const std::vector<uint8_t>> audio() const { return audio_; }
    void setAudio(std::vector<uint8_t> bytes) {
        audio_ = bytes.empty() ? nullptr : std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
    }

private:
    struct StrokeState;
    struct LiquifyState;
    struct TransformState {
        uint32_t layerId = 0;
        Homography matrix;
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
    void applyWetDab(const Dab& d);
    template <class F> void forEachSymmetric(const Dab& d, F&& f) const;
    void applyOverlayDab(const Dab& d);
    uint8_t* strokeTile(TileKey k, const uint8_t** original, uint16_t** coverage);

    // state & history (document.cpp)
    std::shared_ptr<DocState> captureState() const;
    void restoreState(DocState& s);  // swaps s with the current state
    void pushState(std::shared_ptr<DocState> before, const std::string& label, const std::string& coalesce = {});
    void markLayerDirty(const Layer& l);
    void markDiff(const DocState& oldState);
    friend void swapEntryTiles(Document&, HistoryEntry&, Layer*);

    // compositing (composite.cpp)
    float baseAlphaAt(int idx, TileKey k, int i) const;
    int clipBaseIndex(int idx) const;
    bool sourceAt(int idx, TileKey k, int i, float s[4]) const;
    void compositeRange(int lo, int hi, uint32_t parent, TileKey k, int i, float d[4]) const;
    std::vector<std::pair<TileKey, TilePtr>> renderGroup(int idx) const;
    bool moveBlock(int s, int e, int insertAt);  // moves layers_[s..e] so it starts at insertAt (pre-removal index)

    // liquify (liquify.cpp)
    void liquifyRender(int x0, int y0, int x1, int y1);
    const DocState* liquifyBefore() const;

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
    Symmetry symmetry_;
    Layer floating_{kFloatingLayerId, "flutuante"};
    std::unique_ptr<TransformState> xform_;
    std::unique_ptr<LiquifyState> liquify_;
    uint32_t structureVersion_ = 1;
    uint32_t layoutGen_ = 1;     // bumped by every history step (layer order may have changed)
    Animation anim_;
    std::string meta_;
    std::shared_ptr<const std::vector<uint8_t>> audio_;
    // Cached top-level visibility for the CPU compositor in animation mode.
    mutable std::vector<uint8_t> animShow_;
    mutable uint64_t animShowKey_ = 0;
    mutable uint32_t animGen_ = 1;
    bool animHidesRoot(int idx) const;
    uint32_t selectionVersion_ = 1;
};

}  // namespace drouin
