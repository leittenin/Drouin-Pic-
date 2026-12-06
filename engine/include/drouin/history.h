// Undo/redo.
//
// Two kinds of entries:
// - Tiles: for strokes. Holds the tile pointers of one layer channel that were
//   current *before* the stroke. Applying swaps them with the current pointers, so
//   the same entry serves as undo and redo. Memory = only the touched tiles.
// - State: for structural edits (layers added/removed/reordered, properties,
//   masks, selection, transform). Holds a full DocState; because tiles are shared
//   and immutable, that is a copy of pointers, not pixels.
#pragma once

#include "layer.h"

#include <deque>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace drouin {

struct DocState;  // defined in document.h

struct HistoryEntry {
    enum class Kind : uint8_t { Tiles, State } kind = Kind::Tiles;
    uint32_t layerId = 0;
    Channel channel = Channel::Color;
    std::vector<std::pair<TileKey, TilePtr>> tiles;
    std::shared_ptr<DocState> state;
    std::string label;
    // Consecutive entries with the same non-empty key collapse into the first one
    // (e.g. dragging an opacity slider makes one undo step, not hundreds).
    std::string coalesceKey;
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
    // Pops the entry to apply; the caller swaps tiles/state and hands it back.
    HistoryEntry popUndo();
    HistoryEntry popRedo();
    void pushRedo(HistoryEntry e) { redo_.push_back(std::move(e)); }
    void pushUndoKeepRedo(HistoryEntry e);
    void clear();
    const std::string& topLabel() const { static std::string empty; return undo_.empty() ? empty : undo_.back().label; }
    const std::string& redoLabel() const { static std::string empty; return redo_.empty() ? empty : redo_.back().label; }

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
