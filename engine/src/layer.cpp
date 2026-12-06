#include "drouin/layer.h"

#include <cstring>

namespace drouin {

bool Tile::isEmpty() const {
    // Alpha is the 4th byte; premultiplied means alpha 0 implies colour 0.
    for (int i = 3; i < kTileBytes; i += 4)
        if (px[i] != 0) return false;
    return true;
}

TilePtr Layer::tile(TileKey k) const {
    auto it = tiles_.find(k);
    return it == tiles_.end() ? nullptr : it->second;
}

TilePtr Layer::exchange(TileKey k, TilePtr t) {
    auto it = tiles_.find(k);
    TilePtr old;
    if (it != tiles_.end()) {
        old = std::move(it->second);
        if (t) it->second = std::move(t);
        else tiles_.erase(it);
    } else if (t) {
        tiles_.emplace(k, std::move(t));
    }
    return old;
}

}  // namespace drouin
