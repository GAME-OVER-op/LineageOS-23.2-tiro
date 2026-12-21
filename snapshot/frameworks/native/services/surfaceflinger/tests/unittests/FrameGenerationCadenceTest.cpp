/* SPDX-License-Identifier: Apache-2.0 */

#include <gtest/gtest.h>

#include "FrameGenerationCadence.h"
#include "PowerAdvisor/FrameGenerationGpuPolicy.h"

namespace android::surfaceflinger {
namespace {

constexpr int64_t k60Hz = 16'666'667;
constexpr int64_t k120Hz = 8'333'333;

FrameGenerationCadence stableCadence(int64_t period, int64_t slots, int64_t lastReal) {
    FrameGenerationCadence cadence;
    for (int64_t i = 0; i < 5; ++i) {
        cadence.observe(static_cast<uint64_t>(i + 1), lastReal - (4 - i) * period * slots, period);
    }
    return cadence;
}

TEST(FrameGenerationCadenceTest, InsertsMidpointFor60To120) {
    constexpr int64_t last = 1'000'000'000;
    auto cadence = stableCadence(k120Hz, 2, last);
    EXPECT_FLOAT_EQ(.5f, cadence.fraction(last + k120Hz, last + 2 * k120Hz, k120Hz, 0));
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, last + 2 * k120Hz, k120Hz, 60));
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + 2 * k120Hz, last + 2 * k120Hz, k120Hz, 0));
}

TEST(FrameGenerationCadenceTest, VerifiedThirtyAndFilmFillEveryPanelSlotUnlessCapped) {
    constexpr int64_t last = 1'000'000'000;
    const auto thirty = stableCadence(k60Hz, 2, last);
    EXPECT_FLOAT_EQ(.5f, thirty.fraction(last + k60Hz, last + 2 * k60Hz, k60Hz, 60));
    const auto thirty120 = stableCadence(k120Hz, 4, last);
    for (int step = 1; step < 4; ++step) {
        const auto present = last + step * k120Hz, next = last + 4 * k120Hz;
        for (int cap : {0, 120}) {
            EXPECT_FLOAT_EQ(static_cast<float>(step) / 4.f, thirty120.fraction(present, next, k120Hz, cap));
        }
        EXPECT_FLOAT_EQ(step == 2 ? .5f : 0.f, thirty120.fraction(present, next, k120Hz, 60));
    }
    const auto twentyFour = stableCadence(k120Hz, 5, last);
    for (int step = 1; step < 5; ++step) {
        const auto present = last + step * k120Hz;
        const auto next = last + 5 * k120Hz;
        const float expected = step == 2 ? .4f : 0.f; // Tie goes to the earlier tick.
        for (int cap : {0, 120}) {
            EXPECT_FLOAT_EQ(static_cast<float>(step) / 5.f, twentyFour.fraction(present, next, k120Hz, cap));
        }
        EXPECT_FLOAT_EQ(expected, twentyFour.fraction(present, next, k120Hz, 60));
        // Although the average would be 48 fps, the shorter spacing is only two ticks.
        EXPECT_FLOAT_EQ(0.f, twentyFour.fraction(present, next, k120Hz, 48));
    }
}

TEST(FrameGenerationCadenceTest, CapLimitsSpacingBetweenInsertsAndBothOriginals) {
    constexpr int64_t last = 1'000'000'000, due = last + 6 * k120Hz;
    const auto cadence = stableCadence(k120Hz, 6, last);
    for (int step = 0; step <= 6; ++step) {
        const float expected = step == 2 || step == 4 ? static_cast<float>(step) / 6.f : 0.f;
        EXPECT_FLOAT_EQ(expected, cadence.fraction(last + step * k120Hz, due, k120Hz, 60));
    }
}

TEST(FrameGenerationCadenceTest, ThirtyOnNinetyFitsTwoInsertsWithoutExceedingPanelRate) {
    constexpr int64_t tick = 11'111'111, last = 1'000'000'000, due = last + 3 * tick;
    const auto cadence = stableCadence(tick, 3, last);
    for (int step = 1; step < 3; ++step) {
        EXPECT_FLOAT_EQ(static_cast<float>(step) / 3.f, cadence.fraction(last + step * tick, due, tick, 120));
        EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + step * tick, due, tick, 60));
    }
    EXPECT_EQ(0, cadence.deferredTicks(due, tick, 120, true));
}

