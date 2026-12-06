// Undo/redo built on tile pointer swaps.
//
// An entry holds, for one layer, the tile pointers that were current *before* the
// operation. Applying an entry swaps them with the layer's current pointers, so the
// same entry serves as both undo and redo. Memory cost is only the touched tiles.
#pragma once

#include "layer.h"

#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace drouin {

struct HistoryEntry {
    uint32_t layerId = 0;
    std::vector<std::pair<TileKey, TilePtr>> tiles;
    std::string label;
    size_t bytes() const;
};

class History {
public:
    // Defaults: 100 steps or 256 MB of retained tiles, whichever comes first.
    explicit History(size_t maxSteps = 100, size_t maxBytes = 256u * 1024u * 1024u)
        : maxSteps_(maxSteps), maxBytes_(maxBytes) {}

    void push(HistoryEntry e);
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    // Pops the entry to apply; the caller swaps tiles and hands it back.
    HistoryEntry popUndo();
    HistoryEntry popRedo();
    void pushRedo(HistoryEntry e) { redo_.push_back(std::move(e)); }
    void pushUndoKeepRedo(HistoryEntry e);
    void clear();

    size_t undoCount() const { return undo_.size(); }
    size_t redoCount() const { return redo_.size(); }
    size_t retainedBytes() const;

private:
    void trim();
    size_t maxSteps_, maxBytes_;
    std::deque<HistoryEntry> undo_;
    std::vector<HistoryEntry> redo_;
};

}  // namespace drouin
