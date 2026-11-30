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

TEST(FrameGenerationCadenceTest, PreservesEvenSlotsForVideo) {
    constexpr int64_t last = 1'000'000'000;
    const auto thirty = stableCadence(k60Hz, 2, last);
    EXPECT_FLOAT_EQ(.5f, thirty.fraction(last + k60Hz, last + 2 * k60Hz, k60Hz, 60));
    const auto thirty120 = stableCadence(k120Hz, 4, last);
    EXPECT_FLOAT_EQ(0.f, thirty120.fraction(last + k120Hz, last + 4 * k120Hz, k120Hz, 60));
    EXPECT_FLOAT_EQ(.5f, thirty120.fraction(last + 2 * k120Hz, last + 4 * k120Hz, k120Hz, 60));
    const auto twentyFour = stableCadence(k120Hz, 5, last);
    EXPECT_FLOAT_EQ(.2f, twentyFour.fraction(last + k120Hz, last + 5 * k120Hz, k120Hz, 120));
    EXPECT_FLOAT_EQ(.8f, twentyFour.fraction(last + 4 * k120Hz, last + 5 * k120Hz, k120Hz, 120));
    EXPECT_FLOAT_EQ(0.f, twentyFour.fraction(last + 2 * k120Hz, last + 5 * k120Hz, k120Hz, 60));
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
    const auto cadence = stableCadence(k120Hz, 1, last);
    EXPECT_FLOAT_EQ(0.f, cadence.fraction(last + k120Hz, last + k120Hz, k120Hz, 0));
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
    for (int64_t i = 0; i < 5; ++i) {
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

} // namespace
} // namespace android::surfaceflinger
