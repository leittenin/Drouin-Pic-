// Random-operation stress test: thousands of mixed operations (layers, groups, strokes,
// undo/redo, selection, transform, liquify, frames, comic panels, save/load) with the
// layer tree checked after each one. Run under ASan/UBSan locally; CI runs a short pass.
// Usage: engine_fuzz [rounds] [ops per round] [first seed]
#include "drouin/document.h"
#include "drouin/fileio.h"
#include "drouin/shapefit.h"
#include "drouin/gif.h"
#include "drouin/abr.h"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <set>

using namespace drouin;

static int failures = 0;
#define EXPECT(c, msg) do { if (!(c)) { std::printf("  FALHA [%s] seed=%u op=%d last=%s\n", msg, seed, op, last); ++failures; return false; } } while (0)

static unsigned seed; static int op; static const char* last = "";

static bool validate(Document& d) {
    const auto& L = d.layers();
    EXPECT(!L.empty(), "vazio");
    EXPECT(d.layerIndex(d.activeLayerId()) >= 0, "ativa inválida");
    std::set<uint32_t> ids;
    for (size_t i = 0; i < L.size(); ++i) {
        EXPECT(ids.insert(L[i]->id()).second, "id repetido");
        const uint32_t p = L[i]->parent();
        if (p) {
            const int pi = d.layerIndex(p);
            EXPECT(pi > int(i), "pai abaixo do filho");
            EXPECT(L[pi]->isGroup(), "pai não é grupo");
            // child must lie inside the parent's block
            EXPECT(d.subtreeStart(pi) <= int(i), "filho fora do bloco do grupo");
        }
        // walk up: no cycles
        uint32_t q = p; int guard = 0;
        while (q && guard++ < 400) { const Layer* x = d.layerById(q); EXPECT(x, "pai sumiu"); q = x->parent(); }
        EXPECT(guard < 400, "ciclo de grupos");
    }
    // every group's block must contain only its descendants
    for (size_t i = 0; i < L.size(); ++i) if (L[i]->isGroup()) {
        for (int j = d.subtreeStart(int(i)); j < int(i); ++j)
            EXPECT(d.isDescendantOf(*L[j], L[i]->id()), "intruso no bloco do grupo");
    }
    const int fc = d.frameCount();
    EXPECT(fc >= 1 && int(d.frameIndices().size()) == fc, "quadros");
    return true;
}

