#include "gl_renderer.h"

#include <cstring>

#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#define LOG_TAG "DrouinRenderer"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

namespace drouin {
namespace {

// ---------------------------------------------------------------- shaders

const char* kQuadVs = R"(#version 300 es
layout(location = 0) in vec2 aPos;
uniform mat3 uMatrix;
uniform vec2 uOrigin;
uniform vec2 uSize;
uniform vec2 uUv;
out vec2 vUv;
void main() {
    vec2 canvasPos = uOrigin + aPos * uSize;
    vec3 p = uMatrix * vec3(canvasPos, 1.0);
    gl_Position = vec4(p.xy, 0.0, p.z);  // z = w: perspective-correct for distortion
    vUv = aPos * uUv;
})";

// W3C blend functions — must match engine/include/drouin/blend.h.
const char* kBlendGlsl = R"(
float hardLight(float s, float b) { return s <= 0.5 ? b * 2.0 * s : b + (2.0 * s - 1.0) - b * (2.0 * s - 1.0); }
float softLight(float s, float b) {
    if (s <= 0.5) return b - (1.0 - 2.0 * s) * b * (1.0 - b);
    float d = b <= 0.25 ? ((16.0 * b - 12.0) * b + 4.0) * b : sqrt(b);
    return b + (2.0 * s - 1.0) * (d - b);
}
float dodge(float s, float b) { if (b <= 0.0) return 0.0; if (s >= 1.0) return 1.0; return min(1.0, b / (1.0 - s)); }
float burn(float s, float b) { if (b >= 1.0) return 1.0; if (s <= 0.0) return 0.0; return 1.0 - min(1.0, (1.0 - b) / s); }
float sepB(int m, float s, float b) {
    if (m == 1) return s * b;
    if (m == 2) return s + b - s * b;
    if (m == 3) return min(1.0, s + b);
    if (m == 4) return max(s, b);
    if (m == 5) return min(s, b);
    if (m == 6) return hardLight(b, s);
    if (m == 7) return softLight(s, b);
    if (m == 8) return hardLight(s, b);
    if (m == 9) return dodge(s, b);
    if (m == 10) return burn(s, b);
    if (m == 11) return max(0.0, s + b - 1.0);
    if (m == 12) return abs(b - s);
    if (m == 13) return s + b - 2.0 * s * b;
    if (m == 14) return max(0.0, b - s);
    if (m == 15) return s <= 0.0 ? 1.0 : min(1.0, b / s);
    return s;
}
float lum(vec3 c) { return dot(c, vec3(0.3, 0.59, 0.11)); }
vec3 clipColor(vec3 c) {
    float l = lum(c);
    float n = min(c.r, min(c.g, c.b));
    float x = max(c.r, max(c.g, c.b));
    if (n < 0.0) c = l + (c - l) * l / max(1e-6, l - n);
    if (x > 1.0) c = l + (c - l) * (1.0 - l) / max(1e-6, x - l);
    return c;
}
vec3 setLum(vec3 c, float l) { return clipColor(c + (l - lum(c))); }
float sat(vec3 c) { return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b)); }
vec3 setSat(vec3 c, float s) {
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    return mx > mn ? (c - mn) * s / (mx - mn) : vec3(0.0);
}
vec3 blendStraight(int m, vec3 s, vec3 b) {
    if (m == 16) return clamp(setLum(setSat(s, sat(b)), lum(b)), 0.0, 1.0);
    if (m == 17) return clamp(setLum(setSat(b, sat(s)), lum(b)), 0.0, 1.0);
    if (m == 18) return clamp(setLum(s, lum(b)), 0.0, 1.0);
    if (m == 19) return clamp(setLum(b, lum(s)), 0.0, 1.0);
    return vec3(sepB(m, s.r, b.r), sepB(m, s.g, b.g), sepB(m, s.b, b.b));
}
vec4 blendPremul(int m, vec4 s, vec4 d) {
    if (s.a <= 0.0) return d;
    if (m == 0 || d.a <= 0.0) return vec4(s.rgb + d.rgb * (1.0 - s.a), s.a + d.a * (1.0 - s.a));
    vec3 B = blendStraight(m, s.rgb / s.a, d.rgb / d.a);
    vec3 c = s.rgb * (1.0 - d.a) + d.rgb * (1.0 - s.a) + s.a * d.a * B;
    return vec4(c, s.a + d.a * (1.0 - s.a));
}
)";

// colour * opacity * mask * (clip base alpha * base mask), premultiplied; then
// either output for fixed-function blending (uMode 0) or blend with the backdrop.
const std::string kTexFs = std::string(R"(#version 300 es
precision highp float;
in vec2 vUv;
uniform sampler2D uColor;
uniform sampler2D uMask;
uniform sampler2D uBase;
uniform sampler2D uBaseMask;
uniform sampler2D uDst;
uniform float uOpacity;
uniform float uUseBase;
uniform int uMode;
uniform vec2 uScreen;
uniform vec4 uTint;
out vec4 fragColor;
)") + kBlendGlsl + R"(
void main() {
    float k = uOpacity * texture(uMask, vUv).a;
    if (uUseBase > 0.5) k *= texture(uBase, vUv).a * texture(uBaseMask, vUv).a;
    vec4 src = texture(uColor, vUv) * k;
    src.rgb = mix(src.rgb, uTint.rgb * src.a, uTint.a);
    if (uMode == 0) { fragColor = src; return; }
    vec4 dst = texture(uDst, gl_FragCoord.xy / uScreen);
    fragColor = blendPremul(uMode, src, dst);
})";

