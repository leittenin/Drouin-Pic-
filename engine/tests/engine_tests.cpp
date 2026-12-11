// Engine unit tests and a small benchmark. Run on the host:
//   cmake -S engine -B build-engine -DDROUIN_BUILD_TESTS=ON && cmake --build build-engine && ./build-engine/engine_tests
#include "drouin/blend.h"
#include "drouin/document.h"
#include "drouin/fileio.h"
#include "drouin/preview.h"
#include "drouin/export.h"
#include "drouin/view.h"
#include "drouin/gif.h"
#include "drouin/shapefit.h"
#include "drouin/abr.h"

#include <chrono>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <string>

using namespace drouin;

static int g_failed = 0, g_passed = 0;
#define CHECK(cond) do { if (cond) ++g_passed; else { ++g_failed; std::printf("  FALHOU %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define NEAR(a, b, eps) CHECK(std::fabs(double(a) - double(b)) <= (eps))

static void line(Document& doc, BrushParams b, Vec2 a, Vec2 c, float pressure = 1.0f, int samples = 40) {
    doc.beginStroke(b);
    for (int i = 0; i <= samples; ++i) {
        float t = float(i) / samples;
        doc.strokeInput({a.x + (c.x - a.x) * t, a.y + (c.y - a.y) * t, pressure, 0, 0, i * 8.0});
    }
    doc.endStroke();
}

static BrushParams hardBlack(float size = 20) {
    BrushParams b;
    b.size = size; b.hardness = 1.0f; b.stabilization = 0; b.pressureSize = 0;
    b.color = {0, 0, 0, 1};
    return b;
}

static void testPaintAndUndo() {
    std::puts("pintura, desfazer e refazer");
    Document doc(1000, 800);
    CHECK(doc.activeLayer()->tileCount() == 0);
    line(doc, hardBlack(), {100, 100}, {600, 100});
    NEAR(doc.samplePixel(350, 100).r, 0.0, 0.01);       // painted black on white
    NEAR(doc.samplePixel(350, 200).r, 1.0, 0.001);      // untouched
    CHECK(doc.activeLayer()->tileCount() >= 3);         // crosses tile boundaries at 256/512
    CHECK(doc.canUndo());
    CHECK(doc.undo());
    NEAR(doc.samplePixel(350, 100).r, 1.0, 0.001);
    CHECK(doc.activeLayer()->tileCount() == 0);
    CHECK(doc.redo());
    NEAR(doc.samplePixel(350, 100).r, 0.0, 0.01);
    // new stroke after undo clears redo
    doc.undo();
    line(doc, hardBlack(), {100, 300}, {200, 300});
    CHECK(!doc.canRedo());
}

static void testOpacityCap() {
    std::puts("opacidade é limite do traço (sobreposição não escurece)");
    Document doc(600, 600);
    BrushParams b = hardBlack(40);
    b.opacity = 0.5f;
    b.spacing = 0.02f;  // many overlapping dabs
    // A zig-zag that crosses itself many times in one stroke.
    doc.beginStroke(b);
    for (int i = 0; i < 200; ++i) doc.strokeInput({float(200 + (i % 2) * 100), 300, 1, 0, 0, i * 4.0});
    doc.endStroke();
    NEAR(doc.samplePixel(250, 300).r, 0.5, 0.02);
    // a second stroke does build up
    line(doc, b, {150, 300}, {350, 300});
    NEAR(doc.samplePixel(250, 300).r, 0.25, 0.02);
}

static void testSoftAndFlow() {
    std::puts("dureza e fluxo");
    Document doc(400, 400);
    BrushParams b = hardBlack(60);
    b.hardness = 0.0f;
    doc.beginStroke(b);
    doc.strokeInput({200, 200, 1, 0, 0, 0});
    doc.endStroke();
    const float centre = doc.samplePixel(200, 200).r;
    const float edge = doc.samplePixel(225, 200).r;
    CHECK(centre < 0.05f);
    CHECK(edge > centre + 0.3f);  // soft falloff
    BrushParams f = hardBlack(30);
    f.flow = 0.2f;
    doc.beginStroke(f);
    doc.strokeInput({100, 100, 1, 0, 0, 0});
    doc.endStroke();
    NEAR(doc.samplePixel(100, 100).r, 0.8, 0.02);
}

static void testEraser() {
    std::puts("borracha");
    Document doc(512, 512);
    line(doc, hardBlack(30), {50, 50}, {450, 50});
    BrushParams e = hardBlack(60);
    e.tool = BlendTool::Erase;
    line(doc, e, {0, 50}, {511, 50});
    NEAR(doc.samplePixel(250, 50).r, 1.0, 0.001);
    CHECK(doc.activeLayer()->tileCount() == 0);  // emptied tiles are released
    doc.undo();
    NEAR(doc.samplePixel(250, 50).r, 0.0, 0.01);
}

static void testCancel() {
    std::puts("cancelar traço (virou gesto)");
    Document doc(300, 300);
    line(doc, hardBlack(), {10, 10}, {200, 10});
    doc.beginStroke(hardBlack());
    doc.strokeInput({10, 150, 1, 0, 0, 0});
    doc.strokeInput({200, 150, 1, 0, 0, 16});
    doc.cancelStroke();
    NEAR(doc.samplePixel(100, 150).r, 1.0, 0.001);
    CHECK(doc.history().undoCount() == 1);
}

static void testPressureAndSpacing() {
    std::puts("pressão e espaçamento");
    BrushParams b = hardBlack(40);
    b.pressureSize = 1.0f;
    b.minSizeFraction = 0.0f;
    b.spacing = 0.25f;
    std::vector<Dab> dabs;
    StrokeSampler s(b, [&](const Dab& d) { dabs.push_back(d); });
    for (int i = 0; i <= 100; ++i) s.add({float(i * 4), 0, 0.5f, 0, 0, double(i)});
    s.finish();
    CHECK(!dabs.empty());
    NEAR(dabs[5].radius, 10.0, 0.5);  // half pressure -> half radius (linear)
    // spacing 25% of diameter 20px = 5px over 400px -> ~80 dabs
    CHECK(dabs.size() > 70 && dabs.size() < 90);
    // stabilization does not shorten the stroke
    BrushParams st = b;
    st.stabilization = 1.0f;
    float lastX = 0;
    StrokeSampler s2(st, [&](const Dab& d) { lastX = d.x; });
    for (int i = 0; i <= 50; ++i) s2.add({float(i * 8), 0, 1, 0, 0, double(i)});
    s2.finish();
    NEAR(lastX, 400.0, 12.0);
}

static void testView() {
    std::puts("zoom, rotação e deslocamento");
    ViewTransform v;
    v.setCanvasSize(4000, 4000);
    v.fit(1080, 2000);
    Vec2 c = v.canvasToScreen({2000, 2000});
    NEAR(c.x, 540, 0.5); NEAR(c.y, 1000, 0.5);
    v.applyGesture({500, 900}, {520, 950}, 1.7f, 0.6f);
    Vec2 p{1234, 567};
    Vec2 back = v.screenToCanvas(v.canvasToScreen(p));
    NEAR(back.x, p.x, 0.01); NEAR(back.y, p.y, 0.01);
    // NDC matrix agrees with canvasToScreen
    float m[9];
    v.toNdcMatrix(1080, 2000, m);
    Vec2 s = v.canvasToScreen(p);
    float nx = m[0] * p.x + m[3] * p.y + m[6], ny = m[1] * p.x + m[4] * p.y + m[7];
    NEAR(nx, s.x / 1080 * 2 - 1, 1e-4); NEAR(ny, 1 - s.y / 2000 * 2, 1e-4);
}

static void testSaveLoad() {
    std::puts("salvar e abrir (.dpic)");
    Document doc(1500, 900, {0.9f, 0.85f, 0.8f, 1});
    BrushParams b = hardBlack(25);
    b.color = {0.2f, 0.4f, 0.9f, 1};
    line(doc, b, {30, 30}, {1400, 800});
    const std::string path = "/tmp/drouin_test.dpic";
    std::string err;
    CHECK(saveDocument(doc.snapshot(), path, &err));
    auto loaded = loadDocument(path, &err);
    CHECK(loaded != nullptr);
    if (!loaded) { std::printf("  erro: %s\n", err.c_str()); return; }
    CHECK(loaded->width() == 1500 && loaded->height() == 900);
    CHECK(loaded->activeLayer()->tileCount() == doc.activeLayer()->tileCount());
    for (int i = 0; i < 50; ++i) {
        int x = 30 + i * 27, y = 30 + int(i * 27 * (770.0 / 1370.0));
        Color a = doc.samplePixel(x, y), c = loaded->samplePixel(x, y);
        NEAR(a.r, c.r, 1e-6); NEAR(a.b, c.b, 1e-6);
    }
    // saving in the middle of a stroke stores the pre-stroke state and the stroke continues
    doc.beginStroke(b);
    doc.strokeInput({100, 600, 1, 0, 0, 0});
    doc.strokeInput({300, 600, 1, 0, 0, 16});
    CHECK(saveDocument(doc.snapshot(), path, &err));
    doc.strokeInput({500, 600, 1, 0, 0, 32});
    doc.endStroke();
    CHECK(doc.samplePixel(450, 600).b > 0.85f && doc.samplePixel(450, 600).r < 0.3f);
    auto mid = loadDocument(path, &err);
    CHECK(mid && mid->samplePixel(200, 600).r > 0.85f);  // stroke not in the saved file
    CHECK(saveDocument(doc.snapshot(), path, &err));
    // corrupted file is rejected, not crashing
    FILE* f = std::fopen(path.c_str(), "r+b");
    std::fseek(f, 60, SEEK_SET); std::fputc(0x5A, f); std::fclose(f);
    CHECK(loadDocument(path, &err) == nullptr);
}


static void testViewExtras() {
    std::puts("espelho, rotação com ímã, zoom 100%");
    ViewTransform v;
    v.setCanvasSize(3000, 2000);
    v.fit(1000, 1600);
    Vec2 centre{500, 800};
    Vec2 under = v.screenToCanvas(centre);
    v.setMirroredAt(true, centre);
    Vec2 after = v.screenToCanvas(centre);
    NEAR(after.x, under.x, 0.01); NEAR(after.y, under.y, 0.01);
    // left/right swapped on screen
    CHECK(v.canvasToScreen({100, 1000}).x > v.canvasToScreen({2900, 1000}).x);
    Vec2 p{777, 333};
    Vec2 back = v.screenToCanvas(v.canvasToScreen(p));
    NEAR(back.x, p.x, 0.01); NEAR(back.y, p.y, 0.01);
    float m[9];
    v.toNdcMatrix(1000, 1600, m);
    Vec2 s = v.canvasToScreen(p);
    NEAR(m[0] * p.x + m[3] * p.y + m[6], s.x / 1000 * 2 - 1, 1e-4);
    NEAR(m[1] * p.x + m[4] * p.y + m[7], 1 - s.y / 1600 * 2, 1e-4);
    // rotation snaps near 90 degrees, but not far from it
    v.applyGesture(centre, centre, 1, 1.52f);  // ~87 degrees
    NEAR(v.rotation(), 1.5707963, 1e-5);
    v.applyGesture(centre, centre, 1, 0.2f);    // raw ~98.5 degrees -> no snap
    CHECK(std::fabs(v.rotation() - 1.5707963f) > 0.1f);
    v.endGesture();
    v.resetRotationAt(centre);
    NEAR(v.rotation(), 0, 1e-6);
    v.setZoomAt(1.0f, centre);
    NEAR(v.zoom(), 1.0, 1e-6);
}