int main(int argc, char** argv) {
    const int seeds = argc > 1 ? std::atoi(argv[1]) : 20, ops = argc > 2 ? std::atoi(argv[2]) : 2500;
    setvbuf(stdout, nullptr, _IONBF, 0);
    const unsigned first = argc > 3 ? unsigned(std::atoi(argv[3])) : 1u;
    for (seed = first; seed < first + unsigned(seeds); ++seed) {
        std::printf("semente %u\n", seed);
        std::mt19937 rng(seed);
        auto R = [&](int n) { return int(rng() % unsigned(n)); };
        auto F = [&](float a, float b) { return a + (b - a) * float(rng() % 10000) / 10000.0f; };
        auto doc = std::make_unique<Document>(120 + R(200), 100 + R(200));
        auto pickId = [&]() { const auto& L = doc->layers(); return L[size_t(R(int(L.size())))]->id(); };
        for (op = 0; op < ops; ++op) {
            const int k = R(40);
            const uint32_t id = pickId();
            switch (k) {
                case 0: last = "newLayer"; doc->newLayer(); break;
                case 1: last = "delete"; doc->deleteLayer(id); break;
                case 2: last = "dup"; doc->duplicateLayer(id); break;
                case 3: last = "up"; doc->moveLayerUp(id); break;
                case 4: last = "down"; doc->moveLayerDown(id); break;
                case 5: last = "group"; doc->newGroup(id); break;
                case 6: last = "ungroup"; doc->ungroup(id); break;
                case 7: last = "flattenGroup"; doc->flattenGroup(id); break;
                case 8: last = "mergeDown"; doc->mergeDown(id); break;
                case 9: last = "clear"; doc->clearLayer(id); break;
                case 10: last = "clip"; doc->setLayerClipped(id, R(2)); break;
                case 11: last = "mask"; doc->addMask(id); break;
                case 12: last = "applyMask"; doc->applyMask(id); break;
                case 13: last = "deleteMask"; doc->deleteMask(id); break;
                case 14: last = "active"; doc->setActiveLayer(id); break;
                case 15: case 16: case 17: case 18: {
                    last = "stroke";
                    BrushParams b; b.size = F(2, 80); b.hardness = F(0, 1); b.color = {F(0, 1), F(0, 1), F(0, 1), 1};
                    b.taperStart = R(2) ? F(0, 100) : 0; b.taperEnd = R(2) ? F(0, 100) : 0; b.wetMix = R(4) == 0 ? F(0, 1) : 0;
                    b.smudge = R(8) == 0; b.bristles = R(4) == 0 ? F(0, 1) : 0; b.scatter = R(4) == 0 ? F(0, 3) : 0;
                    if (R(5) == 0) { std::vector<uint8_t> g(32 * 20); for (auto& v : g) v = uint8_t(rng()); b.tip = BrushTip::fromGray(g.data(), 32, 20); }
                    doc->setPaintTarget(R(4) == 0 ? Channel::Mask : Channel::Color);
                    doc->beginStroke(b);
                    const int n = 2 + R(30);
                    float x = F(-50, 600), y = F(-50, 600);
                    for (int i = 0; i < n; ++i) { x += F(-40, 40); y += F(-40, 40); doc->strokeInput({x, y, R(3) == 0 ? -1.0f : F(0, 1), 0, 0, i * 8.0}); }
                    if (R(6) == 0) doc->cancelStroke(); else doc->endStroke();
                    break;
                }
                case 19: case 20: last = "undo"; doc->undo(); break;
                case 21: last = "redo"; doc->redo(); break;
                case 22: last = "fill"; { FillParams p; p.x = F(0, 600); p.y = F(0, 600); p.color = {1, 0, 0, 1}; p.tolerance = F(0, 1); p.allLayers = R(2); p.gapClose = R(8); doc->fill(p); } break;
                case 23: last = "select"; doc->selectRect(F(-20, 400), F(-20, 400), F(-20, 600), F(-20, 600), SelectMode(R(3))); break;
                case 24: last = "clearSel"; doc->clearSelection(); break;
                case 25: last = "transform";
                    if (doc->beginTransform()) {
                        Affine a; a.a = F(0.2f, 2); a.d = F(0.2f, 2); a.b = F(-0.5f, 0.5f); a.tx = F(-50, 50); a.ty = F(-50, 50);
                        doc->setTransform(a);
                        if (R(2)) doc->commitTransform(); else doc->cancelTransform();
                    }
                    break;
                case 26: last = "liquify";
                    if (doc->beginLiquify()) {
                        for (int i = 0; i < 5; ++i) doc->liquifyDab(LiquifyMode(R(5)), F(0, 500), F(0, 500), F(-20, 20), F(-20, 20), F(5, 80), F(0, 1));
                        if (R(2)) doc->commitLiquify(); else doc->cancelLiquify();
                    }
                    break;
                case 27: last = "newFrame"; doc->newFrame(); break;
                case 28: last = "moveFrame"; doc->moveFrame(R(doc->frameCount() + 1), R(doc->frameCount() + 1)); break;
                case 29: last = "selectFrame"; doc->selectFrame(R(doc->frameCount() + 1)); break;
                case 30: last = "anim"; { Animation a; a.enabled = R(2); a.playFrame = R(3) - 1; a.onionCount = R(5); a.firstIsBackground = R(2); a.lastIsForeground = R(2); doc->setAnimation(a); } break;
                case 31: last = "panels"; {
                    std::vector<PanelRect> ps; const int n = 1 + R(6);
                    for (int i = 0; i < n; ++i) ps.push_back({F(-50, 400), F(-50, 400), F(-10, 300), F(-10, 300)});
                    static std::vector<uint32_t> groups; if (R(4) == 0) groups.clear();
                    static uint32_t borders = 0;
                    borders = doc->applyComicPanels(ps, F(0, 30), {0, 0, 0, 1}, R(2), {1, 1, 1, 1}, R(3) ? borders : pickId(), &groups);
                    break;
                }
                case 32: last = "sample"; for (int i = 0; i < 20; ++i) doc->samplePixel(R(700) - 50, R(700) - 50); break;
                case 33: last = "thumb"; { int w, h; doc->thumbnail(R(2) ? 0 : id, 64, &w, &h); } break;
                case 34: last = "symmetry"; { Symmetry s; s.mode = SymmetryMode(R(6)); s.count = 1 + R(30); s.cx = F(0, 300); s.cy = F(0, 300); doc->setSymmetry(s); } break;
                case 35: last = "flatten/export"; { auto px = doc->flattenRGBA(R(2)); int x, y, w, h; std::vector<uint8_t> out; doc->layerPixels(id, Channel::Color, &x, &y, &w, &h, &out); } break;
                case 36: last = "roundtrip"; if (R(8) == 0) {
                        std::string err; char path[64]; std::snprintf(path, sizeof path, "/tmp/fz_%u.dpic", seed);
                        if (!saveDocument(doc->snapshot(), path, &err)) { std::printf("  save falhou: %s\n", err.c_str()); ++failures; break; }
                        auto back = loadDocument(path, &err);
                        if (!back) { std::printf("  load falhou seed=%u op=%d: %s\n", seed, op, err.c_str()); ++failures; break; }
                        if (back->layers().size() != doc->layers().size()) { std::printf("  camadas diferentes após salvar seed=%u op=%d\n", seed, op); ++failures; }
                        doc = std::move(back);
                    }
                    break;
                case 37: last = "visible/opacity/blend"; doc->setLayerVisible(id, R(2)); doc->setLayerOpacity(id, F(-1, 2)); doc->setLayerBlend(id, BlendMode(R(20))); break;
                case 38: last = "alphaLock"; doc->setLayerAlphaLock(id, R(2)); break;
                case 39: last = "invertSel"; doc->invertSelection(); break;
            }
            if (op % 250 == 0) std::printf("  op %d (%s) camadas=%zu\n", op, last, doc->layers().size());
            doc->takeDirtyTiles();
            if (!validate(*doc)) break;
        }
    }
    std::printf("fuzz: %d falhas\n", failures);
    return failures ? 1 : 0;
}