const char* kTexBasicFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uColor;
uniform sampler2D uMask;
uniform sampler2D uBase;
uniform sampler2D uBaseMask;
uniform float uOpacity;
uniform float uUseBase;
uniform vec4 uTint;
out vec4 fragColor;
void main() {
    float k = uOpacity * texture(uMask, vUv).a;
    if (uUseBase > 0.5) k *= texture(uBase, vUv).a * texture(uBaseMask, vUv).a;
    vec4 src = texture(uColor, vUv) * k;
    src.rgb = mix(src.rgb, uTint.rgb * src.a, uTint.a);
    fragColor = src;
})";

// Full-screen composite of a group buffer onto its parent.
const char* kScreenVs = R"(#version 300 es
layout(location = 0) in vec2 aPos;
void main() { gl_Position = vec4(aPos * 2.0 - 1.0, 0.0, 1.0); })";

const std::string kScreenFs = std::string(R"(#version 300 es
precision highp float;
uniform sampler2D uSrc;
uniform sampler2D uDst;
uniform float uOpacity;
uniform int uMode;
uniform vec2 uScreen;
uniform vec4 uTint;
out vec4 fragColor;
)") + kBlendGlsl + R"(
void main() {
    vec2 uv = gl_FragCoord.xy / uScreen;
    vec4 src = texture(uSrc, uv) * uOpacity;
    src.rgb = mix(src.rgb, uTint.rgb * src.a, uTint.a);
    if (uMode == 0) { fragColor = src; return; }
    fragColor = blendPremul(uMode, src, texture(uDst, uv));
})";

const char* kSolidFs = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform vec4 uColor;
out vec4 fragColor;
void main() { fragColor = uColor; })";

// Selection outline: "marching ants", black/white dashes measured in screen pixels.
const char* kLineVs = R"(#version 300 es
layout(location = 0) in vec2 aPos;
layout(location = 1) in float aLen;
uniform mat3 uMatrix;
uniform float uZoom;
out float vLen;
void main() {
    vec3 p = uMatrix * vec3(aPos, 1.0);
    gl_Position = vec4(p.xy, 0.0, p.z);
    vLen = aLen * uZoom;
})";

const char* kLineFs = R"(#version 300 es
precision mediump float;
in float vLen;
uniform float uTime;
uniform vec4 uSolid;
out vec4 fragColor;
void main() {
    if (uSolid.a > 0.0) { fragColor = uSolid; return; }  // guides and grid
    float d = mod(vLen - uTime * 0.03, 10.0);
    fragColor = d < 5.0 ? vec4(0.0, 0.0, 0.0, 1.0) : vec4(1.0, 1.0, 1.0, 1.0);
})";

void mul3(const float a[9], const float b[9], float out[9]) {  // column-major a*b
    for (int c = 0; c < 3; ++c)
        for (int r = 0; r < 3; ++r)
            out[c * 3 + r] = a[0 * 3 + r] * b[c * 3 + 0] + a[1 * 3 + r] * b[c * 3 + 1] + a[2 * 3 + r] * b[c * 3 + 2];
}

void homographyToMat3(const Homography& h, float m[9]) {  // row-major -> column-major
    m[0] = h.m[0]; m[1] = h.m[3]; m[2] = h.m[6];
    m[3] = h.m[1]; m[4] = h.m[4]; m[5] = h.m[7];
    m[6] = h.m[2]; m[7] = h.m[5]; m[8] = h.m[8];
}

void bindUnit(int unit, GLuint tex) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, tex);
}

bool fixedFunctionExact(BlendMode m) {
    return m == BlendMode::Normal || m == BlendMode::Multiply || m == BlendMode::Screen || m == BlendMode::Add;
}

}  // namespace

// ---------------------------------------------------------------- setup

GLuint GlRenderer::compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        LOGE("shader: %s", log);
    }
    return s;
}

GLuint GlRenderer::link(const char* vs, const char* fs) {
    GLuint p = glCreateProgram();
    GLuint v = compile(GL_VERTEX_SHADER, vs), f = compile(GL_FRAGMENT_SHADER, fs);
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        LOGE("program: %s", log);
    }
    linkOk_ = ok != 0;
    glDeleteShader(v);
    glDeleteShader(f);
    return p;
}

