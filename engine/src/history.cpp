#include "drouin/history.h"

namespace drouin {

size_t HistoryEntry::bytes() const {
    size_t n = 0;
    for (auto& kv : tiles)
        if (kv.second) n += kTileBytes;
    return n;
}

void History::push(HistoryEntry e) {
    redo_.clear();
    undo_.push_back(std::move(e));
    trim();
}

void History::pushUndoKeepRedo(HistoryEntry e) {
    undo_.push_back(std::move(e));
    trim();
}

HistoryEntry History::popUndo() {
    HistoryEntry e = std::move(undo_.back());
    undo_.pop_back();
    return e;
}

HistoryEntry History::popRedo() {
    HistoryEntry e = std::move(redo_.back());
    redo_.pop_back();
    return e;
}

void History::clear() {
    undo_.clear();
    redo_.clear();
}

size_t History::retainedBytes() const {
    size_t n = 0;
    for (auto& e : undo_) n += e.bytes();
    for (auto& e : redo_) n += e.bytes();
    return n;
}

void History::trim() {
    while (undo_.size() > maxSteps_) undo_.pop_front();
    while (undo_.size() > 1 && retainedBytes() > maxBytes_) undo_.pop_front();
}

}  // namespace drouin
