// OpenGL ES 3.0 renderer: shows the document's tiles with the current view.
//
// Each painted tile is one 256x256 RGBA8 texture (premultiplied); masks are tiles
// too. Only the rectangle of each tile that changed is re-uploaded. Mipmaps
// (needed only when zoomed out) are rebuilt right away below 100% zoom, otherwise
// when the stroke ends. Tiles outside the screen are culled.
//
// Layer compositing is done straight onto the framebuffer (paper first, then
// layers bottom to top). One shader handles opacity, the layer mask and clipping
// (it samples the clipping base's colour and mask tiles at the same position);
// blend modes use fixed-function blending, which is exact on premultiplied colour
// over the opaque paper for Normal, Multiply, Screen and Add (Lighten uses GL_MAX,
// exact for opaque pixels, approximate on soft edges).
//
// Extra passes: the prediction overlay above the layer being painted, the floating
// (transformed) content above its layer with the transform matrix, and the
// animated selection outline. On EGL context loss onContextCreated() runs again
// and every tile is re-uploaded.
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
    // Returns the number of texture uploads done for this frame. `timeMs` animates
    // the selection outline.
    int draw(Document& doc, const ViewTransform& view, double timeMs);
    void releaseTextures();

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
    GLuint texture(uint32_t layer, Channel ch, int tx, int ty) const {
        auto it = textures_.find({layer, ch, tx, ty});
        return it == textures_.end() ? 0 : it->second;
    }
    int sync(Document& doc, bool mipsNow);
    void purge(const Document& doc);
    void drawLayer(const Document& doc, int index, int tx0, int ty0, int tx1, int ty1);
    void drawPlain(uint32_t layerId, float opacity, const Document& doc, int tx0, int ty0, int tx1, int ty1);
    void setBlend(BlendMode mode);
    void rebuildOutline(const Document& doc);
    GLuint compile(GLenum type, const char* src);
    GLuint link(const char* vs, const char* fs);

    int width_ = 1, height_ = 1;
    GLuint texProgram_ = 0, solidProgram_ = 0, lineProgram_ = 0;
    GLuint vao_ = 0, vbo_ = 0;
    GLuint lineVao_ = 0, lineVbo_ = 0;
    GLsizei lineVertexCount_ = 0;
    uint32_t outlineVersion_ = 0;
    GLuint samplerSmooth_ = 0, samplerPixel_ = 0;
    GLuint whiteTex_ = 0;
    GLint uTexMatrix_ = -1, uTexOrigin_ = -1, uTexSize_ = -1, uTexUv_ = -1, uTexOpacity_ = -1;
    GLint uTexColor_ = -1, uTexMask_ = -1, uTexBase_ = -1, uTexBaseMask_ = -1, uTexUseBase_ = -1;
    GLint uSolidMatrix_ = -1, uSolidOrigin_ = -1, uSolidSize_ = -1, uSolidColor_ = -1;
    GLint uLineMatrix_ = -1, uLineZoom_ = -1, uLineTime_ = -1;
    uint32_t structureVersion_ = 0;
    std::unordered_map<TexKey, GLuint, TexKeyHash> textures_;
    std::unordered_set<GLuint> needsMips_;
};

}  // namespace drouin