void GlRenderer::setupTileProgram(TileProgram& p, const char* fs) {
    p.id = link(kQuadVs, fs);
    p.ok = linkOk_;
    p.matrix = glGetUniformLocation(p.id, "uMatrix");
    p.origin = glGetUniformLocation(p.id, "uOrigin");
    p.size = glGetUniformLocation(p.id, "uSize");
    p.uv = glGetUniformLocation(p.id, "uUv");
    p.opacity = glGetUniformLocation(p.id, "uOpacity");
    p.tint = glGetUniformLocation(p.id, "uTint");
    p.color = glGetUniformLocation(p.id, "uColor");
    p.mask = glGetUniformLocation(p.id, "uMask");
    p.base = glGetUniformLocation(p.id, "uBase");
    p.baseMask = glGetUniformLocation(p.id, "uBaseMask");
    p.useBase = glGetUniformLocation(p.id, "uUseBase");
    p.mode = glGetUniformLocation(p.id, "uMode");
    p.dst = glGetUniformLocation(p.id, "uDst");
    p.screen = glGetUniformLocation(p.id, "uScreen");
    glUseProgram(p.id);
    glUniform1i(p.color, 0);
    glUniform1i(p.mask, 1);
    glUniform1i(p.base, 2);
    glUniform1i(p.baseMask, 3);
    if (p.dst >= 0) glUniform1i(p.dst, 4);
}

const GlRenderer::TileProgram& GlRenderer::useTileProgram(bool advanced) {
    const TileProgram& p = advanced ? advanced_ : basic_;
    glUseProgram(p.id);
    return p;
}

