/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>

namespace android::surfaceflinger {

// One tracker per eligible layer/producer. Times are nominal original presentation slots in ns;
// area is in visible screen pixels. Ranking is a preference, never permission to use a buffer.
struct FrameGenerationContent {
    void observe(uint64_t frame, int64_t present, int64_t period, bool tagged, bool yuv,
                 int64_t visibleArea) {
        if (present <= 0 || period <= 0 || period > kMaxInterval) {
            *this = {};
            return;
        }
        mArea = std::max<int64_t>(0, visibleArea);
        if (mPresent > 0 && frame == mFrame) {
            // Geometry and metadata may arrive independently of the buffer. Never move its slot
            // or erase its tag just because another commit saw the same buffer.
            mTagged |= tagged;
            mYuv |= yuv;
            if (!samePeriod(period) || (mInterval > 0 && !recent(present))) {
                mMoving = false;
                mInterval = 0;
                mPeriod = 0; // The next distinct buffer starts a new run.
            }
            return;
        }

        const int64_t delta = present - mPresent;
        // Missing buffer numbers can make a panel-rate stream appear slower. Rank either a
        // repeated mixed 1T/2T rhythm or consecutive slower intervals (scrolling or pulldown).
        const bool valid = frame > mFrame && frame - mFrame == 1 && samePeriod(period) &&
                delta >= period - period / 3 && delta <= 6 * period + period / 2 &&
                delta <= kMaxInterval;
        const bool slowPair = valid && delta >= period + period / 2 &&
                mInterval >= mPeriod + mPeriod / 2 &&
                std::abs(delta - mInterval) <= period + period / 6;
        mMoving = recordShortInterval(valid ? delta : 0, period) || slowPair;
        mInterval = valid ? delta : 0;
        mPresent = present;
        mPeriod = period;
        mFrame = frame;
        mTagged = tagged;
        mYuv = yuv;
    }

    int64_t priority(int64_t now, int64_t period) const {
        if (!mMoving || !samePeriod(period) || !recent(now)) return 0;
        // At comparable sizes prefer the codec, then inferred video. A video using a third of
        // the display beats a full-screen UI, but a tiny PiP cannot reserve its entire UID.
        constexpr int64_t kCodecWeight = 6, kYuvWeight = 4;
        const auto weight = mTagged ? kCodecWeight : (mYuv ? kYuvWeight : 1);
        return std::min(mArea, std::numeric_limits<int64_t>::max() / kCodecWeight) * weight;
    }

    // As of the last observation. Between observations, gate with priority(now, period) > 0.
    // This includes inferred YUV; Video-only must still check the incoming buffer's actual tag.
    bool bufferedVideo() const { return mMoving && mArea > 0 && (mTagged || mYuv); }

private:
    static constexpr int64_t kMaxInterval = 85'000'000; // Same source gap limit as cadence.

    bool samePeriod(int64_t period) const {
        return mPeriod > 0 && period > 0 && std::abs(period - mPeriod) <= mPeriod / 50;
    }

    bool recent(int64_t now) const {
        // At 30/120 a buffered video original nominally due at +4T may be released at +6T.
        // A duplicate during the hold must not abandon the run or move its nominal anchor.
        constexpr int64_t k120Hz = 8'333'333;
        const bool quarterRateVideo = (mTagged || mYuv) &&
                std::abs(mPeriod - k120Hz) <= k120Hz / 50 &&
                std::abs(mInterval - 4 * mPeriod) <= mPeriod / 3;
        const auto horizon = quarterRateVideo ? 6 * mPeriod : mInterval + mPeriod;
        return now >= mPresent && now - mPresent <= horizon + mPeriod / 6; // Allow small refits.
    }

    bool recordShortInterval(int64_t delta, int64_t period) {
        const bool twoSlots = std::abs(delta - 2 * period) <= period / 3;
        if (!twoSlots && std::abs(delta - period) > period / 3) {
            mShortCount = 0;
            return false;
        }
        // Like cadence, require two complete copies, with both slot lengths present. Thus a
        // single missed vblank in a native-rate run cannot reserve the UID. Only originals shift.
        constexpr int kMaxCycle = 5;
        mTwoSlotBits = (mTwoSlotBits << 1) | static_cast<uint32_t>(twoSlots);
        mShortCount = std::min(mShortCount + 1, 2 * kMaxCycle);
        for (int n = 2; 2 * n <= mShortCount; ++n) {
            const auto mask = (1u << n) - 1u;
            const auto cycle = mTwoSlotBits & mask;
            if (cycle && cycle != mask && cycle == ((mTwoSlotBits >> n) & mask)) return true;
        }
        return false;
    }

    uint64_t mFrame = 0;
    int64_t mPresent = 0;
    int64_t mPeriod = 0;
    int64_t mInterval = 0;
    int64_t mArea = 0;
    uint32_t mTwoSlotBits = 0;
    int mShortCount = 0;
    bool mTagged = false;
    bool mYuv = false;
    bool mMoving = false;
};

// Reduce positive scores for one UID in any traversal order. A zero priority means no winner.
struct FrameGenerationContentChoice {
    bool consider(uint32_t id, int64_t score) {
        if (score <= 0 || score < priority || (score == priority && id >= sequence)) return false;
        sequence = id;
        priority = score;
        return true;
    }

    uint32_t sequence = 0;
    int64_t priority = 0;
};

} // namespace android::surfaceflinger
