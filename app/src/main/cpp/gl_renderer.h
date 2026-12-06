// OpenGL ES 3.0 renderer: shows the document's tiles with the current view.
//
// Each painted tile is one 256x256 RGBA8 texture (premultiplied). Only the
// rectangle of each tile that changed is re-uploaded, so a stroke costs a few small
// uploads per frame no matter how large the canvas is. Mipmaps (needed only when
// zoomed out) are rebuilt lazily: right away below 100% zoom, otherwise when the
// stroke ends. Tiles outside the screen are culled. The prediction overlay is drawn
// directly above the layer being painted. On EGL context loss the host calls
// onContextCreated() again and every tile is re-uploaded.
#pragma once

#include <GLES3/gl3.h>

#include <cstdint>
#include <unordered_map>
#include <unordered_set>

#include "drouin/document.h"
#include "drouin/view.h"

namespace drouin {

class GlRenderer {
public:
    void onContextCreated(Document& doc);  // (re)create GL objects
    void onResize(int w, int h);
    // Returns the number of texture uploads done for this frame.
    int draw(Document& doc, const ViewTransform& view);
    void releaseTextures();

private:
    static uint64_t texKey(uint32_t layerId, TileKey k) {
        return (uint64_t(layerId) << 40) ^ (uint64_t(uint32_t(k.tx) & 0xFFFFF) << 20) ^ (uint32_t(k.ty) & 0xFFFFF);
    }
    int sync(Document& doc, bool mipsNow);
    void drawLayerTiles(uint32_t layerId, float opacity, const Document& doc, int tx0, int ty0, int tx1, int ty1);
    GLuint compile(GLenum type, const char* src);
    GLuint link(const char* vs, const char* fs);

    int width_ = 1, height_ = 1;
    GLuint texProgram_ = 0, solidProgram_ = 0;
    GLuint vao_ = 0, vbo_ = 0;
    GLuint samplerSmooth_ = 0, samplerPixel_ = 0;
    GLint uTexMatrix_ = -1, uTexOrigin_ = -1, uTexSize_ = -1, uTexUv_ = -1, uTexOpacity_ = -1, uTexSampler_ = -1;
    GLint uSolidMatrix_ = -1, uSolidOrigin_ = -1, uSolidSize_ = -1, uSolidColor_ = -1;
    std::unordered_map<uint64_t, GLuint> textures_;
    std::unordered_set<GLuint> needsMips_;
};

}  // namespace drouin