static void testEllipseTiltVelocity() {
    std::puts("pincel oval, inclinação e velocidade");
    // flat dab, horizontal: wide in x, thin in y
    Document doc(400, 400);
    BrushParams b = hardBlack(80);
    b.roundness = 0.25f;
    b.angle = 0;
    doc.beginStroke(b);
    doc.strokeInput({200, 200, 1, 0, 0, 0});
    doc.endStroke();
    CHECK(doc.samplePixel(235, 200).r < 0.1f);   // inside along the major axis
    CHECK(doc.samplePixel(200, 215).r > 0.9f);   // outside along the minor axis
    // tilt flattens the dab
    BrushParams t = hardBlack(40);
    t.tiltRoundness = 1.0f;
    std::vector<Dab> dabs;
    StrokeSampler st(t, [&](const Dab& d) { dabs.push_back(d); });
    st.add({0, 0, 1, 1.0f, 0.0f, 0});
    CHECK(dabs.size() == 1 && dabs[0].roundness < 0.5f);
    StrokeSampler up(t, [&](const Dab& d) { dabs.push_back(d); });
    up.add({0, 0, 1, 0, 0, 0});
    NEAR(dabs.back().roundness, 1.0, 1e-6);
    // fast strokes get thinner with positive velocity dynamics
    BrushParams v = hardBlack(40);
    v.velocitySize = 1.0f;
    std::vector<float> slowR, fastR;
    StrokeSampler slow(v, [&](const Dab& d) { slowR.push_back(d.radius); });
    StrokeSampler fast(v, [&](const Dab& d) { fastR.push_back(d.radius); });
    for (int i = 0; i < 60; ++i) {
        slow.add({float(i) * 0.5f, 0, 1, 0, 0, i * 8.0});   // 0.06 px/ms
        fast.add({float(i) * 40.0f, 0, 1, 0, 0, i * 8.0});  // 5 px/ms
    }
    CHECK(!slowR.empty() && !fastR.empty());
    CHECK(fastR.back() < slowR.back() * 0.5f);
}

static void testDirtyRectsAndDither() {
    std::puts("retângulos alterados e pontilhado");
    Document doc(1024, 1024);
    doc.takeDirtyTiles();
    BrushParams b = hardBlack(10);
    doc.beginStroke(b);
    doc.strokeInput({100, 100, 1, 0, 0, 0});
    auto dirty = doc.takeDirtyTiles();
    CHECK(dirty.size() == 1);
    if (!dirty.empty()) {
        const TileRect& r = dirty[0].rect;
        CHECK(r.x0 >= 90 && r.x1 <= 111 && r.y0 >= 90 && r.y1 <= 111);  // only the dab area
    }
    doc.endStroke();
    // a very soft, transparent wide stroke must not show flat bands: neighbouring
    // pixels along the gradient should take many distinct values
    Document soft(600, 200);
    BrushParams s = hardBlack(300);
    s.hardness = 0; s.opacity = 0.15f;
    soft.beginStroke(s);
    soft.strokeInput({300, 100, 1, 0, 0, 0});
    soft.endStroke();
    int distinct = 0; int last = -1;
    for (int x = 160; x < 300; ++x) {
        int a = soft.activeLayer()->tile({x / 256, 0})->px[((100 % 256) * 256 + x % 256) * 4 + 3];
        if (a != last) ++distinct;
        last = a;
    }
    CHECK(distinct > 20);
}

static void testPrediction() {
    std::puts("predição do traço");
    Document doc(800, 400);
    BrushParams b = hardBlack(12);
    b.stabilization = 0;
    doc.beginStroke(b);
    for (int i = 0; i <= 10; ++i) doc.strokeInput({100.0f + i * 10, 200, 1, 0, 0, i * 8.0});  // 1.25 px/ms
    doc.updatePrediction(16.0f);
    CHECK(doc.overlayTargetLayer() == doc.activeLayer()->id());
    // overlay reaches ahead of the last real sample (x=200) ...
    TilePtr ot = doc.overlay().tile({0, 0});
    CHECK(ot && ot->px[((200 % 256) * 256 + 212) * 4 + 3] > 0);
    // ... but the document itself does not
    NEAR(doc.samplePixel(212, 200).r, 1.0, 0.001);
    doc.endStroke();
    CHECK(doc.overlayTargetLayer() == 0);
    CHECK(ot->isEmpty());                         // cleared
    NEAR(doc.samplePixel(212, 200).r, 1.0, 0.001); // prediction never became real
    CHECK(doc.history().undoCount() == 1);
    // the saved file contains no prediction
    std::string err;
    CHECK(saveDocument(doc.snapshot(), "/tmp/drouin_pred.dpic", &err));
    auto l = loadDocument("/tmp/drouin_pred.dpic", &err);
    CHECK(l && l->samplePixel(212, 200).r > 0.999f);
}


static void dot(Document& doc, BrushParams b, float x, float y) {
    doc.beginStroke(b);
    doc.strokeInput({x, y, 1, 0, 0, 0});
    doc.endStroke();
}

static void testLayers() {
    std::puts("camadas: criar, ordem, ocultar, opacidade, excluir, duplicar, desfazer");
    Document doc(600, 400);
    const uint32_t base = doc.activeLayerId();
    BrushParams red = hardBlack(40); red.color = {1, 0, 0, 1};
    dot(doc, red, 100, 100);
    const uint32_t top = doc.newLayer();
    CHECK(top != 0 && doc.activeLayerId() == top && doc.layers().size() == 2);
    BrushParams blue = hardBlack(40); blue.color = {0, 0, 1, 1};
    dot(doc, blue, 100, 100);
    CHECK(doc.samplePixel(100, 100).b > 0.99f);               // top wins
    doc.setLayerVisible(top, false);
    CHECK(doc.samplePixel(100, 100).r > 0.99f);
    doc.setLayerVisible(top, true);
    doc.setLayerOpacity(top, 0.3f);
    doc.setLayerOpacity(top, 0.5f);                            // coalesces with the previous step
    Color c = doc.samplePixel(100, 100);
    NEAR(c.r, 0.5, 0.02); NEAR(c.b, 0.5, 0.02);
    const size_t steps = doc.history().undoCount();
    doc.undo();                                                // one undo restores 100%
    CHECK(doc.history().undoCount() == steps - 1);
    CHECK(doc.samplePixel(100, 100).b > 0.99f);
    doc.redo();
    CHECK(doc.moveLayer(top, 0));                              // send blue below red
    CHECK(doc.samplePixel(100, 100).r > 0.99f);
    doc.undo();
    CHECK(doc.samplePixel(100, 100).b > 0.4f);
    const uint32_t dup = doc.duplicateLayer(base);
    CHECK(dup != 0 && doc.layers().size() == 3);
    CHECK(doc.layerById(dup)->tile({0, 0}) == doc.layerById(base)->tile({0, 0}));  // shares pixels
    CHECK(doc.deleteLayer(dup) && doc.layers().size() == 2);
    doc.undo();
    CHECK(doc.layers().size() == 3);
    CHECK(doc.clearLayer(base));
    CHECK(doc.layerById(base)->tileCount() == 0);
    doc.undo();
    CHECK(doc.layerById(base)->tileCount() > 0);
    // painting after structural edits still undoes correctly
    dot(doc, red, 300, 300);
    doc.undo();
    NEAR(doc.samplePixel(300, 300).r, 1.0, 0.001);
    NEAR(doc.samplePixel(300, 300).g, 1.0, 0.001);
}

static void testBlendModes() {
    std::puts("modos de mesclagem");
    Document doc(200, 200, {1, 1, 1, 1});
    BrushParams gray = hardBlack(60); gray.color = {0.5f, 0.5f, 0.5f, 1};
    dot(doc, gray, 100, 100);
    const uint32_t top = doc.newLayer();
    BrushParams g2 = hardBlack(60); g2.color = {0.5f, 0.5f, 0.5f, 1};
    dot(doc, g2, 100, 100);
    doc.setLayerBlend(top, BlendMode::Multiply);
    NEAR(doc.samplePixel(100, 100).r, 0.25, 0.01);
    doc.setLayerBlend(top, BlendMode::Screen);
    NEAR(doc.samplePixel(100, 100).r, 0.75, 0.01);
    doc.setLayerBlend(top, BlendMode::Add);
    NEAR(doc.samplePixel(100, 100).r, 1.0, 0.01);
    doc.setLayerBlend(top, BlendMode::Lighten);
    NEAR(doc.samplePixel(100, 100).r, 0.5, 0.01);
    // multiply over white paper outside the lower dot leaves the top colour
    doc.setLayerBlend(top, BlendMode::Multiply);
    NEAR(doc.samplePixel(100, 100).r, 0.25, 0.01);
}

static void testMaskClipAlphaLock() {
    std::puts("máscara, recorte e bloqueio de transparência");
    Document doc(400, 200);
    const uint32_t base = doc.activeLayerId();
    BrushParams red = hardBlack(80); red.color = {1, 0, 0, 1};
    dot(doc, red, 100, 100);
    // mask: paint black hides, erase reveals
    CHECK(doc.addMask(base));
    doc.setPaintTarget(Channel::Mask);
    BrushParams hide = hardBlack(20);
    dot(doc, hide, 100, 100);
    NEAR(doc.samplePixel(100, 100).g, 1.0, 0.01);              // hidden -> paper
    CHECK(doc.samplePixel(80, 100).g < 0.05f);                 // rest still red
    CHECK(doc.layerById(base)->tile({0, 0})->px[(100 * 256 + 100) * 4 + 3] == 255);  // pixels untouched
    BrushParams reveal = hardBlack(20); reveal.tool = BlendTool::Erase;
    dot(doc, reveal, 100, 100);
    CHECK(doc.samplePixel(100, 100).g < 0.05f);
    dot(doc, hide, 100, 100);
    CHECK(doc.applyMask(base));
    CHECK(!doc.layerById(base)->hasMask());
    CHECK(doc.layerById(base)->tile({0, 0})->px[(100 * 256 + 100) * 4 + 3] < 10);
    doc.undo();
    CHECK(doc.layerById(base)->hasMask());
    doc.setPaintTarget(Channel::Color);

    // clipping: a big blue dot clipped to the red layer shows only inside red
    const uint32_t clip = doc.newLayer();
    BrushParams blue = hardBlack(160); blue.color = {0, 0, 1, 1};
    dot(doc, blue, 150, 100);
    doc.setLayerClipped(clip, true);
    CHECK(doc.samplePixel(90, 100).b > 0.99f);                  // inside red: blue
    CHECK(doc.samplePixel(200, 100).r > 0.99f && doc.samplePixel(200, 100).b > 0.99f);  // outside red: paper
    doc.setLayerClipped(clip, false);
    CHECK(doc.samplePixel(200, 100).r < 0.01f);

    // alpha lock: recolour without spreading
    Document a(300, 300);
    dot(a, red, 150, 150);
    a.setLayerAlphaLock(a.activeLayerId(), true);
    BrushParams green = hardBlack(200); green.color = {0, 1, 0, 1};
    dot(a, green, 150, 150);
    CHECK(a.samplePixel(150, 150).g > 0.99f);
    CHECK(a.samplePixel(150, 230).r > 0.99f && a.samplePixel(150, 230).b > 0.99f);  // outside the dot unchanged
}

static void testMergeAndImport() {
    std::puts("mesclar para baixo e importar imagem");
    Document doc(300, 300);
    BrushParams red = hardBlack(60); red.color = {1, 0, 0, 1};
    dot(doc, red, 100, 100);
    const uint32_t top = doc.newLayer();
    BrushParams g = hardBlack(60); g.color = {0.5f, 0.5f, 0.5f, 1};
    dot(doc, g, 120, 100);
    doc.setLayerBlend(top, BlendMode::Multiply);
    const Color before = doc.samplePixel(110, 100), outside = doc.samplePixel(140, 100);
    CHECK(doc.mergeDown(top));
    CHECK(doc.layers().size() == 1);
    Color after = doc.samplePixel(110, 100), out2 = doc.samplePixel(140, 100);
    NEAR(after.r, before.r, 0.01); NEAR(after.g, before.g, 0.01);
    NEAR(out2.r, outside.r, 0.01);
    doc.undo();
    CHECK(doc.layers().size() == 2);
    // import a 2x2 image scaled nothing, at (10,10)
    uint8_t img[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 0};
    const uint32_t id = doc.importImage(img, 2, 2, 10, 10, "imagem");
    CHECK(id != 0 && doc.activeLayerId() == id);
    CHECK(doc.samplePixel(11, 10).g > 0.99f);
    CHECK(doc.samplePixel(10, 11).b > 0.99f);
    int tw, th;
    auto th1 = doc.thumbnail(id, 64, &tw, &th);
    CHECK(tw == 64 && th == 64 && th1.size() == 64u * 64u);
}

