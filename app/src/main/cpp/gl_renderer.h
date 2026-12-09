// OpenGL ES 3.0 renderer / compositor.
//
// Tiles: each painted tile is one 256x256 RGBA8 texture (premultiplied); masks are
// tiles too. Only changed rectangles are re-uploaded; mipmaps are rebuilt right away
// below 100% zoom, otherwise when the stroke ends; off-screen tiles are culled.
//
// Two compositing paths, chosen per frame:
// - Direct: no groups and only Normal/Multiply/Screen/Add layers. Layers are drawn
//   straight onto the screen over the opaque paper with fixed-function blending,
//   which is exact for those modes there. Cheapest path.
// - Buffered: anything else. Layers are composited in screen-sized framebuffers.
//   Normal layers still use fixed-function blending; every other mode copies the
//   current result to a second buffer and draws the layer with a shader that reads
//   the backdrop and applies the W3C formula (same as engine/include/drouin/blend.h).
//   Groups render their children into their own (isolated) buffer, which is then
//   composited with the group's opacity and mode. The result is blitted to the screen.
//
// Extra passes: prediction overlay above the painted layer, floating (transformed,
// possibly perspective) content above its layer, animated selection outline.
#pragma once

#include <GLES3/gl3.h>

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "drouin/document.h"
#include "drouin/view.h"

namespace drouin {

class GlRenderer {
public:
    void onContextCreated(Document& doc);  // (re)create GL objects
    void onResize(int w, int h);
    // Returns the number of texture uploads done for this frame.
    int draw(Document& doc, const ViewTransform& view, double timeMs);
    // Renders the picture off-screen at w x h with `view` (no guides, no selection
    // outline) and reads it back as RGBA rows, top row first. GL thread only.
    bool capture(Document& doc, const ViewTransform& view, int w, int h, std::vector<uint8_t>& rgba);
    // Grid overlay every `spacing` canvas pixels (0 = off).
    void setGrid(int spacing) { gridSpacing_ = spacing; }
    // Eye comfort: darkens (0..0.7) and warms (0..1) the paper on screen only.
    void setDisplayFilter(float dim, float warm) { dim_ = dim; warm_ = warm; }
    // Perspective guide: mode 0 off, 1..3 vanishing points (x,y canvas pairs in pts).
    void setPerspective(int mode, const float* pts) {
        perspMode_ = mode;
        for (int i = 0; i < 6; ++i) persp_[i] = pts ? pts[i] : 0.0f;
    }
    // Comic panels being edited: x,y,w,h per panel; `selected` highlighted.
    void setPanelGuides(std::vector<float> rects, int selected) { panelRects_ = std::move(rects); panelSel_ = selected; }

private:
    struct TexKey {
        uint32_t layer; Channel ch; int32_t tx, ty;
        bool operator==(const TexKey& o) const { return layer == o.layer && ch == o.ch && tx == o.tx && ty == o.ty; }
    };
    struct TexKeyHash {
        size_t operator()(const TexKey& k) const {
            return (size_t(k.layer) * 1000003u) ^ (size_t(uint32_t(k.tx)) * 7919u) ^ (size_t(uint32_t(k.ty)) * 104729u) ^ size_t(k.ch);
        }
    };
    // A ping-pong pair of screen-sized colour buffers.
    struct Target {
        GLuint fbo[2] = {0, 0};
        GLuint tex[2] = {0, 0};
        int cur = 0;
    };
    struct Ctx {  // per-frame drawing context
        const Document* doc;
        float m[9];      // canvas -> NDC
        float fm[9];     // floating content: canvas -> NDC including the transform
        int tx0, ty0, tx1, ty1;
        bool buffered;
    };