TEST(FrameGenerationCadenceTest, LookaheadFollowingLateReleaseRespectsTheActuallyDisplayedOriginal) {
    constexpr int64_t nominal = 1'000'000'000, actual = nominal + k120Hz, due = nominal + 4 * k120Hz;
    const auto cadence = stableCadence(k120Hz, 4, nominal);
    auto why = FrameGenerationEvent::UsablePair;
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(actual + k120Hz, due, k120Hz, 60, &why, actual));
    EXPECT_EQ(FrameGenerationEvent::OriginalProtectedSlot, why);
    EXPECT_FLOAT_EQ(.5f, cadence.fraction(actual + k120Hz, due, k120Hz, 120, nullptr, actual));
}

TEST(FrameGenerationCadenceTest, NinetyTo120UsesOnlyTheFreeTickOfEachCycle) {
    FrameGenerationCadence cadence;
    constexpr int rhythm[] = {2, 1, 1};
    int64_t last = 1'000'000'000;
    uint64_t frame = 1;
    cadence.observe(frame, last, k120Hz);
    for (int i = 0; i < 18; ++i) {
        const int slots = rhythm[i % 3];
        const auto due = last + slots * k120Hz;
        if (i >= 6) {
            EXPECT_EQ(4 * k120Hz / 3, cadence.sourceInterval());
            EXPECT_EQ(due, cadence.predictedNext());
            EXPECT_EQ(due, cadence.projectSourceTimestamp(last, last + 11'111'111));
            EXPECT_FLOAT_EQ(slots == 2 ? .5f : 0.f,
                            cadence.fraction(last + k120Hz, due, k120Hz, 120));
            EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, due, k120Hz, 90));
            EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, 0, k120Hz, 120));
            if (slots == 1) {
                // An isolated missing native slot is not a new two-tick phase.
                EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, due + k120Hz, k120Hz, 120));
            }
            EXPECT_FALSE(cadence.canDeferForMidpoint(due, k120Hz, 120));
            EXPECT_EQ(0, cadence.deferredTicks(due, k120Hz, 120, true));
        }
        cadence.observe(++frame, due, k120Hz);
        last = due;
    }
}

TEST(FrameGenerationCadenceTest, FiftyTo120FollowsTheWholeFiveIntervalCycle) {
    FrameGenerationCadence cadence;
    constexpr int rhythm[] = {2, 2, 3, 2, 3};
    int64_t last = 1'000'000'000;
    cadence.observe(1, last, k120Hz);
    for (uint32_t i = 0; i < 35; ++i) {
        const int slots = rhythm[i % 5];
        const auto due = last + slots * k120Hz;
        if (i >= 15) {
            EXPECT_EQ(due, cadence.predictedNext());
            EXPECT_FLOAT_EQ(1.f / static_cast<float>(slots),
                            cadence.fraction(last + k120Hz, due, k120Hz, 120));
            EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, due, k120Hz, 60));
            EXPECT_FLOAT_EQ(slots == 3 ? 2.f / 3.f : 0.f,
                            cadence.fraction(last + 2 * k120Hz, due, k120Hz, 120));
            EXPECT_EQ(0, cadence.deferredTicks(due, k120Hz, 120, true));
        }
        cadence.observe(i + 2, due, k120Hz);
        last = due;
    }
}

TEST(FrameGenerationCadenceTest, KeepsFixedCadenceThroughOneShortOutlierButNotAStall) {
    int64_t last = 1'000'000'000;
    auto cadence = stableCadence(k120Hz, 2, last);
    // Do not fill the anomalous interval itself. The next good pair can use the old estimate.
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, last + 3 * k120Hz, k120Hz, 120));
    last += 3 * k120Hz;
    cadence.observe(6, last, k120Hz);
    EXPECT_EQ(2 * k120Hz, cadence.sourceInterval());
    EXPECT_FLOAT_EQ(.5f, cadence.fraction(last + k120Hz, last + 2 * k120Hz, k120Hz, 120));
    last += 6 * k120Hz; // Even a sub-85ms stall cannot preserve a half-rate lock.
    cadence.observe(7, last, k120Hz);
    EXPECT_EQ(0, cadence.predictedNext());
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, last + 2 * k120Hz, k120Hz, 120));
}