static void testSelection() {
    std::puts("seleção: retângulo, elipse, laço, somar/subtrair, inverter, pintar dentro");
    Document doc(512, 512);
    doc.selectRect(100, 100, 200, 200, SelectMode::Replace);
    CHECK(doc.selection().active);
    CHECK(doc.selection().value(150, 150) == 255 && doc.selection().value(250, 150) == 0);
    int edge = doc.selection().value(100, 150);   // pixel exactly at the border -> full
    CHECK(edge == 255);
    doc.selectEllipse(300, 300, 50, 50, SelectMode::Add);
    CHECK(doc.selection().value(300, 300) == 255 && doc.selection().value(150, 150) == 255);
    int aa = doc.selection().value(349, 300);
    CHECK(aa > 0 && aa < 255 + 1);
    doc.selectRect(140, 140, 160, 160, SelectMode::Subtract);
    CHECK(doc.selection().value(150, 150) == 0 && doc.selection().value(110, 110) == 255);
    // a stroke across the canvas only lands inside the selection
    line(doc, hardBlack(30), {0, 120}, {511, 120});
    CHECK(doc.samplePixel(150, 120).r < 0.05f);
    NEAR(doc.samplePixel(250, 120).r, 1.0, 0.001);
    doc.invertSelection();
    line(doc, hardBlack(30), {0, 400}, {511, 400});
    CHECK(doc.samplePixel(50, 400).r < 0.05f);
    // lasso
    doc.selectPolygon({{10, 10}, {90, 10}, {50, 80}}, SelectMode::Replace);
    CHECK(doc.selection().value(50, 30) == 255 && doc.selection().value(85, 70) == 0);
    doc.clearSelection();
    CHECK(!doc.selection().active && doc.selection().value(0, 0) == 255);
    doc.undo();
    CHECK(doc.selection().active);
    doc.selectAll();
    CHECK(doc.selection().value(511, 511) == 255);
}

static void testTransform() {
    std::puts("transformação: mover, escalar, cancelar, seleção");
    Document doc(600, 400);
    BrushParams b = hardBlack(40);
    dot(doc, b, 100, 100);
    CHECK(doc.beginTransform());
    CHECK(doc.samplePixel(100, 100).r > 0.99f);                // lifted off the layer
    Affine t; t.tx = 300; t.ty = 100;
    doc.setTransform(t);
    doc.commitTransform();
    CHECK(doc.samplePixel(100, 100).r > 0.99f);
    CHECK(doc.samplePixel(400, 200).r < 0.05f);                // moved
    doc.undo();
    CHECK(doc.samplePixel(100, 100).r < 0.05f && doc.samplePixel(400, 200).r > 0.99f);
    // scale x2 around the dot centre
    CHECK(doc.beginTransform());
    Affine s; s.a = 2; s.d = 2; s.tx = -100; s.ty = -100;      // (100,100) stays fixed
    doc.setTransform(s);
    doc.commitTransform();
    CHECK(doc.samplePixel(135, 100).r < 0.05f);               // radius 20 -> 40
    // cancel restores exactly
    const Color c0 = doc.samplePixel(130, 100);
    CHECK(doc.beginTransform());
    Affine m; m.tx = 50; doc.setTransform(m);
    doc.cancelTransform();
    NEAR(doc.samplePixel(130, 100).r, c0.r, 1e-6);
    // transform only the selected half
    Document d2(400, 400);
    line(d2, hardBlack(20), {50, 200}, {350, 200});
    d2.selectRect(200, 0, 400, 400, SelectMode::Replace);
    CHECK(d2.beginTransform());
    Affine up; up.ty = -100; d2.setTransform(up);
    d2.commitTransform();
    CHECK(d2.samplePixel(100, 200).r < 0.05f);                // left half stayed
    CHECK(d2.samplePixel(300, 100).r < 0.05f);                // right half moved up
    NEAR(d2.samplePixel(300, 200).r, 1.0, 0.01);
    CHECK(d2.selection().value(300, 50) == 255 && d2.selection().value(300, 350) == 0);  // selection moved too
    // nothing selected -> transform refuses
    d2.selectRect(0, 0, 10, 10, SelectMode::Replace);
    CHECK(!d2.beginTransform());
}

static void testBrushTextures() {
    std::puts("grão, dispersão e variação");
    Document doc(400, 400);
    BrushParams g = hardBlack(80);
    g.grain = 1.0f;
    dot(doc, g, 200, 200);
    int lo = 255, hi = 0;
    for (int x = 180; x < 220; ++x) {
        int a = doc.activeLayer()->tile({0, 0})->px[((200) * 256 + x) * 4 + 3];
        lo = std::min(lo, a); hi = std::max(hi, a);
    }
    CHECK(hi - lo > 60);  // grain makes the solid dab uneven
    BrushParams sp = hardBlack(10);
    sp.scatter = 2.0f; sp.dabsPerStep = 4; sp.sizeJitter = 0.5f;
    std::vector<Dab> dabs;
    StrokeSampler s(sp, [&](const Dab& d) { dabs.push_back(d); });
    for (int i = 0; i < 20; ++i) s.add({100.0f + i * 2, 100, 1, 0, 0, i * 8.0});
    CHECK(dabs.size() >= 4);
    float maxOff = 0;
    for (auto& d : dabs) maxOff = std::max(maxOff, std::fabs(d.y - 100));
    CHECK(maxOff > 3.0f);
}

static void testFileV2() {
    std::puts("arquivo v2 com propriedades e máscara");
    Document doc(500, 300);
    BrushParams red = hardBlack(60); red.color = {1, 0, 0, 1};
    dot(doc, red, 100, 100);
    const uint32_t top = doc.newLayer();
    dot(doc, hardBlack(60), 120, 100);
    doc.setLayerBlend(top, BlendMode::Screen);
    doc.setLayerOpacity(top, 0.6f);
    doc.setLayerName(top, "Sombra ç");
    doc.setLayerClipped(top, true);
    doc.addMask(top);
    doc.setPaintTarget(Channel::Mask);
    dot(doc, hardBlack(20), 120, 100);
    doc.setPaintTarget(Channel::Color);
    std::string err;
    CHECK(saveDocument(doc.snapshot(), "/tmp/drouin_v2.dpic", &err));
    auto l = loadDocument("/tmp/drouin_v2.dpic", &err);
    CHECK(l != nullptr);
    if (!l) return;
    CHECK(l->layers().size() == 2);
    const Layer& lt = *l->layers()[1];
    CHECK(lt.name() == "Sombra ç" && lt.blend() == BlendMode::Screen && lt.clipped() && lt.hasMask());
    NEAR(lt.opacity(), 0.6, 1e-6);
    for (int x = 60; x < 160; x += 7) {
        Color a = doc.samplePixel(x, 100), b = l->samplePixel(x, 100);
        NEAR(a.r, b.r, 1e-5); NEAR(a.g, b.g, 1e-5);
    }
}


static Color mix1(BlendMode m, float s, float b) {
    float out[3]; const float S[3] = {s, s, s}, B[3] = {b, b, b};
    blendStraight(m, S, B, out);
    return {out[0], out[1], out[2], 1};
}

static void testAdvancedBlend() {
    std::puts("modos avançados (fórmulas W3C) e Clarear exato");
    NEAR(mix1(BlendMode::Overlay, 0.5f, 0.25f).r, 0.25, 1e-5);
    NEAR(mix1(BlendMode::Overlay, 0.5f, 0.75f).r, 0.75, 1e-5);
    NEAR(mix1(BlendMode::HardLight, 0.25f, 0.5f).r, 0.25, 1e-5);
    NEAR(mix1(BlendMode::SoftLight, 0.5f, 0.3f).r, 0.3, 1e-5);   // 50% grey is neutral
    NEAR(mix1(BlendMode::Darken, 0.2f, 0.7f).r, 0.2, 1e-6);
    NEAR(mix1(BlendMode::Difference, 0.2f, 0.7f).r, 0.5, 1e-6);
    NEAR(mix1(BlendMode::Exclusion, 0.5f, 0.5f).r, 0.5, 1e-6);
    NEAR(mix1(BlendMode::ColorDodge, 0.5f, 0.25f).r, 0.5, 1e-6);
    NEAR(mix1(BlendMode::ColorBurn, 0.5f, 0.75f).r, 0.5, 1e-6);
    NEAR(mix1(BlendMode::LinearBurn, 0.5f, 0.75f).r, 0.25, 1e-6);
    NEAR(mix1(BlendMode::Subtract, 0.25f, 0.75f).r, 0.5, 1e-6);
    NEAR(mix1(BlendMode::Divide, 0.5f, 0.25f).r, 0.5, 1e-6);
    // Luminosity of grey onto red keeps... a grey-luminance red
    const float red[3] = {1, 0, 0}, grey[3] = {0.5f, 0.5f, 0.5f};
    float o[3];
    blendStraight(BlendMode::Color, red, grey, o);   // red hue at grey's luminance
    NEAR(0.3f * o[0] + 0.59f * o[1] + 0.11f * o[2], 0.5, 1e-3);
    CHECK(o[0] > o[1] && o[0] > o[2]);
    blendStraight(BlendMode::Luminosity, grey, red, o);  // red at grey's luminance
    NEAR(0.3f * o[0] + 0.59f * o[1] + 0.11f * o[2], 0.5, 1e-3);
    // full document: Lighten over a soft edge is now exact (no GL_MAX approximation)
    Document doc(200, 200, {0.6f, 0.6f, 0.6f, 1});
    const uint32_t top = doc.newLayer();
    BrushParams soft = hardBlack(80); soft.hardness = 0; soft.color = {0.2f, 0.2f, 0.2f, 1};
    dot(doc, soft, 100, 100);
    doc.setLayerBlend(top, BlendMode::Lighten);
    NEAR(doc.samplePixel(100, 100).r, 0.6, 0.01);      // darker source never darkens with Lighten
    NEAR(doc.samplePixel(125, 100).r, 0.6, 0.01);
    doc.setLayerBlend(top, BlendMode::Overlay);
    CHECK(doc.samplePixel(100, 100).r < 0.45f);
}

