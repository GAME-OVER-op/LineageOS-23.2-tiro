/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include <cstdint>
#include <cstdlib>
#include <utility>
#include "FrameGenerationDiagnostics.h"

namespace android::surfaceflinger {
// Called on a transaction that already passed the platform's readiness check.
inline FrameGenerationEvent readyPairTime(bool automatic, bool codec, int64_t desired,
                                          int64_t projected, int64_t slot, int64_t period) {
    // A codec may consistently timestamp one or two refreshes before SF. Do not
    // accept an arbitrary old/future time just because two PTS have a plausible delta.
    if (period <= 0 || slot <= 0) return FrameGenerationEvent::DesiredWindow;
    const int64_t earlyWindow = codec ? std::min<int64_t>(4 * period, 50'000'000) : period;
    if (!automatic && (desired <= 0 || desired < slot - earlyWindow || desired > slot + period))
        return FrameGenerationEvent::DesiredWindow;
    if (std::abs(projected - slot) > period / 2) return FrameGenerationEvent::VideoTimestampPhase;
    return FrameGenerationEvent::UsablePair;
}

struct FrameGenerationBufferId {
    uint32_t producer = 0;
    uint64_t frame = 0;
    uint64_t buffer = 0;
    bool operator==(const FrameGenerationBufferId& rhs) const {
        return producer == rhs.producer && frame == rhs.frame && buffer == rhs.buffer;
    }
};

struct FrameGenerationPairId {
    FrameGenerationBufferId original, next;
    uint64_t transaction = 0;
    bool operator==(const FrameGenerationPairId& rhs) const {
        return original == rhs.original && next == rhs.next && transaction == rhs.transaction;
    }
    bool operator!=(const FrameGenerationPairId& rhs) const { return !(*this == rhs); }
};

// Publish B's acquire/release dependency after composition. A successful sample consumed
// the ordered input in RenderEngine. A fallback need not have imported it, so its own
// completion cannot replace earlier work; a missing completion cannot retire it either.
template <typename FenceRef, typename Merge>
bool publishFrameGenerationRead(FenceRef& queued, const FenceRef& completion, bool sampled,
                                Merge merge) {
    if (!completion || !completion->isValid()) return false;
    if (!sampled && queued && queued->isValid()) {
        merge(completion, queued);
    } else {
        queued = completion;
    }
    return true;
}

// No borrowed textures or transactions. Reacquire and validate the actual queue head each tick.
template <typename FenceRef>
struct FrameGenerationPhase {
    FrameGenerationPairId pair{};
    int64_t at = 0;
    int64_t until = 0;
    float fraction = 0.f;
    FenceRef readFence{};

    bool betweenSlots(int64_t now, int64_t period) const {
        return at > 0 && period > 0 && at < now && now < until &&
                now - at > period / 3 && until - now > period / 3;
    }

    bool retains(const FrameGenerationPairId& deferred, int64_t now, int64_t period) const {
        return readFence && pair == deferred && betweenSlots(now, period);
    }

    FenceRef orderedReadFor(const FrameGenerationPairId& id, const FenceRef& queued) const {
        return pair == id && queued == readFence ? readFence : FenceRef{};
    }

    // After decide() authorizes continued use of this exact pair: an off-grid,
    // capped or already-used slot may redraw the last phase, never rewind it.
    std::pair<float, bool> nextPhase(float requested) const {
        if (requested > fraction && requested < 1.f) return {requested, false};
        return {fraction, true};
    }

    // Finish an active phase even if a moving UI temporarily outscores it in area.
    std::pair<bool, int64_t> selectionRank(const FrameGenerationPairId& deferred, int64_t now,
                                           int64_t period, int64_t contentScore) const {
        return {contentScore > 0 && retains(deferred, now, period), contentScore};
    }

    void recordSubmission(const FrameGenerationPairId& id, int64_t now, int64_t deadline,
                          float phase, const FenceRef& fence, bool repeat) {
        if (fraction > 0.f && pair == id) {
            // Advancing/redrawing A..B cannot move B's original deadline.
            at = now;
            if (!repeat) fraction = phase;
            readFence = fence;
        } else {
            *this = {id, now, deadline, phase, fence};
        }
    }

    FrameGenerationEvent decide(const FrameGenerationPairId& id, const FenceRef& queuedFence,
                                bool originalReady, bool incomingReady, int64_t now, int64_t period,
                                FrameGenerationEvent head, bool deferred, bool missed) const {
        using Event = FrameGenerationEvent;
        if (!originalReady) return Event::OriginalFence;
        if (fraction > 0.f && pair.next.frame == id.next.frame &&
            pair.next.producer == id.next.producer) {
            if (pair != id || !betweenSlots(now, period) || (!deferred && head == Event::ReadyHead)) {
                return Event::PhaseAlreadyUsed;
            }
            // Both producer fences had already passed before this phase was submitted.
            // Only SF's own last read of this same pair may now be ordered on the GPU.
            if (!orderedReadFor(id, queuedFence)) return Event::IncomingFence;
            // A ReadyHead revisit only reserves the existing hold during queue flush.
            // Composition chooses the phase after the actual original is revalidated.
            return head == Event::ReadyHead || missed ? Event::PhaseRedraw : Event::UsablePair;
        }
        if (!incomingReady || (readFence && readFence == queuedFence)) return Event::IncomingFence;
        if (missed) return Event::DisplayMissed;
        return deferred ? Event::AlreadyDeferred : Event::UsablePair;
    }
};
} // namespace android::surfaceflinger