TEST(FrameGenerationCadenceTest, SkipsSeekAndRefreshChange) {
    constexpr int64_t last = 1'000'000'000;
    auto cadence = stableCadence(k120Hz, 2, last);
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, last + 90'000'000, k120Hz, 0));
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k60Hz, last + 2 * k60Hz, k60Hz, 0));
    cadence.observe(6, last + 180'000'000, k120Hz);
    EXPECT_EQ(0, cadence.predictedNext());
}

TEST(FrameGenerationCadenceTest, DoesNotGenerateAtPanelRate) {
    constexpr int64_t last = 1'000'000'000;
    auto cadence = stableCadence(k120Hz, 1, last);
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, last + k120Hz, k120Hz, 0));
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, last + 2 * k120Hz, k120Hz, 0));
    cadence.observe(6, last + 2 * k120Hz, k120Hz); // One lost refresh is not half-rate.
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + 3 * k120Hz, last + 4 * k120Hz, k120Hz, 0));
    EXPECT_EQ(0, cadence.deferredTicks(last + 4 * k120Hz, k120Hz, 120, true));
}

TEST(FrameGenerationCadenceTest, InsertsBeforeJustReadyOriginalWithoutBreakingCadence) {
    constexpr int64_t last = 1'000'000'000;
    auto cadence = stableCadence(k120Hz, 2, last);
    // The original is first available on its own slot, not a slot earlier.
    const auto due = last + 2 * k120Hz;
    EXPECT_FALSE(cadence.canDeferForMidpoint(due - k120Hz, k120Hz, 120));
    EXPECT_TRUE(cadence.canDeferForMidpoint(due, k120Hz, 120));
    EXPECT_FALSE(cadence.canDeferForMidpoint(due, k120Hz, 60));
    EXPECT_FALSE(cadence.canDeferForMidpoint(due + k120Hz, k120Hz, 120));
    // SF samples the nominal slot even though the original is shown one vsync later.
    cadence.observe(6, due, k120Hz);
    EXPECT_TRUE(cadence.canDeferForMidpoint(due + 2 * k120Hz, k120Hz, 120));
}

TEST(FrameGenerationCadenceTest, DefersAtHalfRefreshOnly) {
    constexpr int64_t last = 1'000'000'000;
    const auto thirtyAt60 = stableCadence(k60Hz, 2, last);
    EXPECT_TRUE(thirtyAt60.canDeferForMidpoint(last + 2 * k60Hz, k60Hz, 60));
    EXPECT_FALSE(thirtyAt60.canDeferForMidpoint(last + 2 * k60Hz, k120Hz, 120));
    const auto thirtyAt120 = stableCadence(k120Hz, 4, last);
    EXPECT_FALSE(thirtyAt120.canDeferForMidpoint(last + 4 * k120Hz, k120Hz, 120));
}