static void testGroups() {
    std::puts("grupos: agrupar, mover para dentro/fora, isolamento, achatar, duplicar, arquivo");
    Document doc(300, 300, {1, 1, 1, 1});
    const uint32_t a = doc.activeLayerId();
    BrushParams red = hardBlack(60); red.color = {1, 0, 0, 1};
    dot(doc, red, 100, 100);
    const uint32_t b = doc.newLayer();
    BrushParams grey = hardBlack(60); grey.color = {0.5f, 0.5f, 0.5f, 1};
    dot(doc, grey, 100, 100);
    doc.setLayerBlend(b, BlendMode::Multiply);
    const Color looseMul = doc.samplePixel(100, 100);
    NEAR(looseMul.r, 0.5, 0.01); NEAR(looseMul.g, 0.0, 0.01);
    // group the multiply layer alone: inside an isolated group it multiplies with nothing
    const uint32_t g = doc.newGroup(b);
    CHECK(g != 0 && doc.layers().size() == 3);
    CHECK(doc.layerById(b)->parent() == g && doc.layers()[2]->id() == g);
    Color iso = doc.samplePixel(100, 100);
    NEAR(iso.r, 0.5, 0.01); NEAR(iso.g, 0.5, 0.01);   // grey over red (normal group)
    doc.setLayerBlend(g, BlendMode::Multiply);
    NEAR(doc.samplePixel(100, 100).r, 0.5, 0.01); NEAR(doc.samplePixel(100, 100).g, 0.0, 0.01);
    doc.setLayerOpacity(g, 0.0f);
    NEAR(doc.samplePixel(100, 100).g, 0.0, 0.01); CHECK(doc.samplePixel(100, 100).r > 0.99f);
    doc.setLayerOpacity(g, 1.0f);
    doc.setLayerVisible(g, false);
    CHECK(doc.samplePixel(100, 100).r > 0.99f && doc.samplePixel(100, 100).g < 0.01f);
    doc.setLayerVisible(g, true);
    // move red layer up: it enters the group as its lowest child
    CHECK(doc.moveLayerUp(a));
    CHECK(doc.layerById(a)->parent() == g);
    CHECK(doc.subtreeStart(doc.layerIndex(g)) == 0);
    // move it down again: leaves the group
    CHECK(doc.moveLayerDown(a));
    CHECK(doc.layerById(a)->parent() == 0);
    // move b up: it's the top child, so it leaves the group upwards
    CHECK(doc.moveLayerUp(b));
    CHECK(doc.layerById(b)->parent() == 0 && doc.layers().back()->id() == b);
    doc.undo();
    CHECK(doc.layerById(b)->parent() == g);
    // duplicate the group: new ids, children follow
    const uint32_t g2 = doc.duplicateLayer(g);
    CHECK(g2 != 0 && doc.layers().size() == 5);
    int children = 0;
    for (auto& l : doc.layers()) if (l->parent() == g2) ++children;
    CHECK(children == 1);
    doc.undo();
    // save/load keeps the tree
    std::string err;
    CHECK(saveDocument(doc.snapshot(), "/tmp/drouin_v3.dpic", &err));
    auto l = loadDocument("/tmp/drouin_v3.dpic", &err);
    CHECK(l && l->layers().size() == 3 && l->layers()[2]->isGroup() && l->layers()[1]->parent() == l->layers()[2]->id());
    if (l) { NEAR(l->samplePixel(100, 100).r, doc.samplePixel(100, 100).r, 1e-5); NEAR(l->samplePixel(100, 100).g, doc.samplePixel(100, 100).g, 1e-5); }
    // flatten: same look, one layer
    const Color before = doc.samplePixel(100, 100);
    CHECK(doc.flattenGroup(g));
    CHECK(doc.layers().size() == 2 && !doc.layers()[1]->isGroup());
    NEAR(doc.samplePixel(100, 100).r, before.r, 0.01); NEAR(doc.samplePixel(100, 100).g, before.g, 0.01);
    doc.undo();
    // ungroup
    CHECK(doc.ungroup(g));
    CHECK(doc.layers().size() == 2 && doc.layerById(b)->parent() == 0);
    // deleting a group deletes its children but never the last paintable layer
    const uint32_t g3 = doc.newGroup(b);
    CHECK(doc.deleteLayer(g3) && doc.layers().size() == 1);
    CHECK(!doc.deleteLayer(doc.layers()[0]->id()));
    // painting on a group does nothing
    Document d2(100, 100);
    const uint32_t gg = d2.newGroup(d2.activeLayerId());
    d2.setActiveLayer(gg);
    dot(d2, red, 50, 50);
    CHECK(!d2.canUndo() || d2.history().topLabel() != "Pincel");
}

static void testDistort() {
    std::puts("distorção em perspectiva");
    Homography id;
    CHECK(id.isIdentity());
    CanvasRect r{0, 0, 100, 100};
    const Vec2 q[4] = {{10, 10}, {90, 20}, {80, 90}, {20, 80}};
    Homography h = Homography::rectToQuad(r, q);
    for (int i = 0; i < 4; ++i) {
        const Vec2 c[4] = {{0, 0}, {100, 0}, {100, 100}, {0, 100}};
        Vec2 p = h.apply(c[i]);
        NEAR(p.x, q[i].x, 1e-3); NEAR(p.y, q[i].y, 1e-3);
    }
    Vec2 back = h.inverse().apply(h.apply({37, 61}));
    NEAR(back.x, 37, 1e-3); NEAR(back.y, 61, 1e-3);
    // squeeze the right side of a solid square: perspective trapezoid
    Document doc(400, 400);
    BrushParams big = hardBlack(200);
    dot(doc, big, 200, 200);
    CHECK(doc.beginTransform());
    const CanvasRect b = doc.floatingBounds();
    const Vec2 quad[4] = {{b.x0, b.y0}, {b.x1, b.y0 + 60}, {b.x1, b.y1 - 60}, {b.x0, b.y1}};
    doc.setTransformQuad(quad);
    CHECK(!doc.transform().isAffine());
    const Vec2 bad[4] = {{b.x0, b.y0}, {b.x1, b.y1}, {b.x1, b.y0}, {b.x0, b.y1}};  // folded: rejected
    doc.setTransformQuad(bad);
    CHECK(!doc.transform().isAffine());
    doc.commitTransform();
    CHECK(doc.samplePixel(110, 200).r < 0.05f);                // left edge kept
    CHECK(doc.samplePixel(290, 200).r < 0.05f);                // right middle kept
    CHECK(doc.samplePixel(265, 135).r > 0.95f);                // top right squeezed away
    doc.undo();
    CHECK(doc.samplePixel(265, 135).r < 0.05f);
}

static void testLiquify() {
    std::puts("liquify: empurrar, girar, contrair, restaurar sem embaçar");
    Document doc(400, 400);
    line(doc, hardBlack(10), {50, 200}, {350, 200});
    CHECK(doc.beginLiquify());
    for (int i = 0; i < 10; ++i) doc.liquifyDab(LiquifyMode::Push, 200, 200 + i * 4.0f, 0, 4, 60, 1.0f);
    CHECK(doc.samplePixel(200, 200).r > 0.5f);   // line pushed away from its old place
    bool moved = false;
    for (int y = 205; y < 250; ++y) if (doc.samplePixel(200, y).r < 0.2f) moved = true;
    CHECK(moved);
    CHECK(doc.samplePixel(60, 200).r < 0.05f);   // outside the brush untouched
    // restore brings it back exactly (resampled from the original)
    for (int i = 0; i < 40; ++i) doc.liquifyDab(LiquifyMode::Restore, 200, 215, 0, 0, 90, 1.0f);
    CHECK(doc.samplePixel(200, 200).r < 0.1f);
    doc.liquifyDab(LiquifyMode::TwirlCW, 200, 200, 0, 0, 50, 1.0f);
    doc.liquifyDab(LiquifyMode::Pinch, 120, 200, 0, 0, 40, 1.0f);
    doc.commitLiquify();
    CHECK(!doc.liquifyActive() && doc.history().topLabel() == "Liquify");
    doc.undo();
    CHECK(doc.samplePixel(200, 200).r < 0.05f && doc.samplePixel(120, 200).r < 0.05f);
    // cancel restores
    CHECK(doc.beginLiquify());
    doc.liquifyDab(LiquifyMode::Push, 200, 200, 0, 30, 60, 1.0f);
    doc.cancelLiquify();
    CHECK(doc.samplePixel(200, 200).r < 0.05f);
}

static void testWetPaint() {
    std::puts("tinta úmida, borrar e cerdas");
    Document doc(400, 200);
    BrushParams red = hardBlack(60); red.color = {1, 0, 0, 1};
    line(doc, red, {40, 100}, {160, 100});
    BrushParams blue = hardBlack(40); blue.color = {0, 0, 1, 1};
    blue.wetMix = 0.8f; blue.paintLoad = 1.0f;
    line(doc, blue, {100, 100}, {300, 100}, 1.0f, 60);
    // blue picked up red while crossing it, and still carries some red beyond
    Color c = doc.samplePixel(180, 100);
    CHECK(c.r > 0.1f && c.b > 0.3f);
    CHECK(doc.samplePixel(130, 100).r > 0.2f && doc.samplePixel(130, 100).b > 0.4f);  // mixed, purple
    // dry blue on the same path is pure blue there
    Document dry(400, 200);
    line(dry, red, {40, 100}, {160, 100});
    BrushParams pure = blue; pure.wetMix = 0;
    line(dry, pure, {100, 100}, {300, 100}, 1.0f, 60);
    CHECK(dry.samplePixel(200, 100).r < 0.02f);
    // smudge drags red into white without adding colour
    Document sm(400, 200);
    line(sm, red, {40, 100}, {120, 100});
    BrushParams smudge = hardBlack(40); smudge.smudge = true; smudge.opacity = 1;
    line(sm, smudge, {80, 100}, {250, 100}, 1.0f, 60);
    Color dragged = sm.samplePixel(170, 100);
    CHECK(dragged.g < 0.9f && dragged.r > 0.9f);   // reddish, not white
    // paint load runs out along the stroke
    Document ld(800, 200);
    BrushParams fade = hardBlack(30); fade.wetMix = 0.01f; fade.paintLoad = 0.0f;
    line(ld, fade, {20, 100}, {780, 100}, 1.0f, 200);
    CHECK(ld.samplePixel(40, 100).r < ld.samplePixel(760, 100).r);
    // bristles make streaks across the tip
    Document br(300, 300);
    BrushParams bris = hardBlack(80); bris.bristles = 1.0f; bris.angleFollowsStroke = true;
    line(br, bris, {50, 150}, {250, 150});
    int lo = 255, hi = 0;
    for (int y = 120; y < 180; ++y) {
        int a = br.activeLayer()->tile({0, 0})->px[(y * 256 + 150) * 4 + 3];
        lo = std::min(lo, a); hi = std::max(hi, a);
    }
    CHECK(hi - lo > 80);
}


static void testBrushPreview() {
    std::puts("prévia de pincel feita pelo motor");
    BrushParams ink; ink.size = 12; ink.hardness = 1;
    auto px = renderBrushPreview(ink, 200, 64, {1, 1, 1, 1}, {0.4f, 0.4f, 0.4f, 1});
    CHECK(px.size() == 200u * 64u);
    int opaque = 0;
    for (uint32_t v : px) if ((v >> 24) > 200) ++opaque;
    CHECK(opaque > 300);
    // grain brush: more partially transparent pixels than the solid ink
    BrushParams grainy = ink; grainy.grain = 0.9f; grainy.size = 20;
    auto g = renderBrushPreview(grainy, 200, 64, {1, 1, 1, 1}, {0.4f, 0.4f, 0.4f, 1});
    int partial = 0;
    for (uint32_t v : g) { int a = v >> 24; if (a > 10 && a < 200) ++partial; }
    CHECK(partial > 400);
    // smudge alone on an empty canvas would show nothing; the base band makes it visible
    BrushParams sm; sm.smudge = true; sm.size = 24;
    auto s = renderBrushPreview(sm, 200, 64, {1, 1, 1, 1}, {0.4f, 0.4f, 0.4f, 1});
    int visible = 0;
    for (uint32_t v : s) if ((v >> 24) > 30) ++visible;
    CHECK(visible > 500);
    // huge brushes are scaled to fit
    BrushParams big; big.size = 400;
    auto b = renderBrushPreview(big, 200, 64, {1, 1, 1, 1}, {0, 0, 0, 1});
    CHECK((b[0] >> 24) == 0);  // corner stays clear
}


