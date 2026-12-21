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
                   FrameGenerationEvent* why = nullptr, int64_t actualOriginal = 0,
                   bool relaxedPhase = false) const {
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
        if (std::abs(present - mPresent - step * period) > period / (relaxedPhase ? 2 : 3)) {
            return reject(FrameGenerationEvent::SlotPhase);
        }
        // Fill the confirmed A..B interval on the display grid. Space distinct outputs
        // (including both originals) by at least the ceiling's minimum tick count.
        // Use a bounded insertion budget for very slow sources: the target is a smooth
        // multiple of the source (10->30, 12->~48) instead of forcing every panel slot
        // up to 120, which would need too many phases from one original and looks worse.
        const int insertionLimit = insertionBudget(slots, period);
        // For slow sources the budget is a cap on distinct outputs, not on the
        // spacing: only show a phase at every ceil(slots/insertionLimit) ticks.
        const bool budgeted = insertionLimit < slots && insertionLimit > 0;
        const int budgetStep = budgeted ? (slots + insertionLimit - 1) / insertionLimit : 1;
        for (int spacing = 1; spacing <= slots / 2; ++spacing) {
            if (!underCap(spacing, period, maxFps)) continue;
            // A previously held A can latch later than its nominal cadence anchor.
            if (actualOriginal > mPresent && (present <= actualOriginal ||
                ticks(present - actualOriginal, period) < spacing)) {
                return reject(FrameGenerationEvent::OriginalProtectedSlot);
            }
            if (step % spacing == 0 && slots - step >= spacing &&
                (!budgeted || step % budgetStep == 0)) {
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
                      FrameGenerationEvent* why = nullptr, int maxSpan = 0,
                      bool continuingHold = false) const {
        const auto reject = [why](FrameGenerationEvent reason) {
            if (why) *why = reason;
            return 0;
        };
        if (!sameDisplayPeriod(period)) return reject(FrameGenerationEvent::CadencePeriod);
        if (!mLength) return reject(FrameGenerationEvent::CadenceUnstable);
        const int span = ticks(mCycle[0], period);
        const bool halfRefresh = span == 2 || (span == 4 && bufferedVideo && near120Hz(period));
        // A selected app may opt into holding any uniform rhythm, as long as the held original
        // is still released within the same source gap limit used everywhere else.
        const bool uniform = span >= 2 && span <= maxSpan &&
                static_cast<int64_t>(span + span / 2) * period <= kMaxGap;
        if (mLength != 1 || !(halfRefresh || uniform)) {
            // Slow 120 Hz sources (e.g. 10 fps = 12 ticks) may hold the midpoint
            // when the caller grants a matching budget; keep the regular path strict.
            const bool slowBudget = near120Hz(period) && span >= 2 &&
                    span <= insertionBudget(span, period) * 2 &&
                    static_cast<int64_t>(span + span / 2) * period <= kMaxGap;
            // An ongoing hold run stays consistent even when one sampled interval drifts:
            // flipping between hold and straight presentation every other frame is exactly
            // the display-rhythm judder this avoids.
            if (!slowBudget && !(continuingHold && mLength > 0)) {
                return reject(FrameGenerationEvent::NotHalfRefresh);
            }
        }
        // Retaining a model through jitter is useful for lookahead, but starting a hold
        // requires three consecutive clean intervals at that rate.
        if (!continuingHold) {
            for (size_t i = 0; i < 3; ++i) {
                if (mHistory[i].slots != span) return reject(FrameGenerationEvent::CadenceUnstable);
            }
        }
        // Codec latches routinely land between a third and half a period off the expected
        // slot. A buffered video tolerates that; the timing error of a relaxed phase is
        // smaller than the alternative, which is dropping the phase entirely.
        const int64_t phaseTolerance = bufferedVideo ? period / 2 : period / 3;
        if (present <= mPresent || std::abs(present - mPresent - mCycle[0]) > phaseTolerance ||
            std::abs(present - mPresent - span * period) > phaseTolerance) {
            return reject(FrameGenerationEvent::PredictionPhase);
        }
        if (!underCap(span / 2, period, maxFps)) return reject(FrameGenerationEvent::FpsCap);
        return span / 2;
    }

    // A ready B is held only by deferredTicks(). Translate its fixed release slot
    // back to its nominal source slot when selecting phases. For 30 on 120 the
    // existing two-tick hold can show .5, .75, B; at a 60 ceiling it holds .5.
    float heldFraction(int64_t present, int64_t nominal, int64_t release, int64_t period,
                       int maxFps, bool relaxedPhase = false) const {
        if (nominal <= 0 || present < nominal || present >= release) return 0.f;
        return fraction(present - (release - nominal), nominal, period, maxFps, nullptr, 0,
                        relaxedPhase);
    }

private:
    static constexpr int64_t kMaxGap = 130'000'000; // Allow ~10 fps sources (12 ticks at 120 Hz).
    static constexpr int kMaxCycle = 12; // Slow sources need a longer learned rhythm.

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

    // Maximum distinct outputs generated from one original on a 120 Hz panel.
    // A slower source gets fewer, evenly spaced phases: 10 fps -> 30, 12 fps -> ~48,
    // 30 fps -> 120. Keep 60 Hz panels unchanged; there a 2-tick source is at the cap.
    static int insertionBudget(int slots, int64_t period) {
        if (!near120Hz(period)) return slots;
        if (slots >= 12) return 3; // 10 fps and slower: target ~30 fps.
        if (slots >= 10) return 4; // 12 fps: ~48.
        if (slots >= 6) return 4;  // 13-20 fps: ~40-80 with even spacing.
        return slots;              // 24 fps and faster: keep existing behavior.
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
        if (slots < 1 || slots > 12) {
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
