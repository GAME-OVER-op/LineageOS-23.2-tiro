/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace android::surfaceflinger {

// Counters describe evaluations (the same queue head can be visited again).
// A bounded table on the compositor thread keeps this out of logcat and avoids
// allocating per-frame events, keeping buffer references, or storing content.
#define FRAMEGEN_EVENTS(X) \
    X(PolicyOff) X(UnsupportedPeriod) X(NotPrimary) X(DisplayOff) X(Mirrored) \
    X(OutputChanged) X(DisplayMissed) X(UsableOutput) \
    X(Hidden) X(Clone) X(WrongStack) X(NoTexture) X(Translucent) X(AutoRefresh) \
    X(Secure) X(Sideband) X(Protected) X(FrontBuffer) X(Hdr) X(NotSelected) \
    X(SmallBuffer) X(MissingGpuUsage) X(Eligible) X(NoLegacyLayer) X(StaleOriginal) \
    X(ReadyHead) X(PendingHead) X(ComplexTransaction) X(NoIncomingBuffer) \
    X(NoHistory) X(Cooldown) X(NoLayerState) X(VideoOnly) X(ComplexBufferUpdate) \
    X(IncomingProtected) X(IncomingFrontBuffer) X(IncomingNoGpuUsage) X(SameBuffer) \
    X(SizeChanged) X(FormatChanged) X(ProducerChanged) X(FrameGap) X(BufferBarrier) \
    X(IncomingFence) X(OriginalFence) X(UsablePair) X(AlreadyQueued) X(AlreadyDeferred) \
    X(FutureDesiredPresent) X(UidVsyncThrottle) X(FrameTokenEarly) X(DesiredWindow) \
    X(VideoTimestampPhase) X(CadenceUnstable) X(CadencePeriod) X(OriginalSlot) \
    X(NextSlot) X(SourceGap) X(CadenceDrift) X(SlotRatio) X(SlotPhase) X(FpsCap) \
    X(NotHalfRefresh) X(PredictionPhase) X(Deferred) X(LookaheadSelected) X(LowerPriority) \
    X(CandidateInvalidated) X(MissingCompositionLayer) X(GpuSubmitted) X(VideoGpuSubmitted) \
    X(RenderFallback) X(NoPresentFence) X(Presented) X(PresentTimeout) \
    X(ContentPreferred) X(ContentStandby) X(PhaseAlreadyUsed) X(PhaseRedraw) X(OriginalProtectedSlot) \
    X(YuvGpuSubmitted) X(NotForeground) X(SessionChanged) X(Overview)

enum class FrameGenerationEvent : uint8_t {
#define EVENT_ENUM(name) name,
    FRAMEGEN_EVENTS(EVENT_ENUM)
#undef EVENT_ENUM
    Count,
};

inline constexpr std::array kFrameGenerationEventNames = {
#define EVENT_NAME(name) std::string_view{#name},
        FRAMEGEN_EVENTS(EVENT_NAME)
#undef EVENT_NAME
};
#undef FRAMEGEN_EVENTS
static_assert(kFrameGenerationEventNames.size() == static_cast<size_t>(FrameGenerationEvent::Count));

struct FrameGenerationDiagnosticCounters {
    std::array<uint64_t, static_cast<size_t>(FrameGenerationEvent::Count)> counts{};

    void note(FrameGenerationEvent event) { ++counts[static_cast<size_t>(event)]; }
};

class FrameGenerationDiagnostics {
public:
    static constexpr size_t kMaxLayers = 32;
    static constexpr size_t kMaxName = 160;

    struct Layer {
        uint32_t id = 0;
        uint32_t uid = 0;
        std::string name;
        int64_t lastSeen = 0;
        int64_t lastQueueSeen = 0;
        int mode = 0;
        uint32_t width = 0, height = 0;
        int32_t format = 0, dataspace = 0;
        uint64_t usage = 0;
        uint64_t frame = 0, nextFrame = 0;
        uint32_t producer = 0, nextProducer = 0;
        uint32_t transactionLayers = 0;
        int64_t originalPts = 0, nextPts = 0, queuedAt = 0;
        int64_t originalSlot = 0, cadence = 0, predictedSlot = 0;
        int64_t evaluatedSlot = 0, projectedSlot = 0;
        int stable = 0;
        bool video = false, autoTimestamp = false;
        float alpha = 0, fraction = 0;
        FrameGenerationDiagnosticCounters events;
    };

    Layer* find(uint32_t id) {
        for (auto& layer : mLayers) {
            if (layer.lastSeen && layer.id == id) return &layer;
        }
        return nullptr;
    }

    Layer& observe(uint32_t id, uint32_t uid, std::string_view name, int64_t now) {
        Layer* layer = find(id);
        if (!layer) {
            layer = &*std::min_element(mLayers.begin(), mLayers.end(), [](const auto& a, const auto& b) {
                return a.lastSeen < b.lastSeen;
            });
            *layer = {};
            layer->id = id;
            layer->uid = uid;
            layer->name = name.substr(0, kMaxName);
        }
        layer->lastSeen = now;
        return *layer;
    }

    void note(uint32_t id, FrameGenerationEvent event) {
        if (auto* layer = find(id)) layer->events.note(event);
    }

    const auto& layers() const { return mLayers; }
    FrameGenerationDiagnosticCounters display;

private:
    std::array<Layer, kMaxLayers> mLayers{};
};

} // namespace android::surfaceflinger
