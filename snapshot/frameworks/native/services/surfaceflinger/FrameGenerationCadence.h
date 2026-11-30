/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

#include "FrameGenerationDiagnostics.h"

namespace android::surfaceflinger {

// One cadence per layer. Observe original presentations, never synthesized frames.
class FrameGenerationCadence {
public:
    void observe(uint64_t frame, int64_t present, int64_t period) {
        const bool samePeriod = sameDisplayPeriod(period);
        if (frame == mFrame && mPresent > 0 && samePeriod) return;
        const int64_t delta = present - mPresent;
        const bool valid = mPresent > 0 && frame > mFrame && samePeriod &&
                delta >= period - period / 12 && delta <= 85'000'000;
        if (valid && mDelta > 0 && std::abs(delta - mDelta) <= period / 3) {
            mStable = std::min(mStable + 1, 4);
        } else {
            mStable = 0;
        }
        mDelta = valid ? delta : 0;
        mFrame = frame;
        mPresent = present;
        mPeriod = period;
    }

    float fraction(int64_t present, int64_t next, int64_t period, int maxFps,
                   FrameGenerationEvent* why = nullptr) const {
        const auto reject = [why](FrameGenerationEvent reason) {
            if (why) *why = reason;
            return 0.f;
        };
        if (mStable < 2) return reject(FrameGenerationEvent::CadenceUnstable);
        if (!sameDisplayPeriod(period)) return reject(FrameGenerationEvent::CadencePeriod);
        if (present <= mPresent) return reject(FrameGenerationEvent::OriginalSlot);
        if (next <= present) return reject(FrameGenerationEvent::NextSlot);
        if (next - mPresent > 85'000'000) return reject(FrameGenerationEvent::SourceGap);
        const int64_t nextDelta = next - mPresent;
        if (std::abs(nextDelta - mDelta) > period / 2) {
            return reject(FrameGenerationEvent::CadenceDrift);
        }
        const auto slots = (nextDelta + period / 2) / period;
        const auto step = (present - mPresent + period / 2) / period;
        if (slots < 2 || slots > 6 || step < 1 || step >= slots) {
            return reject(FrameGenerationEvent::SlotRatio);
        }
        if (std::abs(present - mPresent - step * period) > period / 3) {
            return reject(FrameGenerationEvent::SlotPhase);
        }
        // Use only even divisions of the source interval: e.g. at 120 Hz the
        // 60 cap permits 30 -> 60, but not an uneven 24 -> 48 cadence.
        const int64_t capPeriod = maxFps > 0 ? period * maxFps : 1'000'000'000;
        const int64_t minStep = (980'000'000 + capPeriod - 1) / capPeriod;
        for (int64_t stride = minStep; stride < slots; ++stride) {
            if (slots % stride == 0) {
                return step % stride == 0 ? static_cast<float>(step) / static_cast<float>(slots)
                                          : reject(FrameGenerationEvent::FpsCap);
            }
        }
        return reject(FrameGenerationEvent::FpsCap);
    }

    int64_t predictedNext() const { return mStable >= 2 ? mPresent + mDelta : 0; }
    int64_t lastOriginalSlot() const { return mPresent; }
    int64_t sourceInterval() const { return mDelta; }
    int stableSamples() const { return mStable; }

    // A codec's requested time and the vblank at which the buffer is actually
    // latched can differ by several milliseconds. Use the source interval but
    // anchor it to the last original slot, never mix the two phases directly.
    int64_t projectSourceTimestamp(int64_t previous, int64_t next) const {
        if (mPresent <= 0 || previous <= 0 || next <= previous ||
            next - previous > 85'000'000) {
            return 0;
        }
        return mPresent + (next - previous);
    }

    // For a just-ready original (not a lookahead buffer), insert only at half
    // refresh and defer that original by one vsync. Keep observing its nominal
    // slot so the insertion itself doesn't reset the measured source cadence.
    bool canDeferForMidpoint(int64_t present, int64_t period, int maxFps,
                            FrameGenerationEvent* why = nullptr) const {
        const auto reject = [why](FrameGenerationEvent reason) {
            if (why) *why = reason;
            return false;
        };
        if (!sameDisplayPeriod(period)) return reject(FrameGenerationEvent::CadencePeriod);
        if (mStable < 2) return reject(FrameGenerationEvent::CadenceUnstable);
        if (std::abs(mDelta - 2 * period) > period / 3) {
            return reject(FrameGenerationEvent::NotHalfRefresh);
        }
        if (std::abs(present - predictedNext()) > period / 3) {
            return reject(FrameGenerationEvent::PredictionPhase);
        }
        if (maxFps != 0 && maxFps * period < 980'000'000) return reject(FrameGenerationEvent::FpsCap);
        return true;
    }

private:
    // The display's live VSync estimate is refitted using present fences. Small
    // slope changes are normal at a fixed refresh rate and must not erase cadence.
    bool sameDisplayPeriod(int64_t period) const {
        return period > 0 && mPeriod > 0 && std::abs(period - mPeriod) <= mPeriod / 50;
    }

    uint64_t mFrame = 0;
    int64_t mPresent = 0;
    int64_t mPeriod = 0;
    int64_t mDelta = 0;
    int mStable = 0;
};

} // namespace android::surfaceflinger