static void testSymmetryAndJitter() {
    std::puts("simetria e variação de cor");
    Document doc(400, 400);
    Symmetry sym; sym.mode = SymmetryMode::Vertical; sym.cx = 200; sym.cy = 200;
    doc.setSymmetry(sym);
    dot(doc, hardBlack(20), 100, 150);
    CHECK(doc.samplePixel(300, 150).r < 0.05f);     // mirrored copy
    CHECK(doc.history().undoCount() == 1);           // one stroke, one step
    sym.mode = SymmetryMode::Radial; sym.count = 4;
    doc.setSymmetry(sym);
    dot(doc, hardBlack(20), 200, 100);
    CHECK(doc.samplePixel(300, 200).r < 0.05f && doc.samplePixel(200, 300).r < 0.05f && doc.samplePixel(100, 200).r < 0.05f);
    sym.mode = SymmetryMode::Kaleidoscope; sym.count = 3;
    doc.setSymmetry(sym);
    Document k(400, 400);
    k.setSymmetry(sym);
    dot(k, hardBlack(10), 260, 170);                 // mirror across the horizontal axis
    CHECK(k.samplePixel(260, 230).r < 0.05f);
    // colour dynamics per dab produce varied hues in one stroke
    Document c(600, 100);
    BrushParams j = hardBlack(16); j.color = {1, 0, 0, 1}; j.hueJitter = 0.6f;
    line(c, j, {20, 50}, {580, 50}, 1.0f, 80);
    float minG = 1, maxG = 0, minB = 1, maxB = 0;
    for (int x = 40; x < 560; x += 13) { Color p = c.samplePixel(x, 50); minG = std::min(minG, p.g); maxG = std::max(maxG, p.g); minB = std::min(minB, p.b); maxB = std::max(maxB, p.b); }
    CHECK(maxG - minG > 0.2f || maxB - minB > 0.2f);
    // per stroke: one colour for the whole stroke
    Document c2(600, 100);
    j.colorJitterPerStroke = true;
    line(c2, j, {20, 50}, {580, 50}, 1.0f, 80);
    Color a = c2.samplePixel(100, 50), b = c2.samplePixel(500, 50);
    NEAR(a.r, b.r, 0.02); NEAR(a.g, b.g, 0.02); NEAR(a.b, b.b, 0.02);
}

static void testFill() {
    std::puts("preenchimento: tolerância, falhas, seleção, todas as camadas");
    Document doc(300, 300);
    // a closed square outline with a 3 px gap on the right side
    BrushParams pen = hardBlack(4);
    line(doc, pen, {50, 50}, {250, 50});
    line(doc, pen, {50, 250}, {250, 250});
    line(doc, pen, {50, 50}, {50, 250});
    line(doc, pen, {250, 50}, {250, 146});
    line(doc, pen, {250, 154}, {250, 250});
    FillParams f; f.x = 150; f.y = 150; f.color = {1, 0, 0, 1}; f.tolerance = 0.2f;
    // plain fill leaks through the gap and floods the whole canvas
    CHECK(doc.fill(f));
    CHECK(doc.samplePixel(10, 10).g < 0.05f);
    doc.undo();
    NEAR(doc.samplePixel(150, 150).g, 1.0, 0.001);
    // smart fill closes the gap: inside red, outside untouched
    f.gapClose = 10;
    CHECK(doc.fill(f));
    CHECK(doc.samplePixel(150, 150).r > 0.99f && doc.samplePixel(150, 150).g < 0.01f);
    NEAR(doc.samplePixel(10, 10).g, 1.0, 0.001);
    NEAR(doc.samplePixel(280, 150).g, 1.0, 0.001);
    doc.undo();
    // reference "all layers": fill on an empty layer, bounded by lines on the layer below
    doc.newLayer();
    f.allLayers = true;
    CHECK(doc.fill(f));
    CHECK(doc.activeLayer()->tileCount() > 0);
    CHECK(doc.samplePixel(150, 150).r > 0.99f);
    NEAR(doc.samplePixel(10, 10).g, 1.0, 0.001);
    doc.undo();
    // selection limits the fill
    doc.selectRect(0, 0, 150, 300, SelectMode::Replace);
    f.x = 100;  // the seed must be inside the selection
    CHECK(doc.fill(f));
    CHECK(doc.samplePixel(100, 150).g < 0.01f);
    NEAR(doc.samplePixel(200, 150).g, 1.0, 0.001);
}

static uint32_t be32(const std::vector<uint8_t>& b, size_t at) { return (uint32_t(b[at]) << 24) | (uint32_t(b[at + 1]) << 16) | (uint32_t(b[at + 2]) << 8) | b[at + 3]; }

static void testExport() {
    std::puts("exportação: PackBits, PSD com camadas/grupos/máscara, TIFF, achatar");
    // PackBits round trip
    std::vector<uint8_t> src = {1, 1, 1, 1, 2, 3, 4, 4, 4, 5};
    std::vector<uint8_t> packed;
    packBits(src.data(), int(src.size()), packed);
    std::vector<uint8_t> back;
    for (size_t i = 0; i < packed.size();) {
        int8_t n = int8_t(packed[i++]);
        if (n >= 0) { for (int k = 0; k <= n; ++k) back.push_back(packed[i++]); }
        else if (n != -128) { for (int k = 0; k < 1 - n; ++k) back.push_back(packed[i]); ++i; }
    }
    CHECK(back == src);
    // document with a group, a mask and a blend mode
    Document doc(320, 200, {1, 1, 1, 1});
    BrushParams red = hardBlack(60); red.color = {1, 0, 0, 1};
    dot(doc, red, 80, 100);
    const uint32_t top = doc.newLayer();
    dot(doc, hardBlack(40), 200, 100);
    doc.setLayerBlend(top, BlendMode::Multiply);
    doc.setLayerName(top, "Sombra ç");
    doc.addMask(top);
    doc.setPaintTarget(Channel::Mask);
    dot(doc, hardBlack(10), 200, 100);
    doc.setPaintTarget(Channel::Color);
    doc.newGroup(top);
    // flatten matches the composite
    auto flat = doc.flattenRGBA(true);
    CHECK(flat.size() == 320u * 200u * 4u);
    Color c = doc.samplePixel(80, 100);
    NEAR(flat[(100 * 320 + 80) * 4 + 0] / 255.0, c.r, 0.01);
    NEAR(flat[(100 * 320 + 80) * 4 + 1] / 255.0, c.g, 0.01);
    auto clear = doc.flattenRGBA(false);
    CHECK(clear[(5 * 320 + 5) * 4 + 3] == 0);   // no paper: transparent
    std::string err;
    CHECK(writePsd(doc, "/tmp/drouin.psd", 300, &err));
    FILE* f = std::fopen("/tmp/drouin.psd", "rb");
    std::vector<uint8_t> psd;
    if (f) { int ch; while ((ch = std::fgetc(f)) != EOF) psd.push_back(uint8_t(ch)); std::fclose(f); }
    CHECK(psd.size() > 100 && std::memcmp(psd.data(), "8BPS", 4) == 0);
    CHECK(be32(psd, 14) == 200 && be32(psd, 18) == 320);
    // skip colour mode + resources, read layer count
    size_t at = 26;
    at += 4 + be32(psd, at);           // colour mode data
    at += 4 + be32(psd, at);           // image resources
    at += 4;                           // layer & mask section length
    at += 4;                           // layer info length
    const int count = int16_t((psd[at] << 8) | psd[at + 1]);
    CHECK(count == 4);                 // red, divider, shadow, group
    bool hasName = false, hasMul = false, hasLsct = false;
    for (size_t i = 0; i + 4 < psd.size() && i < 200000; ++i) {
        if (!std::memcmp(&psd[i], "luni", 4)) hasName = true;
        if (!std::memcmp(&psd[i], "mul ", 4)) hasMul = true;
        if (!std::memcmp(&psd[i], "lsct", 4)) hasLsct = true;
    }
    CHECK(hasName && hasMul && hasLsct);
    CHECK(writeTiff(flat.data(), 320, 200, 300, "/tmp/drouin.tif", &err));
    FILE* t = std::fopen("/tmp/drouin.tif", "rb");
    char hdr[4] = {0};
    if (t) { CHECK(std::fread(hdr, 1, 4, t) == 4); std::fclose(t); }
    CHECK(hdr[0] == 'I' && hdr[1] == 'I' && hdr[2] == 42);
}

static void benchmark() {
    std::puts("desempenho (referência no host)");
    Document doc(4000, 4000);
    BrushParams b = hardBlack(120);
    b.hardness = 0.5f;
    auto t0 = std::chrono::steady_clock::now();
    int strokes = 20;
    for (int i = 0; i < strokes; ++i) line(doc, b, {100.0f, 100.0f + i * 190}, {3900.0f, 300.0f + i * 180}, 1.0f, 200);
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::printf("  20 traços de ~3800px, pincel 120px em tela 4000x4000: %.1f ms (%.2f ms/traço)\n", ms, ms / strokes);
    std::printf("  blocos na camada: %zu, histórico retido: %.1f MB\n",
                doc.activeLayer()->tileCount(), doc.history().retainedBytes() / 1048576.0);
    for (int i = 0; i < 60; ++i) doc.undo();
    CHECK(doc.activeLayer()->tileCount() == 0);
    // per-frame budget view: a 1-frame chunk of input (~60 px of movement) with a 300 px soft brush
    BrushParams big = hardBlack(300);
    big.hardness = 0.2f;
    doc.beginStroke(big);
    auto f0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; ++i) doc.strokeInput({500.0f + i * 15, 2000, 1, 0, 0, i * 4.0});
    auto f1 = std::chrono::steady_clock::now();
    doc.endStroke();
    double total = std::chrono::duration<double, std::milli>(f1 - f0).count();
    std::printf("  pincel macio 300px, 3000px de traço: %.1f ms (~%.2f ms por quadro de 60px)\n", total, total / 50.0);
}

static void testTaperAndFingerPressure() {
    std::puts("afinar entrada/saída e pressão simulada no dedo");
    // Entry taper: the start of the line is thin, the middle is full width.
    Document t(700, 100);
    BrushParams b = hardBlack(20); b.taperStart = 120; b.taperMin = 0.1f;
    line(t, b, {50, 50}, {550, 50}, 1.0f, 40);
    CHECK(t.samplePixel(300, 57).r < 0.1f);          // full width in the middle
    CHECK(t.samplePixel(58, 57).r > 0.9f);           // thin at the entry
    CHECK(t.samplePixel(58, 50).r < 0.3f);           // but the line does start there
    // Exit taper: a quick stroke ends in a thin tail past the lift point.
    Document e(800, 100);
    BrushParams be = hardBlack(20); be.taperEnd = 80;
    line(e, be, {50, 50}, {550, 50}, 1.0f, 40);       // ~1.5 px/ms
    CHECK(e.samplePixel(600, 50).r < 0.5f);           // tail continues
    CHECK(e.samplePixel(600, 57).r > 0.9f);           // and is thinner
    CHECK(e.samplePixel(700, 50).r > 0.9f);           // limited length
    // Prediction never draws the tail (ghost finishes without it): covered by testPrediction.
    // Finger (no pressure): slow strokes are fuller than fast ones.
    BrushParams f = hardBlack(20); f.pressureSize = 1.0f; f.fingerPressure = 0.8f;
    Document slow(700, 100), fast(700, 100);
    line(slow, f, {50, 50}, {550, 50}, -1.0f, 400);   // ~0.16 px/ms
    line(fast, f, {50, 50}, {550, 50}, -1.0f, 25);    // ~2.5 px/ms
    CHECK(slow.samplePixel(300, 58).r < 0.2f);
    CHECK(fast.samplePixel(300, 58).r > 0.8f);
    // Constant when the simulation is off.
    f.fingerPressure = 0;
    Document off(700, 100);
    line(off, f, {50, 50}, {550, 50}, -1.0f, 25);
    CHECK(off.samplePixel(300, 58).r < 0.2f);
}