void GlRenderer::onContextCreated(Document& doc) {
    // Old GL names died with the previous context; just forget them.
    textures_.clear();
    needsMips_.clear();
    targets_.clear();
    targetW_ = targetH_ = 0;
    capTargets_.clear();
    capTargetW_ = capTargetH_ = 0;
    capFbo_ = capTex_ = 0;
    capW_ = capH_ = 0;
    outFbo_ = 0;
    capturing_ = false;
    outlineVersion_ = 0;
    structureVersion_ = 0;

    setupTileProgram(basic_, kTexBasicFs);
    setupTileProgram(advanced_, kTexFs.c_str());
    if (!advanced_.ok) LOGE("advanced blend shader unavailable: blend modes fall back to Normal");

    screenProgram_ = link(kScreenVs, kScreenFs.c_str());
    screenOk_ = linkOk_;
    uScrSrc_ = glGetUniformLocation(screenProgram_, "uSrc");
    uScrDst_ = glGetUniformLocation(screenProgram_, "uDst");
    uScrOpacity_ = glGetUniformLocation(screenProgram_, "uOpacity");
    uScrMode_ = glGetUniformLocation(screenProgram_, "uMode");
    uScrTint_ = glGetUniformLocation(screenProgram_, "uTint");
    uScrScreen_ = glGetUniformLocation(screenProgram_, "uScreen");

    solidProgram_ = link(kQuadVs, kSolidFs);
    uSolidMatrix_ = glGetUniformLocation(solidProgram_, "uMatrix");
    uSolidOrigin_ = glGetUniformLocation(solidProgram_, "uOrigin");
    uSolidSize_ = glGetUniformLocation(solidProgram_, "uSize");
    uSolidColor_ = glGetUniformLocation(solidProgram_, "uColor");

    lineProgram_ = link(kLineVs, kLineFs);
    uLineMatrix_ = glGetUniformLocation(lineProgram_, "uMatrix");
    uLineZoom_ = glGetUniformLocation(lineProgram_, "uZoom");
    uLineTime_ = glGetUniformLocation(lineProgram_, "uTime");
    uLineSolid_ = glGetUniformLocation(lineProgram_, "uSolid");

    const float quad[] = {0, 0, 1, 0, 0, 1, 1, 1};
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    glBindVertexArray(0);

    glGenVertexArrays(1, &lineVao_);
    glGenBuffers(1, &lineVbo_);
    glBindVertexArray(lineVao_);
    glBindBuffer(GL_ARRAY_BUFFER, lineVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 3 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);
    lineVertexCount_ = 0;

    glGenVertexArrays(1, &guideVao_);
    glGenBuffers(1, &guideVbo_);
    glBindVertexArray(guideVao_);
    glBindBuffer(GL_ARRAY_BUFFER, guideVbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 3 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindVertexArray(0);

    glGenSamplers(1, &samplerSmooth_);
    glSamplerParameteri(samplerSmooth_, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glSamplerParameteri(samplerSmooth_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glSamplerParameteri(samplerSmooth_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(samplerSmooth_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenSamplers(1, &samplerPixel_);
    glSamplerParameteri(samplerPixel_, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glSamplerParameteri(samplerPixel_, GL_TEXTURE_MAG_FILTER, GL_NEAREST);  // crisp pixels when zoomed in
    glSamplerParameteri(samplerPixel_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(samplerPixel_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // 1x1 white: stands in for a missing mask tile (fully visible).
    const uint8_t white[4] = {255, 255, 255, 255};
    glGenTextures(1, &whiteTex_);
    glBindTexture(GL_TEXTURE_2D, whiteTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    doc.markAllDirty();
}

void GlRenderer::onResize(int w, int h) {
    width_ = std::max(1, w);
    height_ = std::max(1, h);
    glViewport(0, 0, width_, height_);
    destroyTargets();  // recreated at the new size when needed
}

void GlRenderer::destroyTargets() {
    for (auto& t : targets_) {
        glDeleteFramebuffers(2, t.fbo);
        glDeleteTextures(2, t.tex);
    }
    targets_.clear();
}

void GlRenderer::ensureTargets(int depth) {
    if (targetW_ != width_ || targetH_ != height_) {
        destroyTargets();
        targetW_ = width_;
        targetH_ = height_;
    }
    while (int(targets_.size()) <= depth) {
        Target t;
        glGenFramebuffers(2, t.fbo);
        glGenTextures(2, t.tex);
        for (int i = 0; i < 2; ++i) {
            glBindTexture(GL_TEXTURE_2D, t.tex[i]);
            glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width_, height_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindFramebuffer(GL_FRAMEBUFFER, t.fbo[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.tex[i], 0);
            if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) LOGE("framebuffer incomplete");
        }
        targets_.push_back(t);
    }
}

void GlRenderer::bindTarget(Target& t) { glBindFramebuffer(GL_FRAMEBUFFER, t.fbo[t.cur]); }

// For an advanced blend: copy the current result into the other buffer and draw
// there, reading the untouched copy as the backdrop.
void GlRenderer::beginAdvanced(Target& t) {
    const int other = 1 - t.cur;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, t.fbo[t.cur]);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, t.fbo[other]);
    glBlitFramebuffer(0, 0, width_, height_, 0, 0, width_, height_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    t.cur = other;
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo[t.cur]);
}

// ---------------------------------------------------------------- textures

// Drops textures of layers (or masks) that no longer exist.
void GlRenderer::purge(const Document& doc) {
    for (auto it = textures_.begin(); it != textures_.end();) {
        const uint32_t id = it->first.layer;
        bool keep = id == kOverlayLayerId || id == kFloatingLayerId;
        if (!keep) {
            const Layer* l = doc.layerById(id);
            keep = l && (it->first.ch == Channel::Color || l->hasMask()) &&
                   l->tile({it->first.tx, it->first.ty}, it->first.ch) != nullptr;
        }
        if (!keep) {
            needsMips_.erase(it->second);
            glDeleteTextures(1, &it->second);
            it = textures_.erase(it);
        } else {
            ++it;
        }
    }
}

int GlRenderer::sync(Document& doc, bool mipsNow) {
    if (doc.structureVersion() != structureVersion_) {
        structureVersion_ = doc.structureVersion();
        purge(doc);
    }
    int uploads = 0;
    for (const DirtyTile& d : doc.takeDirtyTiles()) {
        const TexKey key{d.layerId, d.channel, d.key.tx, d.key.ty};
        const Layer* layer = doc.layerById(d.layerId);
        TilePtr tile = layer ? layer->tile(d.key, d.channel) : nullptr;
        auto it = textures_.find(key);
        if (!tile) {
            if (it != textures_.end()) {
                needsMips_.erase(it->second);
                glDeleteTextures(1, &it->second);
                textures_.erase(it);
            }
            continue;
        }
        GLuint tex;
        TileRect r = d.rect;
        if (it == textures_.end()) {
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            const int levels = 1 + int(std::log2(float(kTileSize)));
            glTexStorage2D(GL_TEXTURE_2D, levels, GL_RGBA8, kTileSize, kTileSize);
            textures_.emplace(key, tex);
            r = TileRect::full();  // new texture: everything
        } else {
            tex = it->second;
            glBindTexture(GL_TEXTURE_2D, tex);
        }
        if (r.empty()) continue;
        glPixelStorei(GL_UNPACK_ROW_LENGTH, kTileSize);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, r.x0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, r.y0);
        glTexSubImage2D(GL_TEXTURE_2D, 0, r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0, GL_RGBA, GL_UNSIGNED_BYTE,
                        tile->px.data());
        ++uploads;
        needsMips_.insert(tex);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    if (mipsNow && !needsMips_.empty()) {
        for (GLuint tex : needsMips_) {
            glBindTexture(GL_TEXTURE_2D, tex);
            glGenerateMipmap(GL_TEXTURE_2D);
        }
        needsMips_.clear();
    }
    return uploads;
}

// ---------------------------------------------------------------- drawing

void GlRenderer::setBlend(BlendMode mode) {
    glBlendEquation(GL_FUNC_ADD);
    switch (mode) {
        case BlendMode::Multiply: glBlendFunc(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA); break;
        case BlendMode::Screen: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR); break;
        case BlendMode::Add: glBlendFunc(GL_ONE, GL_ONE); break;
        default: glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); break;
    }
}

void GlRenderer::drawLayerTiles(const Ctx& c, int idx, int advancedMode, GLuint dstTex) {
    const auto& layers = c.doc->layers();
    const Layer& layer = *layers[idx];
    const Layer* base = nullptr;
    if (layer.clipped()) {
        const uint32_t parent = layer.parent();
        for (int j = idx - 1; j >= 0; --j) {
            const Layer& cand = *layers[j];
            if (cand.parent() != parent) {
                if (parent != 0 && !c.doc->isDescendantOf(cand, parent)) break;
                continue;
            }
            if (!cand.clipped()) { base = &cand; break; }
        }
        if (!base || !base->visible() || base->isGroup()) return;  // nothing to clip to: hidden
    }
    const TileProgram& p = useTileProgram(advancedMode != 0);
    glUniformMatrix3fv(p.matrix, 1, GL_FALSE, c.m);
    glUniform1f(p.opacity, layer.opacity() * opMul_);
    glUniform4fv(p.tint, 1, tint_);
    glUniform1f(p.useBase, base ? 1.0f : 0.0f);
    if (advancedMode) {
        glUniform1i(p.mode, advancedMode);
        glUniform2f(p.screen, float(width_), float(height_));
        bindUnit(4, dstTex);
    }
    for (int ty = c.ty0; ty <= c.ty1; ++ty) {
        for (int tx = c.tx0; tx <= c.tx1; ++tx) {
            const GLuint color = texture(layer.id(), Channel::Color, tx, ty);
            if (!color) continue;
            const GLuint mask = layer.hasMask() ? texture(layer.id(), Channel::Mask, tx, ty) : 0;
            GLuint baseTex = 0, baseMask = 0;
            if (base) {
                baseTex = texture(base->id(), Channel::Color, tx, ty);
                if (!baseTex) continue;  // base empty here: clipped content invisible
                baseMask = base->hasMask() ? texture(base->id(), Channel::Mask, tx, ty) : 0;
            }
            bindUnit(0, color);
            bindUnit(1, mask ? mask : whiteTex_);
            bindUnit(2, baseTex ? baseTex : whiteTex_);
            bindUnit(3, baseMask ? baseMask : whiteTex_);
            const float w = float(std::min(kTileSize, c.doc->width() - tx * kTileSize));
            const float h = float(std::min(kTileSize, c.doc->height() - ty * kTileSize));
            glUniform2f(p.origin, float(tx * kTileSize), float(ty * kTileSize));
            glUniform2f(p.size, w, h);
            glUniform2f(p.uv, w / kTileSize, h / kTileSize);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }
}

// Pseudo layers (prediction, floating): colour only, normal blend.
void GlRenderer::drawPlain(const Ctx& c, uint32_t layerId, float opacity, const float* matrix, bool cull) {
    const TileProgram& p = useTileProgram(false);
    glEnable(GL_BLEND);
    setBlend(BlendMode::Normal);
    glUniformMatrix3fv(p.matrix, 1, GL_FALSE, matrix);
    glUniform1f(p.opacity, opacity);
    static const float kNoTint[4] = {0, 0, 0, 0};
    glUniform4fv(p.tint, 1, kNoTint);
    glUniform1f(p.useBase, 0.0f);
    bindUnit(1, whiteTex_);
    bindUnit(2, whiteTex_);
    bindUnit(3, whiteTex_);
    const int tx0 = cull ? c.tx0 : 0, ty0 = cull ? c.ty0 : 0;
    const int tx1 = cull ? c.tx1 : c.doc->tilesX() - 1, ty1 = cull ? c.ty1 : c.doc->tilesY() - 1;
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            const GLuint color = texture(layerId, Channel::Color, tx, ty);
            if (!color) continue;
            bindUnit(0, color);
            const float w = float(std::min(kTileSize, c.doc->width() - tx * kTileSize));
            const float h = float(std::min(kTileSize, c.doc->height() - ty * kTileSize));
            glUniform2f(p.origin, float(tx * kTileSize), float(ty * kTileSize));
            glUniform2f(p.size, w, h);
            glUniform2f(p.uv, w / kTileSize, h / kTileSize);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }
}

void GlRenderer::compositeTexture(GLuint src, float opacity, BlendMode mode, Target& onto) {
    GLuint dst = 0;
    if (!screenOk_) return;  // driver rejected the composite shader (logged at startup)
    if (mode != BlendMode::Normal) {
        dst = onto.tex[onto.cur];
        beginAdvanced(onto);
        glDisable(GL_BLEND);
    } else {
        bindTarget(onto);
        glEnable(GL_BLEND);
        setBlend(BlendMode::Normal);
    }
    glUseProgram(screenProgram_);
    glUniform1i(uScrSrc_, 5);
    glUniform1i(uScrDst_, 4);
    glUniform1f(uScrOpacity_, opacity * opMul_);
    glUniform4fv(uScrTint_, 1, tint_);
    glUniform1i(uScrMode_, int(mode));
    glUniform2f(uScrScreen_, float(width_), float(height_));
    bindUnit(5, src);
    bindUnit(4, dst ? dst : whiteTex_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glEnable(GL_BLEND);
}

void GlRenderer::drawItem(const Ctx& c, int idx, int depth) {
    const Layer& item = *c.doc->layers()[idx];
    if (item.isGroup()) {
        if (!item.visible() || item.opacity() <= 0) return;
        if (!c.buffered) {  // fallback without group buffers: draw the children in place
            drawRange(c, c.doc->subtreeStart(idx), idx - 1, item.id(), depth);
            return;
        }
        ensureTargets(depth + 1);
        Target& g = targets_[depth + 1];
        bindTarget(g);
        glClearColor(0, 0, 0, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        // The frame's onion look applies to the group as a whole, not to each child.
        const float savedMul = opMul_;
        float savedTint[4];
        std::memcpy(savedTint, tint_, sizeof tint_);
        opMul_ = 1.0f;
        std::memset(tint_, 0, sizeof tint_);
        drawRange(c, c.doc->subtreeStart(idx), idx - 1, item.id(), depth + 1);
        opMul_ = savedMul;
        std::memcpy(tint_, savedTint, sizeof tint_);
        compositeTexture(g.tex[g.cur], item.opacity(), item.blend(), targets_[depth]);
        return;
    }
    if (item.visible() && item.opacity() > 0) {
        const BlendMode mode = advanced_.ok ? item.blend() : BlendMode::Normal;
        if (!c.buffered || mode == BlendMode::Normal) {
            if (c.buffered) bindTarget(targets_[depth]);
            glEnable(GL_BLEND);
            setBlend(mode);
            drawLayerTiles(c, idx, 0, 0);
        } else {
            Target& t = targets_[depth];
            const GLuint dst = t.tex[t.cur];
            beginAdvanced(t);
            glDisable(GL_BLEND);
            drawLayerTiles(c, idx, int(mode), dst);
            glEnable(GL_BLEND);
        }
    }
    if (c.buffered) bindTarget(targets_[depth]);
    if (item.id() == c.doc->overlayTargetLayer() && item.visible())
        drawPlain(c, kOverlayLayerId, item.opacity(), c.m, true);
    if (item.id() == c.doc->floatingAboveLayer())
        drawPlain(c, kFloatingLayerId, item.visible() ? item.opacity() : 0.4f, c.fm, false);
}

void GlRenderer::drawRange(const Ctx& c, int lo, int hi, uint32_t parent, int depth) {
    const bool anim = parent == 0 && c.doc->animation().enabled && rootLook_.size() == c.doc->layers().size();
    for (int idx = std::max(0, lo); idx <= hi; ++idx) {
        if (c.doc->layers()[idx]->parent() != parent) continue;
        if (!anim) { drawItem(c, idx, depth); continue; }
        const FrameLook& k = rootLook_[idx];
        if (!k.show || k.opacity <= 0) continue;
        opMul_ = k.opacity;
        std::memcpy(tint_, k.tint, sizeof tint_);
        drawItem(c, idx, depth);
        opMul_ = 1.0f;
        std::memset(tint_, 0, sizeof tint_);
    }
}

void GlRenderer::rebuildOutline(const Document& doc) {
    outlineVersion_ = doc.selectionVersion();
    std::vector<float> v;
    const Selection& s = doc.selection();
    if (s.active) {
        for (auto& poly : s.outline) {
            float len = 0;
            for (size_t i = 0; i < poly.size(); ++i) {
                const Vec2 a = poly[i], b = poly[(i + 1) % poly.size()];
                const float seg = (b - a).length();
                v.insert(v.end(), {a.x, a.y, len, b.x, b.y, len + seg});
                len += seg;
            }
        }
    }
    lineVertexCount_ = GLsizei(v.size() / 3);
    glBindBuffer(GL_ARRAY_BUFFER, lineVbo_);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(float)), v.empty() ? nullptr : v.data(), GL_DYNAMIC_DRAW);
}

// Grid and symmetry axes, drawn over the artwork (not part of the image).
void GlRenderer::drawGuides(const Document& doc, const float m[9], float zoom) {
    const float W = float(doc.width()), H = float(doc.height());
    std::vector<float> grid, axes;
    auto seg = [](std::vector<float>& v, float x0, float y0, float x1, float y1) {
        v.insert(v.end(), {x0, y0, 0, x1, y1, 0});
    };
    if (gridSpacing_ > 0 && gridSpacing_ * zoom >= 6.0f) {  // hide when lines would be too dense
        for (float x = float(gridSpacing_); x < W; x += float(gridSpacing_)) seg(grid, x, 0, x, H);
        for (float y = float(gridSpacing_); y < H; y += float(gridSpacing_)) seg(grid, 0, y, W, y);
    }
    const Symmetry& s = doc.symmetry();
    const float pi = 3.14159265358979f;
    switch (s.mode) {
        case SymmetryMode::Vertical: seg(axes, s.cx, 0, s.cx, H); break;
        case SymmetryMode::Horizontal: seg(axes, 0, s.cy, W, s.cy); break;
        case SymmetryMode::Quadrant: seg(axes, s.cx, 0, s.cx, H); seg(axes, 0, s.cy, W, s.cy); break;
        case SymmetryMode::Radial:
        case SymmetryMode::Kaleidoscope: {
            const int n = std::clamp(s.count, 2, 32);
            const float len = std::hypot(W, H);
            for (int k = 0; k < n; ++k) {
                const float a = 2 * pi * k / n;
                seg(axes, s.cx, s.cy, s.cx + std::cos(a) * len, s.cy + std::sin(a) * len);
            }
            break;
        }
        default: break;
    }
    // Perspective: rays from each vanishing point, and the horizon.
    std::vector<float> persp[3], horizon, panels, panelSel;
    if (perspMode_ > 0) {
        const float len = std::hypot(W, H) * 6.0f;
        const int rays = 48;
        for (int v = 0; v < std::min(perspMode_, 3); ++v) {
            const float vx = persp_[v * 2], vy = persp_[v * 2 + 1];
            for (int k = 0; k < rays; ++k) {
                const float a = 2 * pi * k / rays;
                seg(persp[v], vx, vy, vx + std::cos(a) * len, vy + std::sin(a) * len);
            }
        }
        if (perspMode_ == 1) seg(horizon, persp_[0] - len, persp_[1], persp_[0] + len, persp_[1]);
        else {
            const float dx = persp_[2] - persp_[0], dy = persp_[3] - persp_[1];
            const float d = std::max(1e-3f, std::hypot(dx, dy));
            seg(horizon, persp_[0] - dx / d * len, persp_[1] - dy / d * len, persp_[2] + dx / d * len, persp_[3] + dy / d * len);
        }
    }
    for (size_t i = 0; i + 3 < panelRects_.size(); i += 4) {
        const float x0 = panelRects_[i], y0 = panelRects_[i + 1], x1 = x0 + panelRects_[i + 2], y1 = y0 + panelRects_[i + 3];
        auto& v = int(i / 4) == panelSel_ ? panelSel : panels;
        seg(v, x0, y0, x1, y0); seg(v, x1, y0, x1, y1); seg(v, x1, y1, x0, y1); seg(v, x0, y1, x0, y0);
    }
    if (grid.empty() && axes.empty() && perspMode_ == 0 && panelRects_.empty()) return;
    glUseProgram(lineProgram_);
    glUniformMatrix3fv(uLineMatrix_, 1, GL_FALSE, m);
    glUniform1f(uLineZoom_, zoom);
    glBindVertexArray(guideVao_);
    glBindBuffer(GL_ARRAY_BUFFER, guideVbo_);
    auto drawSet = [&](const std::vector<float>& v, float r, float g, float b, float a) {
        if (v.empty()) return;
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(float)), v.data(), GL_STREAM_DRAW);
        glUniform4f(uLineSolid_, r * a, g * a, b * a, a);  // premultiplied
        glDrawArrays(GL_LINES, 0, GLsizei(v.size() / 3));
    };
    drawSet(grid, 0.45f, 0.62f, 1.0f, 0.28f);
    drawSet(axes, 0.95f, 0.72f, 0.02f, 0.85f);  // pencil yellow
    drawSet(persp[0], 0.30f, 0.75f, 1.0f, 0.30f);  // one colour per vanishing point
    drawSet(persp[1], 0.65f, 0.45f, 1.0f, 0.30f);
    drawSet(persp[2], 0.35f, 0.90f, 0.60f, 0.30f);
    drawSet(horizon, 1.0f, 0.65f, 0.35f, 0.85f);
    drawSet(panels, 0.30f, 0.75f, 1.0f, 0.9f);
    drawSet(panelSel, 0.95f, 0.72f, 0.02f, 1.0f);
    glUniform4f(uLineSolid_, 0, 0, 0, 0);
}

int GlRenderer::draw(Document& doc, const ViewTransform& view, double timeMs) {
    // Below 100% the GPU samples mip levels, so they must be fresh; above, they can
    // wait until the stroke is over.
    const int uploads = sync(doc, view.zoom() < 0.999f || !doc.strokeActive());
    if (doc.selectionVersion() != outlineVersion_) rebuildOutline(doc);

    Ctx c;
    c.doc = &doc;
    view.toNdcMatrix(float(width_), float(height_), c.m);
    float tm[9];
    homographyToMat3(doc.transform(), tm);
    mul3(c.m, tm, c.fm);
    c.buffered = false;
    for (auto& l : doc.layers())
        if ((l->isGroup() && screenOk_) || (!fixedFunctionExact(l->blend()) && advanced_.ok)) { c.buffered = true; break; }

    // Visible canvas region (axis-aligned box of the 4 screen corners in canvas space).
    const Vec2 corners[4] = {view.screenToCanvas({0, 0}), view.screenToCanvas({float(width_), 0}),
                             view.screenToCanvas({0, float(height_)}),
                             view.screenToCanvas({float(width_), float(height_)})};
    float minX = corners[0].x, maxX = minX, minY = corners[0].y, maxY = minY;
    for (auto& p : corners) {
        minX = std::min(minX, p.x); maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
    }
    c.tx0 = std::max(0, int(std::floor(minX / kTileSize)));
    c.ty0 = std::max(0, int(std::floor(minY / kTileSize)));
    c.tx1 = std::min(doc.tilesX() - 1, int(std::floor(maxX / kTileSize)));
    c.ty1 = std::min(doc.tilesY() - 1, int(std::floor(maxY / kTileSize)));

    if (c.buffered) {
        ensureTargets(0);
        targets_[0].cur = 0;
        bindTarget(targets_[0]);
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, outFbo_);
    }
    glViewport(0, 0, width_, height_);
    if (capturing_) glClearColor(0.93f, 0.93f, 0.92f, 1.0f);  // recording: neutral around the paper
    else glClearColor(0.149f, 0.157f, 0.173f, 1.0f);  // workspace (Dp.Workspace, graphite 8B)
    glClear(GL_COLOR_BUFFER_BIT);
    glBindVertexArray(vao_);
    glEnable(GL_BLEND);
    setBlend(BlendMode::Normal);

    // Canvas paper.
    const Color& bg = doc.background();
    glUseProgram(solidProgram_);
    glUniformMatrix3fv(uSolidMatrix_, 1, GL_FALSE, c.m);
    glUniform2f(uSolidOrigin_, 0, 0);
    glUniform2f(uSolidSize_, float(doc.width()), float(doc.height()));
    glUniform4f(uSolidColor_, bg.r * bg.a, bg.g * bg.a, bg.b * bg.a, bg.a);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    // Crisp pixels only when they line up with the screen: canvas straight (multiple of
    // 90°) and zoomed in a lot. Rotated, nearest sampling turns edges into a jagged saw,
    // so smooth filtering stays on until the zoom is extreme (pixel inspection).
    const float quarter = 1.57079633f;
    const float rot = std::fabs(view.rotation() - std::round(view.rotation() / quarter) * quarter);
    const bool straight = rot < 0.0087f;  // within half a degree
    const bool pixels = straight ? view.zoom() >= 4.0f : view.zoom() >= 12.0f;
    const GLuint sampler = pixels ? samplerPixel_ : samplerSmooth_;
    for (int u = 0; u < 4; ++u) glBindSampler(u, sampler);
    glBindSampler(4, 0);
    glBindSampler(5, 0);

    // Animation: which frames show, and how (onion skins only on screen, never in captures).
    rootLook_.clear();
    if (doc.animation().enabled) {
        rootLook_.assign(doc.layers().size(), FrameLook{});
        const auto frames = doc.frameIndices();
        const int cur = doc.currentFrame();
        for (int f = 0; f < int(frames.size()); ++f)
            rootLook_[frames[f]] = doc.frameLook(f, int(frames.size()), cur, !capturing_);
    }
    opMul_ = 1.0f;
    std::memset(tint_, 0, sizeof tint_);
    drawRange(c, 0, int(doc.layers().size()) - 1, 0, 0);

    for (int u = 0; u < 4; ++u) glBindSampler(u, 0);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_BLEND);
    setBlend(BlendMode::Normal);

    if (c.buffered) {
        Target& root = targets_[0];
        glBindFramebuffer(GL_READ_FRAMEBUFFER, root.fbo[root.cur]);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, outFbo_);
        glBlitFramebuffer(0, 0, width_, height_, 0, 0, width_, height_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, outFbo_);
    }
    if (capturing_) { glBindVertexArray(0); return uploads; }

    // Eye comfort: multiply the paper by a darker, warmer tone (screen only).
    if (dim_ > 0.001f || warm_ > 0.001f) {
        glBindVertexArray(vao_);
        glUseProgram(solidProgram_);
        glUniformMatrix3fv(uSolidMatrix_, 1, GL_FALSE, c.m);
        glUniform2f(uSolidOrigin_, 0, 0);
        glUniform2f(uSolidSize_, float(doc.width()), float(doc.height()));
        const float k = 1.0f - std::clamp(dim_, 0.0f, 0.7f), w = std::clamp(warm_, 0.0f, 1.0f);
        glUniform4f(uSolidColor_, k, k * (1.0f - 0.07f * w), k * (1.0f - 0.22f * w), 1.0f);
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ZERO, GL_SRC_COLOR);  // destination x colour
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        setBlend(BlendMode::Normal);
    }

    drawGuides(doc, c.m, view.zoom());

    // Selection outline (follows the transform while transforming).
    if (lineVertexCount_ > 0) {
        glUseProgram(lineProgram_);
        glUniform4f(uLineSolid_, 0, 0, 0, 0);
        glUniformMatrix3fv(uLineMatrix_, 1, GL_FALSE, doc.transformActive() ? c.fm : c.m);
        glUniform1f(uLineZoom_, view.zoom());
        glUniform1f(uLineTime_, float(std::fmod(timeMs, 100000.0)));
        glBindVertexArray(lineVao_);
        glDrawArrays(GL_LINES, 0, lineVertexCount_);
    }
    glBindVertexArray(0);
    return uploads;
}

