/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>

#include "FrameGenerationDiagnostics.h"

namespace android::surfaceflinger {

// One cadence per layer. Observe original presentations, never synthesized frames.
class FrameGenerationCadence {
public:
    void observe(uint64_t frame, int64_t present, int64_t period) {
        const bool samePeriod = sameDisplayPeriod(period);
        if (frame == mFrame && mPresent > 0 && samePeriod) return;
        if (samePeriod && mPresent > 0 && present > mPresent && frame > mFrame &&
            frame - mFrame == 1 && present - mPresent <= kMaxGap) {
            sample(present - mPresent, period);
        } else {
            resetSamples();
        }
        mFrame = frame;
        mPresent = present;
        mPeriod = period;
    }

    float fraction(int64_t present, int64_t next, int64_t period, int maxFps,
                   FrameGenerationEvent* why = nullptr, int64_t actualOriginal = 0) const {
        const auto reject = [why](FrameGenerationEvent reason) {
            if (why) *why = reason;
            return 0.f;
        };
        if (!mLength) return reject(FrameGenerationEvent::CadenceUnstable);
        if (!sameDisplayPeriod(period)) return reject(FrameGenerationEvent::CadencePeriod);
        if (present <= mPresent) return reject(FrameGenerationEvent::OriginalSlot);
        if (next <= present) return reject(FrameGenerationEvent::NextSlot);
        if (next - mPresent > kMaxGap) return reject(FrameGenerationEvent::SourceGap);
        const int64_t nextDelta = next - mPresent;
        const auto slots = ticks(nextDelta, period);
        if (slots != ticks(mCycle[0], period) || std::abs(nextDelta - mCycle[0]) > period / 2) {
            return reject(FrameGenerationEvent::CadenceDrift);
        }
        const auto step = ticks(present - mPresent, period);
        if (slots < 2 || step < 1 || step >= slots) {
            return reject(FrameGenerationEvent::SlotRatio);
        }
        if (std::abs(present - mPresent - step * period) > period / 3) {
            return reject(FrameGenerationEvent::SlotPhase);
        }
        // Fill the confirmed A..B interval on the display grid. Space distinct outputs
        // (including both originals) by at least the ceiling's minimum tick count.
        for (int spacing = 1; spacing <= slots / 2; ++spacing) {
            if (!underCap(spacing, period, maxFps)) continue;
            // A previously held A can latch later than its nominal cadence anchor.
            if (actualOriginal > mPresent && (present <= actualOriginal ||
                ticks(present - actualOriginal, period) < spacing)) {
                return reject(FrameGenerationEvent::OriginalProtectedSlot);
            }
            if (step % spacing == 0 && slots - step >= spacing) {
                return static_cast<float>(step) / static_cast<float>(slots);
            }
            break;
        }
        return reject(FrameGenerationEvent::FpsCap);
    }

    // A timing estimate for a verified queue head, never evidence that a buffer exists.
    int64_t predictedNext() const { return mLength ? anchored(mCycle[0]) : 0; }
    int64_t lastOriginalSlot() const { return mPresent; }
    int64_t sourceInterval() const {
        if (!mLength) return mCount ? mHistory[0].delta : 0;
        int64_t sum = 0;
        for (size_t i = 0; i < mLength; ++i) sum += mCycle[i];
        return sum / static_cast<int64_t>(mLength);
    }
    int stableSamples() const { return mLength ? std::min(static_cast<int>(mCount) - 1, 4) : 0; }

    // A codec's requested time and the vblank at which the buffer is actually
    // latched can differ by several milliseconds. Use the source interval but
    // anchor it to the last original slot, never mix the two phases directly.
    int64_t projectSourceTimestamp(int64_t previous, int64_t next) const {
        if (mPresent <= 0 || previous <= 0 || next <= previous || next - previous > kMaxGap) {
            return 0;
        }
        const int64_t delta = next - previous;
        // Uniform source PTS (e.g. 90 Hz) do not themselves describe the
        // 2,1,1 vblank phase. Project only a corroborated PTS onto that grid.
        if (mLength > 1 && !mRecovery && std::abs(delta - sourceInterval()) <= mPeriod / 8) {
            return predictedNext();
        }
        return anchored(delta);
    }

    // SF supplies the verified original and observes its nominal slot on release.
    bool canDeferForMidpoint(int64_t present, int64_t period, int maxFps,
                            FrameGenerationEvent* why = nullptr) const {
        return deferredTicks(present, period, maxFps, false, why) == 1;
    }

    int deferredTicks(int64_t present, int64_t period, int maxFps, bool bufferedVideo,
                      FrameGenerationEvent* why = nullptr) const {
        const auto reject = [why](FrameGenerationEvent reason) {
            if (why) *why = reason;
            return 0;
        };
        if (!sameDisplayPeriod(period)) return reject(FrameGenerationEvent::CadencePeriod);
        if (!mLength) return reject(FrameGenerationEvent::CadenceUnstable);
        const int span = ticks(mCycle[0], period);
        if (mLength != 1 || (span != 2 && !(span == 4 && bufferedVideo && near120Hz(period)))) {
            return reject(FrameGenerationEvent::NotHalfRefresh);
        }
        // Retaining a model through jitter is useful for lookahead, but holding a
        // ready buffer requires three consecutive clean intervals at that rate.
        for (size_t i = 0; i < 3; ++i) {
            if (mHistory[i].slots != span) return reject(FrameGenerationEvent::CadenceUnstable);
        }
        if (present <= mPresent || std::abs(present - mPresent - mCycle[0]) > period / 3 ||
            std::abs(present - mPresent - span * period) > period / 3) {
            return reject(FrameGenerationEvent::PredictionPhase);
        }
        if (!underCap(span / 2, period, maxFps)) return reject(FrameGenerationEvent::FpsCap);
        return span / 2;
    }