static void testAnimation() {
    std::puts("animação: quadros, só o atual visível, fundo/primeiro plano, mover, salvar");
    Document doc(300, 200);
    BrushParams red = hardBlack(40); red.color = {1, 0, 0, 1};
    BrushParams green = hardBlack(40); green.color = {0, 1, 0, 1};
    BrushParams blue = hardBlack(40); blue.color = {0, 0, 1, 1};
    dot(doc, red, 100, 100);                       // frame 0
    const uint32_t f1 = doc.newFrame();            // frame 1, above frame 0
    CHECK(f1 != 0 && doc.activeLayerId() == f1);
    dot(doc, green, 100, 100);
    doc.newFrame();                                // frame 2
    dot(doc, blue, 200, 100);
    CHECK(doc.frameCount() == 3);
    // Off: everything composited.
    CHECK(doc.samplePixel(100, 100).g > 0.9f);
    Animation a; a.enabled = true;
    doc.setAnimation(a);
    CHECK(doc.currentFrame() == 2);
    CHECK(doc.samplePixel(100, 100).r > 0.9f && doc.samplePixel(100, 100).g > 0.9f);  // paper: frames 0/1 hidden
    CHECK(doc.samplePixel(200, 100).b > 0.9f && doc.samplePixel(200, 100).r < 0.1f);
    CHECK(doc.selectFrame(0));
    CHECK(doc.currentFrame() == 0);
    CHECK(doc.samplePixel(100, 100).r > 0.9f && doc.samplePixel(100, 100).g < 0.1f);
    CHECK(doc.samplePixel(200, 100).b > 0.9f && doc.samplePixel(200, 100).r > 0.9f);  // paper there
    a.playFrame = 1; doc.setAnimation(a);
    CHECK(doc.samplePixel(100, 100).g > 0.9f && doc.samplePixel(100, 100).r < 0.1f);
    a.playFrame = -1; a.lastIsForeground = true; doc.setAnimation(a);
    CHECK(doc.samplePixel(200, 100).b > 0.9f);     // frame 2 on top while frame 0 is current
    // Onion look: neighbours shown faded and tinted, far ones hidden.
    a.lastIsForeground = false; a.onionCount = 1; doc.setAnimation(a);
    FrameLook k1 = doc.frameLook(1, 3, 0, true), k2 = doc.frameLook(2, 3, 0, true);
    CHECK(k1.show && k1.opacity < 0.5f && k1.tint[3] > 0 && k1.tint[1] > k1.tint[0]);  // after = green
    CHECK(!k2.show);
    CHECK(!doc.frameLook(1, 3, 0, false).show);
    // Pinned frame: a faded reference on every later frame (any distance), not earlier,
    // and never in playback/export.
    {
        Animation pa; pa.enabled = true; pa.onionCount = 0; pa.onionOpacity = 0.4f; pa.pinned = {doc.frameItemId(0)};
        doc.setAnimation(pa);
        FrameLook lk = doc.frameLook(0, 3, 2, true);
        CHECK(lk.show && std::fabs(lk.opacity - 0.25f) < 0.001f && lk.tint[3] == 0.0f);  // evenly faded, own colours
        pa.onionCount = 2; pa.onionTint = true; doc.setAnimation(pa);
        lk = doc.frameLook(0, 3, 2, true);
        CHECK(std::fabs(lk.opacity - 0.25f) < 0.001f && lk.tint[3] == 0.0f);              // even when also an onion neighbour
        pa.onionCount = 0; doc.setAnimation(pa);
        CHECK(!doc.frameLook(0, 3, 2, false).show);            // not in export/eyedropper
        pa.pinned = {doc.frameItemId(2)};
        doc.setAnimation(pa);
        CHECK(!doc.frameLook(2, 3, 0, true).show);              // later frame doesn't show on earlier ones
        pa.pinned = {doc.frameItemId(0)}; pa.playFrame = 2;
        doc.setAnimation(pa);
        CHECK(!doc.frameLook(0, 3, 2, true).show);              // playing: hidden
        // Clear a frame: its drawing goes, one undo brings it back.
        pa.playFrame = -1; pa.pinned.clear();
        doc.setAnimation(pa);
        doc.selectFrame(1);
        CHECK(doc.samplePixel(100, 100).g > 0.9f && doc.samplePixel(100, 100).r < 0.1f);
        CHECK(doc.clearFrame(1));
        CHECK(doc.samplePixel(100, 100).r > 0.9f && doc.samplePixel(100, 100).b > 0.9f);  // paper
        CHECK(!doc.clearFrame(1));                               // already empty
        CHECK(doc.undo());
        CHECK(doc.samplePixel(100, 100).g > 0.9f && doc.samplePixel(100, 100).r < 0.1f);
        doc.setAnimation(a);
    }
    // Move frame 2 to the front: it becomes frame 0.
    const uint32_t blueId = doc.frameItemId(2);
    CHECK(doc.moveFrame(2, 0));
    CHECK(doc.frameItemId(0) == blueId);
    CHECK(doc.frameCount() == 3);
    CHECK(doc.undo());
    CHECK(doc.frameItemId(2) == blueId);
    CHECK(doc.moveFrame(0, 2));
    CHECK(doc.frameItemId(2) != blueId && doc.frameItemId(1) == blueId);
    // Groups count as one frame; selecting it picks its top plain layer.
    Document g(100, 100);
    const uint32_t l1 = g.activeLayerId();
    const uint32_t grp = g.newGroup(l1);
    CHECK(g.frameCount() == 1 && g.frameItemId(0) == grp);
    CHECK(g.selectFrame(0) && g.activeLayerId() == l1);
    // Settings are saved with the file.
    doc.setMeta("{\"anim\":{\"fps\":12}}");
    std::string err;
    const std::string path = "/tmp/drouin_anim_test.dpic";
    CHECK(saveDocument(doc.snapshot(), path, &err));
    auto back = loadDocument(path, &err);
    CHECK(back && back->meta() == doc.meta() && back->frameCount() == 3);
    // The soundtrack travels inside the file, byte for byte.
    std::vector<uint8_t> snd(300000);
    for (size_t i = 0; i < snd.size(); ++i) snd[i] = uint8_t((i * 31 + 7) & 255);
    doc.setAudio(snd);
    CHECK(saveDocument(doc.snapshot(), path, &err));
    auto withSound = loadDocument(path, &err);
    CHECK(withSound && withSound->audio() && *withSound->audio() == snd);
    doc.setAudio({});
    CHECK(saveDocument(doc.snapshot(), path, &err));
    auto noSound = loadDocument(path, &err);
    CHECK(noSound && !noSound->audio());
}

// Minimal GIF reader (same rules as common decoders) to check the writer.
static bool readGif(const std::vector<uint8_t>& d, int& w, int& h, std::vector<uint8_t>& pal,
                    std::vector<std::vector<uint8_t>>& frames, std::vector<int>& delays, bool& loops) {
    if (d.size() < 13 || std::memcmp(d.data(), "GIF89a", 6) != 0) return false;
    w = d[6] | (d[7] << 8); h = d[8] | (d[9] << 8);
    size_t p = 13;
    if (d[10] & 0x80) { const int n = 2 << (d[10] & 7); pal.assign(d.begin() + 13, d.begin() + 13 + n * 3); p += size_t(n) * 3; }
    std::vector<uint8_t> canvas(size_t(w) * h, 0);
    int delay = 0;
    loops = false;
    while (p < d.size()) {
        const uint8_t t = d[p++];
        if (t == 0x3B) return true;
        if (t == 0x21) {
            const uint8_t label = d[p++];
            if (label == 0xF9) delay = d[p + 2] | (d[p + 3] << 8);
            if (label == 0xFF && d[p] == 11 && !std::memcmp(&d[p + 1], "NETSCAPE2.0", 11)) loops = true;
            while (d[p]) p += d[p] + 1;
            ++p;
            continue;
        }
        if (t != 0x2C) return false;
        const int x0 = d[p] | (d[p + 1] << 8), y0 = d[p + 2] | (d[p + 3] << 8);
        const int rw = d[p + 4] | (d[p + 5] << 8), rh = d[p + 6] | (d[p + 7] << 8);
        p += 9;
        const int minBits = d[p++];
        std::vector<uint8_t> bytes;
        while (d[p]) { bytes.insert(bytes.end(), d.begin() + p + 1, d.begin() + p + 1 + d[p]); p += d[p] + 1; }
        ++p;
        // LZW decode (stb_image style)
        const int clear = 1 << minBits;
        std::vector<int> prefix(4096), suffix(4096), first(4096);
        int codeSize = minBits + 1, mask = (1 << codeSize) - 1, avail = clear + 2, old = -1;
        std::vector<uint8_t> out;
        uint32_t buf = 0; int nb = 0; size_t bp = 0;
        for (int c = 0; c < clear; ++c) { prefix[c] = -1; suffix[c] = c; first[c] = c; }
        std::vector<uint8_t> stack;
        while (true) {
            while (nb < codeSize) { if (bp >= bytes.size()) return false; buf |= uint32_t(bytes[bp++]) << nb; nb += 8; }
            const int code = int(buf & uint32_t(mask)); buf >>= codeSize; nb -= codeSize;
            if (code == clear) { codeSize = minBits + 1; mask = (1 << codeSize) - 1; avail = clear + 2; old = -1; continue; }
            if (code == clear + 1) break;
            if (code > avail) return false;
            if (old >= 0) {
                if (avail >= 4096) return false;
                prefix[avail] = old;
                first[avail] = first[old];
                suffix[avail] = code == avail ? first[old] : first[code];
                ++avail;
            } else if (code == avail) return false;
            stack.clear();
            for (int c = code; c >= 0; c = prefix[c]) stack.push_back(uint8_t(suffix[c]));
            out.insert(out.end(), stack.rbegin(), stack.rend());
            if ((avail & mask) == 0 && avail <= 0x0FFF) { ++codeSize; mask = (1 << codeSize) - 1; }
            old = code;
        }
        if (int(out.size()) < rw * rh) return false;
        for (int y = 0; y < rh; ++y)
            for (int x = 0; x < rw; ++x) canvas[size_t(y0 + y) * w + x0 + x] = out[size_t(y) * rw + x];
        frames.push_back(canvas);
        delays.push_back(delay);
    }
    return false;
}

