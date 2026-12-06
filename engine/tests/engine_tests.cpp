// Engine unit tests and a small benchmark. Run on the host:
//   cmake -S engine -B build-engine -DDROUIN_BUILD_TESTS=ON && cmake --build build-engine && ./build-engine/engine_tests
#include "drouin/document.h"
#include "drouin/fileio.h"
#include "drouin/view.h"

#include <chrono>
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
    v.fit(1080, 2000, 4000, 4000);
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
    benchmark();
    std::printf("\n%d verificações, %d falhas\n", g_passed + g_failed, g_failed);
    return g_failed ? 1 : 0;
}
