/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include <array>
#include <cstdint>
#include <optional>

namespace android::surfaceflinger {
struct FrameGenerationModeClock {
    bool observe(int32_t mode, int64_t physical, int64_t predicted, int64_t now, bool pending) {
        if (pending || physical <= 0 || predicted <= 0 || now <= 0 ||
            predicted < physical - physical / 25 || predicted > physical + physical / 25) {
            *this = {};
            return false;
        }
        if (mode != mMode || now < mLast) {
            mAligned = 0;
            mLast = 0;
        }
        mMode = mode;
        if (now != mLast && mAligned < 3) ++mAligned;
        mLast = now;
        return stable();
    }
    bool stable() const { return mAligned >= 3; }
    bool matches(int32_t mode) const { return stable() && mode == mMode; }
private:
    int32_t mMode = -1;
    int64_t mLast = 0;
    unsigned mAligned = 0;
};

// The ready-head selector runs before flush. A different apply token may have changed the
// source crop/transform without replacing its current buffer. Do not reuse a pre-flush match.
template <typename Queue, typename Requested, typename Source>
bool hasCompatibleFrameGenerationHead(Queue& queue, const Requested* requested, const Source& src) {
    if (!requested) return false;
    bool valid = false;
    queue.forEachPendingQueueHead([&](const auto& txn) {
        if (valid || txn.id != src.pair.transaction || txn.states.size() != 1 ||
            !txn.displays.empty() || !txn.transactionBarriers.empty()) return;
        const auto& head = txn.states.front();
        valid = head.layerId == src.sequence && head.state.bufferData == src.nextData &&
                head.externalTexture && head.externalTexture->getId() == src.pair.next.buffer &&
                requested->isSimpleBufferUpdate(head.state);
    });
    return valid;
}

struct FrameGenerationWindow {
    uint32_t uid;
    int32_t inputWindowId;
    std::array<int32_t, 4> bounds;
    bool operator==(const FrameGenerationWindow&) const = default;
};

struct FrameGenerationSession {
    // A visible Recents live tile is not a foreground app, even if its producer is
    // still posting buffers. The trusted input consumer can precede the focus switch.
    bool update(std::optional<FrameGenerationWindow> window, bool overview, bool wmTransition = false) {
        if (overview || wmTransition) window.reset();
        const bool changed = window != mWindow || overview != mOverview || wmTransition != mTransition;
        mWindow = window;
        mOverview = overview;
        mTransition = wmTransition;
        return changed;
    }
    bool allows(uint32_t uid) const { return mWindow && mWindow->uid == uid; }
    bool wantsRefresh(bool selected, bool eligibleContent) const {
        return mWindow.has_value() && selected && eligibleContent;
    }
    const auto& window() const { return mWindow; }
    bool overview() const { return mOverview; }
    bool transition() const { return mTransition; }
private:
    std::optional<FrameGenerationWindow> mWindow;
    bool mOverview = false;
    bool mTransition = false;
};
} // namespace android::surfaceflinger