static void testGif() {
    std::puts("GIF animado: paleta, LZW legível, só a área alterada, tempo e repetição");
    const int W = 173, H = 97;  // odd sizes on purpose
    std::vector<std::vector<uint8_t>> src(3, std::vector<uint8_t>(size_t(W) * H * 4, 255));
    for (int f = 0; f < 3; ++f)
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
                uint8_t* p = &src[f][(size_t(y) * W + x) * 4];
                // a gradient (many colours, long LZW runs mixed with noise) + a moving square
                p[0] = uint8_t(x * 255 / W); p[1] = uint8_t(y * 255 / H); p[2] = uint8_t((x * 7 + y * 13) & 255);
                if (x >= 20 + f * 30 && x < 50 + f * 30 && y >= 30 && y < 60) { p[0] = 250; p[1] = 20; p[2] = 30; }
            }
    GifWriter gw;
    for (auto& f : src) gw.addPaletteSample(f.data(), W, H);
    gw.buildPalette();
    CHECK(gw.palette().size() == 256 * 3);
    const std::string path = "/tmp/drouin_test.gif";
    CHECK(gw.begin(path, W, H, 0));
    for (auto& f : src) CHECK(gw.addFrame(f.data(), 8));
    CHECK(gw.end());
    FILE* fp = std::fopen(path.c_str(), "rb");
    std::vector<uint8_t> data;
    if (fp) { int c; while ((c = std::fgetc(fp)) != EOF) data.push_back(uint8_t(c)); std::fclose(fp); }
    int w = 0, h = 0; std::vector<uint8_t> pal; std::vector<std::vector<uint8_t>> frames; std::vector<int> delays; bool loops = false;
    CHECK(readGif(data, w, h, pal, frames, delays, loops));
    CHECK(w == W && h == H && frames.size() == 3 && loops);
    CHECK(delays.size() == 3 && delays[0] == 8);
    // Every decoded pixel equals the writer's own mapping of the source pixel.
    int bad = 0;
    for (size_t f = 0; f < frames.size() && f < 3; ++f)
        for (size_t i = 0; i < size_t(W) * H; ++i) {
            const uint8_t* p = &src[f][i * 4];
            if (frames[f][i] != gw.indexOf(p[0], p[1], p[2])) ++bad;
        }
    CHECK(bad == 0);
    // Colours stay close to the source (median cut).
    if (frames.size() == 3) {
        const size_t i = size_t(45) * W + 100;  // inside the moved square on frame 2
        const uint8_t* c = &pal[frames[2][i] * 3];
        CHECK(std::abs(c[0] - 250) < 20 && std::abs(c[1] - 20) < 20 && std::abs(c[2] - 30) < 20);
    }
    // Long file: many frames, large flat areas (table resets) still decode.
    GifWriter big;
    std::vector<uint8_t> noise(size_t(400) * 300 * 4);
    uint32_t r = 1;
    for (size_t i = 0; i < noise.size(); ++i) { r = r * 1103515245u + 12345u; noise[i] = uint8_t(r >> 16); }
    big.addPaletteSample(noise.data(), 400, 300);
    CHECK(big.begin("/tmp/drouin_noise.gif", 400, 300, -1));
    CHECK(big.addFrame(noise.data(), 4));
    CHECK(big.end());
    fp = std::fopen("/tmp/drouin_noise.gif", "rb");
    data.clear();
    if (fp) { int c; while ((c = std::fgetc(fp)) != EOF) data.push_back(uint8_t(c)); std::fclose(fp); }
    frames.clear(); delays.clear(); pal.clear();
    CHECK(readGif(data, w, h, pal, frames, delays, loops));
    CHECK(!loops && frames.size() == 1);
    // Dithered frames decode to the writer's dithered mapping.
    GifWriter dg;
    dg.addPaletteSample(src[0].data(), W, H);
    CHECK(dg.begin("/tmp/drouin_dither.gif", W, H, 0));
    CHECK(dg.addFrame(src[0].data(), 5, true));
    CHECK(dg.end());
    {
        FILE* fd = std::fopen("/tmp/drouin_dither.gif", "rb");
        std::vector<uint8_t> dd;
        if (fd) { int c; while ((c = std::fgetc(fd)) != EOF) dd.push_back(uint8_t(c)); std::fclose(fd); }
        int dw, dh; std::vector<uint8_t> dp; std::vector<std::vector<uint8_t>> df; std::vector<int> ddl; bool dl;
        CHECK(readGif(dd, dw, dh, dp, df, ddl, dl) && df.size() == 1);
        int dbad = 0, differs = 0;
        for (int y = 0; df.size() == 1 && y < H; ++y)
            for (int x = 0; x < W; ++x) {
                const uint8_t* q = &src[0][(size_t(y) * W + x) * 4];
                if (df[0][size_t(y) * W + x] != dg.indexOfDithered(x, y, q[0], q[1], q[2])) ++dbad;
                if (dg.indexOfDithered(x, y, q[0], q[1], q[2]) != dg.indexOf(q[0], q[1], q[2])) ++differs;
            }
        CHECK(dbad == 0);
        CHECK(differs > 0);  // dithering actually changes pixels on a gradient
    }
    bad = 0;
    for (size_t i = 0; frames.size() == 1 && i < size_t(400) * 300; ++i)
        if (frames[0][i] != big.indexOf(noise[i * 4], noise[i * 4 + 1], noise[i * 4 + 2])) ++bad;
    CHECK(bad == 0);
}

static void testShapeFit() {
    std::puts("correção de formas: círculo, elipse girada, linha, rabiscos recusados");
    uint32_t seed = 7;
    auto noise = [&](float amp) { seed = seed * 1103515245u + 12345u; return (float((seed >> 8) & 0xFFFF) / 65535.0f - 0.5f) * 2 * amp; };
    auto ellipse = [&](Vec2 c, float rx, float ry, float rot, float turns, float jitter, int n, float a0 = 0.4f) {
        std::vector<Vec2> v;
        for (int i = 0; i <= n; ++i) {
            const float t = a0 + turns * 6.2831853f * i / n;
            const float u = rx * std::cos(t) + noise(jitter), w = ry * std::sin(t) + noise(jitter);
            v.push_back({c.x + u * std::cos(rot) - w * std::sin(rot), c.y + u * std::sin(rot) + w * std::cos(rot)});
        }
        return v;
    };
    // A wobbly hand circle (radius 150, ±6 px, slight overshoot) -> perfect circle.
    ShapeFit c = fitShape(ellipse({400, 300}, 152, 146, 0, 1.04f, 6, 90), false);
    CHECK(c.kind == ShapeFit::Circle);
    NEAR(c.center.x, 400, 6); NEAR(c.center.y, 300, 6); NEAR(c.rx, 149, 6);
    CHECK(c.rx == c.ry);
    // Rotated ellipse 220 x 90 at 30° -> ellipse with those parameters.
    ShapeFit el = fitShape(ellipse({300, 300}, 220, 90, 0.5236f, 1.0f, 3, 120), true);
    CHECK(el.kind == ShapeFit::Ellipse);
    NEAR(std::max(el.rx, el.ry), 220, 8); NEAR(std::min(el.rx, el.ry), 90, 6);
    float rot = el.rx >= el.ry ? el.angle : el.angle + 1.5708f;
    while (rot > 1.5708f) rot -= 3.14159f;
    while (rot < -1.5708f) rot += 3.14159f;
    NEAR(rot, 0.5236f, 0.06);
    // Shape starts where the stroke started.
    {
        const float t = el.startAngle;
        const float u = el.rx * std::cos(t), w = el.ry * std::sin(t);
        const Vec2 p0(el.center.x + u * std::cos(el.angle) - w * std::sin(el.angle), el.center.y + u * std::sin(el.angle) + w * std::cos(el.angle));
        const auto src = ellipse({300, 300}, 220, 90, 0.5236f, 1.0f, 0, 120);
        CHECK((p0 - src.front()).length() < 12);
    }
    // Clockwise vs counter-clockwise.
    CHECK(fitShape(ellipse({300, 300}, 150, 150, 0, -1.0f, 2, 90), false).direction == -1);
    CHECK(c.direction == 1);
    // A slightly wavy straight stroke -> line between its ends.
    std::vector<Vec2> ln;
    for (int i = 0; i <= 60; ++i) ln.push_back({100.0f + i * 8, 200.0f + i * 3 + noise(3)});
    ShapeFit l = fitShape(ln, false);
    CHECK(l.kind == ShapeFit::Line);
    NEAR(l.a.x, 100, 3); NEAR(l.b.x, 580, 3);
    // Not shapes: an open half circle, an S curve, a zig-zag, a tiny dot.
    CHECK(fitShape(ellipse({300, 300}, 150, 150, 0, 0.5f, 1, 60), false).kind == ShapeFit::None);
    std::vector<Vec2> sc;
    for (int i = 0; i <= 80; ++i) { const float t = i / 80.0f; sc.push_back({100 + 400 * t, 300 + 120 * std::sin(t * 6.2831853f)}); }
    CHECK(fitShape(sc, false).kind == ShapeFit::None);
    std::vector<Vec2> zz;
    for (int i = 0; i <= 20; ++i) zz.push_back({100.0f + i * 20, (i % 2) ? 100.0f : 180.0f});
    CHECK(fitShape(zz, false).kind == ShapeFit::None);
    CHECK(fitShape({{10, 10}, {12, 11}, {11, 13}}, false).kind == ShapeFit::None);
    // A sloppy circle (±14%): fine when the pen is held, refused by automatic mode.
    const auto sloppy = ellipse({400, 400}, 150, 150, 0, 1.0f, 21, 70);
    CHECK(fitShape(sloppy, false).kind == ShapeFit::Circle);
    CHECK(fitShape(sloppy, true).kind == ShapeFit::None);
}

static void testStampTip() {
    std::puts("pincel carimbo: forma da imagem, giro, achatamento, redução suave");
    // Tip: left half painted, right half empty (a "D" shape).
    std::vector<uint8_t> g(64 * 64, 0);
    for (int y = 0; y < 64; ++y) for (int x = 0; x < 32; ++x) g[size_t(y) * 64 + x] = 255;
    auto tip = BrushTip::fromGray(g.data(), 64, 64);
    CHECK(tip && tip->size == 64 && tip->levels.size() == 7);
    NEAR(tip->sample(-0.5f, 0, 0), 1.0f, 0.01); NEAR(tip->sample(0.5f, 0, 0), 0.0f, 0.01);
    CHECK(tip->sample(1.2f, 0, 0) == 0.0f);
    CHECK(tip->levelFor(64) == 0 && tip->levelFor(16) == 2);
    // Non-square images are centred in a square; big ones are reduced.
    std::vector<uint8_t> wide(200 * 50, 255);
    auto wt = BrushTip::fromGray(wide.data(), 200, 50, 128);
    CHECK(wt && wt->size == 128);
    NEAR(wt->sample(0, 0, 0), 1.0f, 0.02); NEAR(wt->sample(0, 0.8f, 0), 0.0f, 0.02);
    // Painting with it: only the left side of the dab gets paint.
    Document doc(200, 200);
    BrushParams b = hardBlack(80); b.tip = tip;
    dot(doc, b, 100, 100);
    CHECK(doc.samplePixel(80, 100).r < 0.1f);
    CHECK(doc.samplePixel(120, 100).r > 0.9f);
    // Rotated 180°: the other side.
    Document rot(200, 200);
    b.angle = 180;
    dot(rot, b, 100, 100);
    CHECK(rot.samplePixel(80, 100).r > 0.9f && rot.samplePixel(120, 100).r < 0.1f);
    // Squashed (roundness 0.3): nothing far above the centre.
    Document flat(200, 200);
    b.angle = 0; b.roundness = 0.3f;
    dot(flat, b, 100, 100);
    CHECK(flat.samplePixel(80, 100).r < 0.1f && flat.samplePixel(80, 80).r > 0.9f);
    // A 512 px checker tip drawn at 8 px averages to grey instead of aliasing.
    std::vector<uint8_t> ck(512 * 512);
    for (int y = 0; y < 512; ++y) for (int x = 0; x < 512; ++x) ck[size_t(y) * 512 + x] = ((x / 4 + y / 4) & 1) ? 255 : 0;
    auto ct = BrushTip::fromGray(ck.data(), 512, 512);
    const int lv = ct->levelFor(8);
    CHECK(lv >= 5);
    NEAR(ct->sample(0.1f, 0.1f, lv), 0.5f, 0.1);
}

// --- tiny .abr builder for the reader test
struct BW {
    std::vector<uint8_t> d;
    void u8(int v) { d.push_back(uint8_t(v)); }
    void u16(int v) { u8(v >> 8); u8(v); }
    void u32(uint32_t v) { u16(int(v >> 16)); u16(int(v & 0xFFFF)); }
    void str(const char* s) { while (*s) u8(*s++); }
    void f64(double v) { uint64_t b; std::memcpy(&b, &v, 8); u32(uint32_t(b >> 32)); u32(uint32_t(b)); }
    void uni(const std::string& s) { u32(uint32_t(s.size() + 1)); for (char c : s) u16(uint8_t(c)); u16(0); }
    void key(const char* k) { const size_t n = std::strlen(k); if (n == 4) { u32(0); str(k); } else { u32(uint32_t(n)); str(k); } }
    void patch32(size_t at, uint32_t v) { d[at] = uint8_t(v >> 24); d[at + 1] = uint8_t(v >> 16); d[at + 2] = uint8_t(v >> 8); d[at + 3] = uint8_t(v); }
};