bool GlRenderer::capture(Document& doc, const ViewTransform& view, int w, int h, std::vector<uint8_t>& rgba) {
    if (w < 16 || h < 16 || w > 4096 || h > 4096) return false;
    if (capW_ != w || capH_ != h || !capFbo_) {
        if (capFbo_) glDeleteFramebuffers(1, &capFbo_);
        if (capTex_) glDeleteTextures(1, &capTex_);
        glGenTextures(1, &capTex_);
        glBindTexture(GL_TEXTURE_2D, capTex_);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
        glGenFramebuffers(1, &capFbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, capFbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, capTex_, 0);
        const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        if (!ok) { capW_ = capH_ = 0; return false; }
        capW_ = w;
        capH_ = h;
    }
    std::swap(targets_, capTargets_);
    std::swap(targetW_, capTargetW_);
    std::swap(targetH_, capTargetH_);
    const int sw = width_, sh = height_;
    width_ = w;
    height_ = h;
    outFbo_ = capFbo_;
    capturing_ = true;
    draw(doc, view, 0);
    rgba.resize(size_t(w) * h * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, capFbo_);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    std::vector<uint8_t> tmp(rgba.size());
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, tmp.data());
    for (int y = 0; y < h; ++y)  // GL rows go bottom-up
        std::memcpy(&rgba[size_t(y) * w * 4], &tmp[size_t(h - 1 - y) * w * 4], size_t(w) * 4);
    capturing_ = false;
    outFbo_ = 0;
    width_ = sw;
    height_ = sh;
    std::swap(targets_, capTargets_);
    std::swap(targetW_, capTargetW_);
    std::swap(targetH_, capTargetH_);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width_, height_);
    return true;
}

}  // namespace drouin