    // A ready B is held only by deferredTicks(). Translate its fixed release slot
    // back to its nominal source slot when selecting phases. For 30 on 120 the
    // existing two-tick hold can show .5, .75, B; at a 60 ceiling it holds .5.
    float heldFraction(int64_t present, int64_t nominal, int64_t release, int64_t period,
                       int maxFps) const {
        if (nominal <= 0 || present < nominal || present >= release) return 0.f;
        return fraction(present - (release - nominal), nominal, period, maxFps);
    }

private:
    static constexpr int64_t kMaxGap = 85'000'000;
    static constexpr int kMaxCycle = 5; // e.g. 50 on 120: 2, 2, 3, 2, 3

    static int ticks(int64_t delta, int64_t period) {
        return static_cast<int>((delta + period / 2) / period);
    }

    static bool near120Hz(int64_t period) {
        return std::abs(period - 8'333'333) <= 8'333'333 / 50;
    }

    static bool underCap(int spacing, int64_t period, int maxFps) {
        if (!maxFps) return true;
        // Refit noise at nominal 60/120 Hz must not flip a matching ceiling on/off.
        const int64_t rate = static_cast<int64_t>(spacing) * maxFps;
        if (near120Hz(period)) return rate >= 120;
        if (std::abs(period - 16'666'667) <= 16'666'667 / 50) return rate >= 60;
        return rate * (period + 1) >= 1'000'000'000;
    }

    int64_t anchored(int64_t delta) const {
        return mPresent <= std::numeric_limits<int64_t>::max() - delta ? mPresent + delta : 0;
    }

    void resetSamples() {
        mCount = mLength = 0;
        mRecovery = 0;
    }

    void sample(int64_t delta, int64_t period) {
        const int slots = ticks(delta, period);
        if (slots < 1 || slots > 6) {
            resetSamples();
            return;
        }
        if (mLength && std::abs(delta - mCycle[0]) > period + period / 3) resetSamples();
        const bool onGrid = std::abs(delta - slots * period) <= period / 3;
        std::move_backward(mHistory.begin(), mHistory.end() - 1, mHistory.end());
        mHistory[0] = {static_cast<int32_t>(delta), onGrid ? slots : 0};
        mCount = std::min(mCount + 1, mHistory.size());

        // Keep the learned phase through one short miss, without fitting that
        // miss into the estimate. Repeated misses must establish a new rhythm.
        if (mLength) {
            const bool match = onGrid && slots == ticks(mCycle[0], period);
            if (match || !mRecovery) {
                if (match) {
                    mRecovery = std::max(0, mRecovery - 1);
                    if (mLength == 1 && mHistory[1].slots == slots && mHistory[2].slots == slots) {
                        mCycle[0] = medianOfThree();
                    } else {
                        mCycle[0] = (mCycle[0] + delta) / 2;
                    }
                } else {
                    mRecovery = static_cast<int>(mHistory.size());
                }
                std::rotate(mCycle.begin(), mCycle.begin() + 1, mCycle.begin() + mLength);
                return;
            }
            mLength = 0;
            mRecovery = 0;
        }

        if (onGrid && mCount >= 3 && mHistory[1].slots == slots && mHistory[2].slots == slots) {
            mCycle[0] = medianOfThree();
            mLength = 1;
            return;
        }

        // Accept two complete copies of a short rhythm made of adjacent slot
        // counts. Prefer the longest evidence if a short suffix also repeats.
        for (size_t n = mCount / 2; n >= 2; --n) {
            int lo = slots, hi = slots;
            bool repeats = true;
            for (size_t i = 0; i < n; ++i) {
                const int a = mHistory[i].slots;
                if (!a || a != mHistory[i + n].slots) {
                    repeats = false;
                    break;
                }
                lo = std::min(lo, a);
                hi = std::max(hi, a);
            }
            if (!repeats || hi != lo + 1) continue;
            mLength = n;
            for (size_t i = 0; i < n; ++i) {
                mCycle[n - i - 1] = (mHistory[i].delta + mHistory[i + n].delta) / 2;
            }
            return;
        }
    }

    int64_t medianOfThree() const {
        const auto [lo, hi] = std::minmax(mHistory[1].delta, mHistory[2].delta);
        return std::clamp(mHistory[0].delta, lo, hi);
    }

    // The display's live VSync estimate is refitted using present fences. Small
    // slope changes are normal at a fixed refresh rate and must not erase cadence.
    bool sameDisplayPeriod(int64_t period) const {
        return period > 0 && period <= kMaxGap && mPeriod > 0 &&
                std::abs(period - mPeriod) <= mPeriod / 50;
    }

    uint64_t mFrame = 0;
    int64_t mPresent = 0;
    int64_t mPeriod = 0;
    struct Sample {
        int32_t delta;
        int slots;
    };
    std::array<Sample, 2 * kMaxCycle> mHistory{}; // Newest first.
    std::array<int64_t, kMaxCycle> mCycle{};     // Next expected interval first.
    size_t mCount = 0, mLength = 0;
    int mRecovery = 0;
};

} // namespace android::surfaceflinger