static void testAbr() {
    std::puts("pincéis do Photoshop (.abr): v6 com nomes/espaçamento, RLE, 16 bits, v2");
    // Two tips: 6x4 8-bit RLE (a ramp) and 3x3 16-bit raw.
    BW w;
    w.u16(6); w.u16(2);
    w.str("8BIM"); w.str("samp");
    const size_t sampSize = w.d.size(); w.u32(0);
    const size_t sampStart = w.d.size();
    auto sample = [&](const std::string& id, int width, int height, int depth, bool rle, const std::vector<uint8_t>& px) {
        const size_t at = w.d.size(); w.u32(0);
        const size_t start = w.d.size();
        w.u8(int(id.size())); w.str(id.c_str());
        while (w.d.size() < start + 301) w.u8(0);
        w.u32(0); w.u32(0); w.u32(uint32_t(height)); w.u32(uint32_t(width));
        w.u16(depth); w.u8(rle ? 1 : 0);
        if (!rle) w.d.insert(w.d.end(), px.begin(), px.end());
        else {
            // each row as one literal run
            std::vector<std::vector<uint8_t>> rows;
            const int rb = width * depth / 8;
            for (int y = 0; y < height; ++y) {
                std::vector<uint8_t> r; r.push_back(uint8_t(rb - 1));
                r.insert(r.end(), px.begin() + y * rb, px.begin() + (y + 1) * rb);
                rows.push_back(r);
            }
            // a repeated run on the last row to exercise both kinds
            rows.back() = {uint8_t(int8_t(-(rb - 1))), px[size_t((height - 1) * rb)]};
            for (auto& r : rows) w.u16(int(r.size()));
            for (auto& r : rows) w.d.insert(w.d.end(), r.begin(), r.end());
        }
        const uint32_t sz = uint32_t(w.d.size() - start);
        w.patch32(at, sz);
        while ((w.d.size() - start) % 4) w.u8(0);
    };
    std::vector<uint8_t> a(6 * 4);
    for (int i = 0; i < 24; ++i) a[size_t(i)] = uint8_t(i * 10);
    for (int x = 0; x < 6; ++x) a[size_t(18 + x)] = a[18];  // last row uniform (repeat run)
    std::vector<uint8_t> b16;
    for (int i = 0; i < 9; ++i) { b16.push_back(uint8_t(200 + i)); b16.push_back(0x7F); }
    sample("aaaaaaaa-0000-0000-0000-000000000001", 6, 4, 8, true, a);
    sample("bbbbbbbb-0000-0000-0000-000000000002", 3, 3, 16, false, b16);
    w.patch32(sampSize, uint32_t(w.d.size() - sampStart));
    // Descriptor: second tip first, named, with diameter/spacing/angle/roundness.
    w.str("8BIM"); w.str("desc");
    const size_t descSize = w.d.size(); w.u32(0);
    const size_t descStart = w.d.size();
    w.u32(16);
    w.uni(""); w.key("null"); w.u32(1);
    w.key("Brsh"); w.str("VlLs"); w.u32(2);
    auto preset = [&](const std::string& name, const char* id, double dmtr, double spcn, double angl, double rndn, bool fancy) {
        w.str("Objc"); w.uni(""); w.key("brushPreset"); w.u32(fancy ? 3 : 2);
        w.key("Nm  "); w.str("TEXT"); w.uni(name);
        if (fancy) { w.key("useTipDynamics"); w.str("bool"); w.u8(1); }
        w.key("Brsh"); w.str("Objc"); w.uni(""); w.key("sampledBrush"); w.u32(fancy ? 7 : 5);
        w.key("Dmtr"); w.str("UntF"); w.str("#Pxl"); w.f64(dmtr);
        w.key("Angl"); w.str("UntF"); w.str("#Ang"); w.f64(angl);
        w.key("Rndn"); w.str("UntF"); w.str("#Prc"); w.f64(rndn);
        w.key("Spcn"); w.str("UntF"); w.str("#Prc"); w.f64(spcn);
        w.key("sampledData"); w.str("TEXT"); w.uni(id);
        if (fancy) { w.key("Intr"); w.str("bool"); w.u8(1); w.key("flipX"); w.str("enum"); w.key("Ordn"); w.key("Trgt"); }
    };
    preset("Nuvem PS", "bbbbbbbb-0000-0000-0000-000000000002", 42, 35, 30, 80, true);
    preset("Rampa", "aaaaaaaa-0000-0000-0000-000000000001", 12, 10, 0, 100, false);
    w.patch32(descSize, uint32_t(w.d.size() - descStart));
    std::vector<AbrBrush> out;
    std::string err;
    CHECK(readAbr(w.d.data(), w.d.size(), out, &err));
    CHECK(out.size() == 2);
    if (out.size() == 2) {
        CHECK(out[0].name == "Nuvem PS" && out[0].width == 3 && out[0].height == 3);
        CHECK(out[0].gray.size() == 9 && out[0].gray[0] == 200 && out[0].gray[8] == 208);  // 16 -> 8 bit
        NEAR(out[0].diameter, 42, 0.01); NEAR(out[0].spacing, 0.35, 0.001); NEAR(out[0].angle, 30, 0.01); NEAR(out[0].roundness, 0.8, 0.001);
        CHECK(out[1].name == "Rampa" && out[1].width == 6 && out[1].height == 4);
        bool same = out[1].gray.size() == 24;
        for (size_t i = 0; same && i < 24; ++i) same = out[1].gray[i] == a[i];
        CHECK(same);  // RLE literal and repeat runs decoded
    }
    // Without a descriptor the tips still come through.
    std::vector<uint8_t> noDesc(w.d.begin(), w.d.begin() + long(descSize - 8));
    CHECK(readAbr(noDesc.data(), noDesc.size(), out, &err) && out.size() == 2 && out[0].name.empty());
    // Version 2 (Photoshop 7): one named sampled brush.
    BW v;
    v.u16(2); v.u16(1);
    v.u16(2);
    const size_t at = v.d.size(); v.u32(0);
    const size_t st = v.d.size();
    v.u32(0); v.u16(25);
    v.u32(4); v.u16('G'); v.u16('i'); v.u16('z'); v.u16(0);
    v.u8(1);
    for (int i = 0; i < 4; ++i) v.u16(0);
    v.u32(0); v.u32(0); v.u32(2); v.u32(2);
    v.u16(8); v.u8(0);
    v.u8(1); v.u8(2); v.u8(3); v.u8(4);
    v.patch32(at, uint32_t(v.d.size() - st));
    CHECK(readAbr(v.d.data(), v.d.size(), out, &err) && out.size() == 1);
    if (out.size() == 1) { CHECK(out[0].name == "Giz" && out[0].gray.size() == 4 && out[0].gray[3] == 4); NEAR(out[0].spacing, 0.25, 0.001); }
    // Garbage is refused, never crashes.
    std::vector<uint8_t> junk(5000);
    uint32_t r = 3;
    for (auto& c : junk) { r = r * 1664525u + 1013904223u; c = uint8_t(r >> 24); }
    junk[0] = 0; junk[1] = 6;
    readAbr(junk.data(), junk.size(), out, &err);
    for (size_t cut = 0; cut < w.d.size(); cut += 7) readAbr(w.d.data(), cut, out, &err);  // truncated files
    CHECK(!readAbr(junk.data() + 2, 10, out, &err));
}

static void testComicPanels() {
    std::puts("quadrinhos: bordas por dentro, camadas recortadas por quadro, reaplicar");
    Document doc(400, 300);
    std::vector<PanelRect> panels = {{20, 20, 170, 260}, {210, 20, 170, 120}, {210, 160, 170, 120}};
    const uint32_t b = doc.applyComicPanels(panels, 6, {0, 0, 0, 1}, true, {1, 1, 1, 1}, 0);
    CHECK(b != 0);
    // borders layer on top, 3 groups (base + drawing + group) below
    CHECK(doc.layers().back()->id() == b);
    CHECK(doc.layers().size() == 1 + 1 + 9);
    CHECK(doc.samplePixel(22, 100).r < 0.05f);         // inside the border band
    CHECK(doc.samplePixel(30, 100).r > 0.95f);         // panel interior: white
    CHECK(doc.samplePixel(200, 100).r > 0.95f);        // gutter: paper
    NEAR(doc.samplePixel(20, 100).a, 1.0f, 0.01);
    // Active layer = drawing layer of panel 1, clipped to its base.
    const Layer* active = doc.layerById(doc.activeLayerId());
    CHECK(active && active->name() == "Desenho" && active->clipped() && active->parent() != 0);
    // Paint across the gutter on panel 1's drawing layer: nothing shows outside panel 1.
    BrushParams red = hardBlack(60); red.color = {1, 0, 0, 1};
    line(doc, red, {100, 150}, {300, 150}, 1.0f, 30);
    CHECK(doc.samplePixel(100, 150).r > 0.9f && doc.samplePixel(100, 150).g < 0.1f);  // inside panel 1: red
    CHECK(doc.samplePixel(200, 150).g > 0.9f);                                         // gutter untouched
    CHECK(doc.samplePixel(300, 100).g > 0.9f);                                         // panel 2 untouched
    // Re-apply with other rectangles: same borders layer, old borders gone, one undo step.
    const size_t n = doc.layers().size();
    const uint32_t b2 = doc.applyComicPanels({{40, 40, 320, 220}}, 4, {0, 0, 1, 1}, false, {1, 1, 1, 1}, b);
    CHECK(b2 == b && doc.layers().size() == n);
    CHECK(doc.samplePixel(42, 150).b > 0.9f && doc.samplePixel(42, 150).r < 0.1f);
    CHECK(doc.samplePixel(22, 50).r > 0.9f || doc.samplePixel(22, 50).g > 0.9f);       // old border cleared
    CHECK(doc.undo());
    CHECK(doc.samplePixel(22, 100).r < 0.05f);                                         // old borders back
    // Anti-aliased edge: a border at a half-pixel edge gives partial coverage.
    Document aa(100, 100);
    aa.applyComicPanels({{10.5f, 10, 50, 50}}, 3, {0, 0, 0, 1}, false, {1, 1, 1, 1}, 0);
    const Color e = aa.samplePixel(10, 30);
    CHECK(e.r > 0.3f && e.r < 0.7f);
    CHECK(aa.applyComicPanels({}, 3, {0, 0, 0, 1}, false, {1, 1, 1, 1}, 0) == 0);
    // Updating with groups: the clip follows the panel's new shape, drawings stay, new panels get layers.
    Document up(400, 300);
    std::vector<uint32_t> groups;
    const uint32_t ub = up.applyComicPanels({{20, 20, 170, 260}, {210, 20, 170, 260}}, 4, {0, 0, 0, 1}, true, {1, 1, 1, 1}, 0, &groups);
    CHECK(ub != 0 && groups.size() == 2 && groups[0] != 0 && groups[1] != 0);
    BrushParams wide = hardBlack(80); wide.color = {1, 0, 0, 1};
    line(up, wide, {10, 150}, {260, 150}, 1.0f, 30);
    CHECK(up.samplePixel(230, 150).g > 0.9f);                       // clipped: not in panel 2 nor gutter
    const size_t before = up.layers().size();
    const uint32_t ub2 = up.applyComicPanels({{20, 20, 260, 260}, {300, 20, 80, 120}, {300, 160, 80, 120}}, 4, {0, 0, 0, 1}, true,
                                             {1, 1, 1, 1}, ub, &groups);
    CHECK(ub2 == ub && groups.size() == 3 && up.layers().size() == before + 3);
    CHECK(up.samplePixel(230, 150).r > 0.9f && up.samplePixel(230, 150).g < 0.1f);  // the kept drawing now shows there
    CHECK(up.samplePixel(100, 150).g < 0.1f);                                         // and still inside
    CHECK(up.samplePixel(290, 150).g > 0.9f);                                         // new gutter: clear
    CHECK(up.undo());
    CHECK(up.samplePixel(230, 150).g > 0.9f && up.layers().size() == before);         // one undo restores all
}

int main() {
    testPaintAndUndo();
    testOpacityCap();
    testSoftAndFlow();
    testEraser();
    testCancel();
    testPressureAndSpacing();
    testView();
    testSaveLoad();
    testViewExtras();
    testEllipseTiltVelocity();
    testDirtyRectsAndDither();
    testPrediction();
    testLayers();
    testBlendModes();
    testMaskClipAlphaLock();
    testMergeAndImport();
    testSelection();
    testTransform();
    testBrushTextures();
    testFileV2();
    testAdvancedBlend();
    testGroups();
    testDistort();
    testLiquify();
    testWetPaint();
    testBrushPreview();
    testSymmetryAndJitter();
    testFill();
    testExport();
    testTaperAndFingerPressure();
    testAnimation();
    testGif();
    testShapeFit();
    testStampTip();
    testAbr();
    testComicPanels();
    benchmark();
    std::printf("\n%d verificações, %d falhas\n", g_passed + g_failed, g_failed);
    return g_failed ? 1 : 0;
}
