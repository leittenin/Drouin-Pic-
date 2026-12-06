#include "drouin/layer.h"

namespace drouin {

bool Tile::isEmpty() const {
    // Alpha is the 4th byte; premultiplied means alpha 0 implies colour 0.
    for (int i = 3; i < kTileBytes; i += 4)
        if (px[i] != 0) return false;
    return true;
}

bool Tile::isFull() const {
    for (int i = 3; i < kTileBytes; i += 4)
        if (px[i] != 255) return false;
    return true;
}

TilePtr Layer::tile(TileKey k, Channel ch) const {
    const TileMap& m = tiles(ch);
    auto it = m.find(k);
    return it == m.end() ? nullptr : it->second;
}

TilePtr Layer::exchange(TileKey k, TilePtr t, Channel ch) {
    TileMap& m = map(ch);
    auto it = m.find(k);
    TilePtr old;
    if (it != m.end()) {
        old = std::move(it->second);
        if (t) it->second = std::move(t);
        else m.erase(it);
    } else if (t) {
        m.emplace(k, std::move(t));
    }
    return old;
}

}  // namespace drouin