    GLuint texture(uint32_t layer, Channel ch, int tx, int ty) const {
        auto it = textures_.find({layer, ch, tx, ty});
        return it == textures_.end() ? 0 : it->second;
    }
    int sync(Document& doc, bool mipsNow);
    void purge(const Document& doc);
    void ensureTargets(int depth);
    void destroyTargets();
    void bindTarget(Target& t);
    void drawRange(const Ctx& c, int lo, int hi, uint32_t parent, int depth);
    void drawItem(const Ctx& c, int idx, int depth);
    void drawLayerTiles(const Ctx& c, int idx, int advancedMode, GLuint dstTex);
    void drawPlain(const Ctx& c, uint32_t layerId, float opacity, const float* matrix, bool cull);
    void compositeTexture(GLuint src, float opacity, BlendMode mode, Target& onto);
    void beginAdvanced(Target& t);  // copies cur -> other and makes other current
    void setBlend(BlendMode mode);
    void rebuildOutline(const Document& doc);
    void drawGuides(const Document& doc, const float m[9], float zoom);
    GLuint compile(GLenum type, const char* src);
    GLuint link(const char* vs, const char* fs);

    int width_ = 1, height_ = 1;
    GLuint solidProgram_ = 0, lineProgram_ = 0, screenProgram_ = 0;
    bool screenOk_ = false;
    GLuint vao_ = 0, vbo_ = 0;
    GLuint lineVao_ = 0, lineVbo_ = 0;
    GLsizei lineVertexCount_ = 0;
    uint32_t outlineVersion_ = 0;
    GLuint samplerSmooth_ = 0, samplerPixel_ = 0;
    GLuint whiteTex_ = 0;
    // Tile programs: `basic` (no blend math, used for Normal/fixed-function layers) and
    // `advanced` (reads the backdrop). Kept separate so that if a driver ever rejects
    // the bigger shader, everything still draws (modes fall back to Normal).
    struct TileProgram {
        GLuint id = 0;
        bool ok = false;
        GLint matrix = -1, origin = -1, size = -1, uv = -1, opacity = -1;
        GLint color = -1, mask = -1, base = -1, baseMask = -1, useBase = -1;
        GLint mode = -1, dst = -1, screen = -1, tint = -1;
    };
    TileProgram basic_, advanced_;
    void setupTileProgram(TileProgram& p, const char* fs);
    const TileProgram& useTileProgram(bool advanced);
    bool linkOk_ = true;
    GLint uSolidMatrix_ = -1, uSolidOrigin_ = -1, uSolidSize_ = -1, uSolidColor_ = -1;
    GLint uLineMatrix_ = -1, uLineZoom_ = -1, uLineTime_ = -1, uLineSolid_ = -1;
    GLuint guideVao_ = 0, guideVbo_ = 0;
    int gridSpacing_ = 0;
    float dim_ = 0.0f, warm_ = 0.0f;
    int perspMode_ = 0;
    float persp_[6] = {0, 0, 0, 0, 0, 0};
    std::vector<float> panelRects_;
    int panelSel_ = -1;
    GLint uScrSrc_ = -1, uScrDst_ = -1, uScrOpacity_ = -1, uScrMode_ = -1, uScrScreen_ = -1, uScrTint_ = -1;
    // Animation: look of each top-level item this frame, and the one being drawn.
    std::vector<FrameLook> rootLook_;
    float opMul_ = 1.0f;
    float tint_[4] = {0, 0, 0, 0};
    uint32_t structureVersion_ = 0;
    std::unordered_map<TexKey, GLuint, TexKeyHash> textures_;
    std::unordered_set<GLuint> needsMips_;
    std::vector<Target> targets_;  // [0] = root, [d] = group nesting depth d
    int targetW_ = 0, targetH_ = 0;
    // Off-screen capture (recording): its own output buffer and its own group targets,
    // so capturing never forces the on-screen buffers to be rebuilt.
    GLuint outFbo_ = 0;          // where draw() ends up (0 = the screen)
    bool capturing_ = false;
    GLuint capFbo_ = 0, capTex_ = 0;
    int capW_ = 0, capH_ = 0;
    std::vector<Target> capTargets_;
    int capTargetW_ = 0, capTargetH_ = 0;
};

}  // namespace drouin