TEST(FrameGenerationCadenceTest, ThirtyOn120DefersByTwoTicks) {
    constexpr int64_t last = 1'000'000'000;
    const auto half = stableCadence(k120Hz, 2, last);
    EXPECT_EQ(1, half.deferredTicks(last + 2 * k120Hz, k120Hz, 120, false));
    EXPECT_EQ(1, half.deferredTicks(last + 2 * k120Hz, k120Hz, 120, true));
    auto quarter = stableCadence(k120Hz, 4, last);
    const auto due = last + 4 * k120Hz;
    auto why = FrameGenerationEvent::UsablePair;
    // The slow-source budget on a 120 Hz panel holds the two-tick midpoint for a
    // 30 Hz source with or without an explicit buffering vote; the cap still binds.
    EXPECT_EQ(2, quarter.deferredTicks(due, k120Hz, 120, false));
    EXPECT_EQ(2, quarter.deferredTicks(due, k120Hz, 60, true));
    EXPECT_EQ(2, quarter.deferredTicks(due, k120Hz, 120, true));
    EXPECT_EQ(0, quarter.deferredTicks(due, k120Hz, 59, true, &why));
    EXPECT_EQ(FrameGenerationEvent::FpsCap, why);
    EXPECT_EQ(0, quarter.deferredTicks(due + k120Hz, k120Hz, 120, true, &why));
    EXPECT_EQ(FrameGenerationEvent::PredictionPhase, why);
    const auto fifteen = stableCadence(k60Hz, 4, last);
    EXPECT_EQ(0, fifteen.deferredTicks(last + 4 * k60Hz, k60Hz, 60, true));
    const auto film = stableCadence(k120Hz, 5, last);
    EXPECT_EQ(2, film.deferredTicks(last + 5 * k120Hz, k120Hz, 120, true));
    quarter.observe(6, due + k120Hz, k120Hz); // Need clean cadence again to hold a ready frame.
    EXPECT_EQ(0, quarter.deferredTicks(due + 5 * k120Hz, k120Hz, 60, true, &why));
    EXPECT_EQ(FrameGenerationEvent::CadenceUnstable, why);
}

TEST(FrameGenerationCadenceTest, AnOngoingHoldSurvivesOneJitteredInterval) {
    constexpr int64_t last = 1'000'000'000;
    auto quarter = stableCadence(k120Hz, 4, last);
    quarter.observe(6, last + 5 * k120Hz, k120Hz); // One jittered interval breaks the 3-window.
    auto why = FrameGenerationEvent::UsablePair;
    EXPECT_EQ(0, quarter.deferredTicks(last + 9 * k120Hz, k120Hz, 120, true, &why));
    EXPECT_EQ(FrameGenerationEvent::CadenceUnstable, why);
    // While a hold run is in progress the same rhythm still holds: the release stays
    // bounded by the same gap limit and the phase check still gates it.
    EXPECT_EQ(2, quarter.deferredTicks(last + 9 * k120Hz, k120Hz, 120, true, &why, 0, true));
}

TEST(FrameGenerationCadenceTest, ReacquiresAfterFrameDiscontinuityOrSourceRateChange) {
    constexpr int64_t last = 1'000'000'000;
    auto cadence = stableCadence(k120Hz, 2, last);
    const auto start = last + 2 * k120Hz;
    cadence.observe(12, start, k120Hz);
    EXPECT_EQ(0, cadence.predictedNext());
    for (uint32_t i = 1; i <= 3; ++i) cadence.observe(12 + i, start + 2 * i * k120Hz, k120Hz);
    const auto half = start + 6 * k120Hz;
    EXPECT_EQ(1, cadence.deferredTicks(half + 2 * k120Hz, k120Hz, 120, false));
    for (uint32_t i = 1; i <= 3; ++i) cadence.observe(15 + i, half + i * k120Hz, k120Hz);
    const auto native = half + 3 * k120Hz;
    EXPECT_EQ(native + k120Hz, cadence.predictedNext());
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(native + k120Hz, native + 2 * k120Hz, k120Hz, 120));
    cadence.observe(2, native + k120Hz, k120Hz);
    EXPECT_EQ(0, cadence.predictedNext());
}

TEST(FrameGenerationCadenceTest, AnchorsVideoTimestampsToOriginalVblank) {
    constexpr int64_t last = 1'000'000'000;
    constexpr int64_t pts = last - 6'000'000;
    const auto cadence = stableCadence(k120Hz, 2, last);
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, pts + 2 * k120Hz, k120Hz, 120));
    const auto projected = cadence.projectSourceTimestamp(pts, pts + 2 * k120Hz);
    EXPECT_EQ(last + 2 * k120Hz, projected);
    EXPECT_FLOAT_EQ(.5f, cadence.fraction(last + k120Hz, projected, k120Hz, 120));
    EXPECT_EQ(0, cadence.projectSourceTimestamp(pts, pts - k120Hz));
    EXPECT_EQ(0, cadence.projectSourceTimestamp(pts, pts + 500'000'000));
}

