// Animation mode: frames are the top-level items of the layer stack.
#include "document_internal.h"

#include <algorithm>
#include <cmath>

namespace drouin {

void Document::setAnimation(const Animation& a) {
    anim_ = a;
    anim_.onionCount = std::clamp(anim_.onionCount, 0, 12);
    anim_.onionOpacity = std::clamp(anim_.onionOpacity, 0.0f, 1.0f);
    anim_.pinnedOpacity = std::clamp(anim_.pinnedOpacity, 0.05f, 1.0f);
    ++animGen_;
}

std::vector<int> Document::frameIndices() const {
    std::vector<int> out;
    for (int i = 0; i < int(layers_.size()); ++i)
        if (layers_[i]->parent() == 0) out.push_back(i);
    return out;
}

int Document::frameCount() const {
    int n = 0;
    for (auto& l : layers_) n += l->parent() == 0 ? 1 : 0;
    return n;
}

int Document::frameOfLayer(uint32_t id) const {
    const Layer* l = layerById(id);
    while (l && l->parent() != 0) l = layerById(l->parent());
    if (!l) return -1;
    int f = 0;
    for (auto& x : layers_) {
        if (x.get() == l) return f;
        if (x->parent() == 0) ++f;
    }
    return -1;
}

int Document::currentFrame() const {
    const int n = frameCount();
    if (n == 0) return -1;
    if (anim_.playFrame >= 0) return std::min(anim_.playFrame, n - 1);
    return std::max(0, frameOfLayer(activeLayerId()));
}

uint32_t Document::frameItemId(int f) const {
    const auto idx = frameIndices();
    return f >= 0 && f < int(idx.size()) ? layers_[idx[f]]->id() : 0;
}

FrameLook Document::frameLook(int f, int count, int current, bool onion) const {
    FrameLook k;
    if (!anim_.enabled) return k;
    if (f == current) return k;
    if (anim_.firstIsBackground && f == 0) return k;
    if (anim_.lastIsForeground && f == count - 1 && count > 1) return k;
    k.show = false;
    if (!onion || anim_.playFrame >= 0) return k;
    const int d = std::abs(f - current);
    const bool pinned = f < current && !anim_.pinned.empty() &&
                        std::find(anim_.pinned.begin(), anim_.pinned.end(), frameItemId(f)) != anim_.pinned.end();
    if (pinned) {
        // A pinned frame is a reference: the whole frame evenly faded, in its own colours
        // (no onion tint), at any distance.
        k.show = true;
        k.opacity = anim_.pinnedOpacity;
        return k;
    } else {
        if (anim_.onionCount <= 0 || d > anim_.onionCount) return k;
        k.show = true;
        // Nearest frame at full onion opacity, fading to ~25% of it at the farthest.
        const float t = anim_.onionCount > 1 ? float(d - 1) / float(anim_.onionCount - 1) : 0.0f;
        k.opacity = anim_.onionOpacity * (1.0f - 0.75f * t);
    }
    if (anim_.onionTint) {
        const bool before = f < current;
        k.tint[0] = before ? 0.93f : 0.15f;
        k.tint[1] = before ? 0.20f : 0.75f;
        k.tint[2] = before ? 0.22f : 0.35f;
        k.tint[3] = 0.8f;
    }
    return k;
}

// The CPU compositor (eyedropper, thumbnails, flat exports) shows the current frame
// (plus background/foreground) without onion skins.
bool Document::animHidesRoot(int idx) const {
    if (!anim_.enabled) return false;
    const uint64_t key = (uint64_t(layoutGen_) << 40) ^ (uint64_t(structureVersion_) << 20) ^
                         (uint64_t(activeIndex_) << 8) ^ uint64_t(animGen_) ^ (uint64_t(layers_.size()) << 52);
    if (key != animShowKey_ || animShow_.size() != layers_.size()) {
        animShowKey_ = key;
        animShow_.assign(layers_.size(), 1);
        const auto frames = frameIndices();
        const int cur = currentFrame();
        for (int f = 0; f < int(frames.size()); ++f)
            animShow_[frames[f]] = frameLook(f, int(frames.size()), cur, false).show ? 1 : 0;
    }
    return idx >= 0 && idx < int(animShow_.size()) && !animShow_[idx];
}

uint32_t Document::newFrame() {
    if (layers_.size() >= kMaxLayers || stroke_ || xform_ || liquify_) return 0;
    const int f = currentFrame();
    const auto frames = frameIndices();
    const int at = (f >= 0 && f < int(frames.size())) ? frames[f] + 1 : int(layers_.size());
    auto before = captureState();
    const uint32_t newId = nextLayerId_++;
    auto layer = std::make_unique<Layer>(newId, "Quadro " + std::to_string(frames.size() + 1));
    layers_.insert(layers_.begin() + at, std::move(layer));
    activeIndex_ = size_t(at);
    if (anim_.playFrame >= 0) anim_.playFrame = -1;
    ++structureVersion_;
    pushState(before, "Novo quadro");
    return newId;
}

bool Document::moveFrame(int from, int to) {
    const auto frames = frameIndices();
    const int n = int(frames.size());
    if (from < 0 || to < 0 || from >= n || to >= n || from == to || stroke_ || xform_ || liquify_) return false;
    auto before = captureState();
    const uint32_t activeId = activeLayerId();
    // Cut the frame's block out, then insert it before/after the target frame's block.
    const int s = subtreeStart(frames[from]), e = frames[from];
    std::vector<std::unique_ptr<Layer>> block;
    for (int i = s; i <= e; ++i) block.push_back(std::move(layers_[i]));
    layers_.erase(layers_.begin() + s, layers_.begin() + e + 1);
    const auto rest = frameIndices();  // frames without the moved one
    // In the remaining frames, inserting before rest[to] makes the moved frame number `to`.
    const int insertAt0 = to >= int(rest.size()) ? int(layers_.size()) : subtreeStart(rest[to]);
    int insertAt = insertAt0;
    for (auto& l : block) layers_.insert(layers_.begin() + insertAt++, std::move(l));
    const int a = layerIndex(activeId);
    activeIndex_ = size_t(std::max(0, a));
    ++structureVersion_;
    pushState(before, "Mover quadro");
    return true;
}

bool Document::selectFrame(int f) {
    const auto frames = frameIndices();
    if (f < 0 || f >= int(frames.size())) return false;
    int i = frames[f];
    if (layers_[i]->isGroup()) {
        const int s = subtreeStart(i);
        int pick = -1;
        for (int j = i - 1; j >= s; --j)
            if (!layers_[j]->isGroup()) { pick = j; break; }
        if (pick < 0) { activeIndex_ = size_t(i); ++animGen_; return true; }
        i = pick;
    }
    activeIndex_ = size_t(i);
    ++animGen_;
    return true;
}

bool Document::clearFrame(int f) {
    const auto frames = frameIndices();
    if (f < 0 || f >= int(frames.size()) || stroke_ || xform_ || liquify_) return false;
    const int top = frames[f], start = subtreeStart(top);
    bool any = false;
    for (int i = start; i <= top; ++i)
        if (!layers_[i]->isGroup() && layers_[i]->tileCount() > 0) any = true;
    if (!any) return false;
    auto before = captureState();
    for (int i = start; i <= top; ++i) {
        Layer& l = *layers_[i];
        if (l.isGroup() || l.tileCount() == 0) continue;
        markLayerDirty(l);
        l.clearPixels();
    }
    pushState(before, "Limpar quadro");
    return true;
}

}  // namespace drouin