TEST(FrameGenerationCadenceTest, KeepsHistoryAcrossVsyncPredictorRefits) {
    constexpr int64_t start = 1'000'000'000;
    constexpr int64_t slot = 8'280'000;
    constexpr int64_t nextEstimate = 8'307'000;
    FrameGenerationCadence cadence;
    cadence.observe(1, start, 8'311'000);
    cadence.observe(2, start + 2 * slot, 8'267'000);
    cadence.observe(3, start + 4 * slot, 8'300'000);
    cadence.observe(3, start + 5 * slot, 8'276'000); // No original latched here.
    cadence.observe(4, start + 6 * slot, 8'282'000);
    const auto next = start + 8 * slot;
    EXPECT_EQ(next, cadence.predictedNext());
    EXPECT_FLOAT_EQ(.5f, cadence.fraction(next - slot, next, nextEstimate, 120));
    EXPECT_TRUE(cadence.canDeferForMidpoint(next, nextEstimate, 120));
    EXPECT_FALSE(cadence.canDeferForMidpoint(next, nextEstimate, 60));

    cadence.observe(5, next, k60Hz);
    EXPECT_EQ(0, cadence.predictedNext());
}

TEST(FrameGenerationCadenceTest, ShortMeasuredVblanksAreStillFullRate) {
    constexpr int64_t start = 1'000'000'000;
    constexpr int64_t slot = 8'280'000;
    FrameGenerationCadence cadence;
    for (uint32_t i = 0; i < 5; ++i) {
        cadence.observe(i + 1, start + i * slot, k120Hz);
    }
    EXPECT_EQ(start + 5 * slot, cadence.predictedNext());
    EXPECT_FALSE(cadence.canDeferForMidpoint(start + 5 * slot, k120Hz, 120));
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(start + 5 * slot, start + 6 * slot, k120Hz, 120));
}

TEST(FrameGenerationGpuPolicyTest, UsesFullReserveUntilSustainedGpuSlack) {
    adpf::impl::FrameGenerationGpuPolicy policy;
    for (int i = 0; i < 15; ++i) policy.observe(k120Hz, 4'000'000);
    EXPECT_TRUE(policy.needsFullReserve());
    policy.observe(k120Hz, 4'000'000);
    EXPECT_FALSE(policy.needsFullReserve());
    policy.observe(k120Hz, 2'500'000); // Hysteresis: not yet a tight deadline.
    EXPECT_FALSE(policy.needsFullReserve());
    policy.observe(k120Hz, -600'000);
    EXPECT_TRUE(policy.needsFullReserve());
}

TEST(FrameGenerationGpuPolicyTest, IdleOrLossOfSlackResetsTheReserveHistory) {
    adpf::impl::FrameGenerationGpuPolicy policy;
    for (int i = 0; i < 15; ++i) policy.observe(k60Hz, 7'000'000);
    policy.observe(k60Hz, 5'000'000);
    policy.observe(k60Hz, 7'000'000);
    EXPECT_TRUE(policy.needsFullReserve());
    for (int i = 0; i < 16; ++i) policy.observe(k60Hz, 7'000'000);
    EXPECT_FALSE(policy.needsFullReserve());
    policy.reset();
    EXPECT_TRUE(policy.needsFullReserve());
}

TEST(FrameGenerationDiagnosticsTest, BoundedTableEvictsOldestLayerAndKeepsCountersSeparate) {
    FrameGenerationDiagnostics diagnostics;
    for (uint32_t i = 1; i <= FrameGenerationDiagnostics::kMaxLayers; ++i) {
        diagnostics.observe(i, 10001, "player", i).events.note(FrameGenerationEvent::ReadyHead);
    }
    diagnostics.observe(1, 10001, "player", 99);
    auto& added = diagnostics.observe(100, 10002, std::string(500, 'x'), 100);
    EXPECT_EQ(FrameGenerationDiagnostics::kMaxName, added.name.size());
    EXPECT_EQ(nullptr, diagnostics.find(2));
    ASSERT_NE(nullptr, diagnostics.find(1));
    EXPECT_EQ(1u, diagnostics.find(1)->events.counts[static_cast<size_t>(FrameGenerationEvent::ReadyHead)]);
    EXPECT_EQ(0u, added.events.counts[static_cast<size_t>(FrameGenerationEvent::ReadyHead)]);
}

TEST(FrameGenerationDiagnosticsTest, ReportsDistinctTimingRejections) {
    constexpr int64_t last = 1'000'000'000;
    auto cadence = stableCadence(k120Hz, 2, last);
    const auto due = last + 2 * k120Hz;
    auto why = FrameGenerationEvent::UsablePair;
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, due, k120Hz, 60, &why));
    EXPECT_EQ(FrameGenerationEvent::FpsCap, why);
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(due, due, k120Hz, 120, &why));
    EXPECT_EQ(FrameGenerationEvent::NextSlot, why);
    EXPECT_FALSE(cadence.canDeferForMidpoint(due + k120Hz, k120Hz, 120, &why));
    EXPECT_EQ(FrameGenerationEvent::PredictionPhase, why);
}

TEST(FrameGenerationCadenceTest, SlowSourcesUseBoundedInsertionBudget) {
    constexpr int64_t last = 1'000'000'000;
    // 10 fps on a 120 Hz panel: 12 slots per original, but only 3 phases
    // (~30 fps) instead of filling all 12 slots.
    const auto ten = stableCadence(k120Hz, 12, last);
    for (int step = 1; step < 12; ++step) {
        const auto present = last + step * k120Hz;
        const auto next = last + 12 * k120Hz;
        const float value = ten.fraction(present, next, k120Hz, 120);
        EXPECT_LE(value, 1.f) << step;
        // Only steps 4 and 8 are emitted: 10 fps -> ~30 fps (3 phases per original).
        EXPECT_FLOAT_EQ(step % 4 == 0 ? static_cast<float>(step) / 12.f : 0.f, value) << step;
    }
    // 24 fps still uses the regular four-tick spacing.
    const auto twentyFour = stableCadence(k120Hz, 5, last);
    EXPECT_FLOAT_EQ(.4f, twentyFour.fraction(last + 2 * k120Hz, last + 5 * k120Hz, k120Hz, 120));
    // 20 fps on 120 Hz is budgeted to four distinct outputs with even two-tick
    // spacing, not to a phase on every panel slot.
    const auto twenty = stableCadence(k120Hz, 6, last);
    for (int step = 1; step < 6; ++step) {
        const float value = twenty.fraction(last + step * k120Hz, last + 6 * k120Hz, k120Hz, 120);
        EXPECT_FLOAT_EQ(step % 2 == 0 ? static_cast<float>(step) / 6.f : 0.f, value) << step;
    }
}
} // namespace

TEST(FrameGenerationCadenceTest, SelectedAppsMayHoldAnyUniformRhythmWithinTheSourceGap) {
    constexpr int64_t last = 1'000'000'000;
    for (int span : {3, 4, 5, 6}) {
        const auto cadence = stableCadence(k120Hz, span, last);
        const auto due = last + span * k120Hz;
        // On a 120 Hz panel the slow-source budget already holds these midpoints; the
        // explicit span grant matters for slower sources and other panel rates.
        EXPECT_EQ(span / 2, cadence.deferredTicks(due, k120Hz, 120, true)) << span;
        EXPECT_EQ(span / 2, cadence.deferredTicks(due, k120Hz, 120, false, nullptr, span - 1)) << span;
        EXPECT_EQ(span / 2, cadence.deferredTicks(due, k120Hz, 120, false, nullptr, span)) << span;
    }
    // 20 FPS at 60 Hz would hold B for 50 ms; still within the 85 ms gap limit.
    const auto slow = stableCadence(k60Hz, 3, last);
    EXPECT_EQ(1, slow.deferredTicks(last + 3 * k60Hz, k60Hz, 60, false, nullptr, 6));
    // 15 FPS at 60 Hz releases B 100 ms after A: within the 130 ms gap limit, held by
    // an explicit grant and rejected without one.
    const auto tooSlow = stableCadence(k60Hz, 4, last);
    EXPECT_EQ(2, tooSlow.deferredTicks(last + 4 * k60Hz, k60Hz, 60, false, nullptr, 6));
    EXPECT_EQ(0, tooSlow.deferredTicks(last + 4 * k60Hz, k60Hz, 60, false));
}

} // namespace android::surfaceflinger
