/* SPDX-License-Identifier: Apache-2.0 */
#include "Scheduler/FrameGenerationRefresh.h"

#include <array>
#include <gtest/gtest.h>

namespace android::scheduler {
namespace {

constexpr std::array<FrameGenerationRefreshRate, 6> kModes = {{
        {0, 60_Hz, 60_Hz}, {0, 120.77_Hz, 120.77_Hz}, {0, 144_Hz, 144_Hz},
        {1, 120.9_Hz, 120.9_Hz}, {0, 120.77_Hz, 40_Hz}, {0, 90_Hz, 90_Hz},
}};

auto choose(int group, FpsRanges primary = {}, FpsRanges app = {}) {
    return findFrameGenerationMode(kModes, group, primary, app, [](auto mode) { return mode; });
}

TEST(FrameGenerationRefreshTest, RequestsNominal120WithoutCrossingGroups) {
    const auto selected = choose(0);
    ASSERT_NE(kModes.end(), selected);
    EXPECT_FLOAT_EQ(120.77f, selected->physical.getValue());
    EXPECT_FLOAT_EQ(120.77f, selected->render.getValue());
    EXPECT_EQ(kModes.end(), choose(2));
}

TEST(FrameGenerationRefreshTest, ThermalAndRenderLimitsStillApply) {
    const FpsRanges limited = {{60_Hz, 90_Hz}, {60_Hz, 90_Hz}};
    EXPECT_EQ(kModes.begin() + 5, choose(0, limited));
    EXPECT_EQ(kModes.begin() + 5, choose(0, {}, limited));
    EXPECT_EQ(kModes.begin(), choose(0, {{60_Hz, 60_Hz}, {60_Hz, 60_Hz}}));
    EXPECT_EQ(kModes.begin() + 4, choose(0, {{90_Hz, 144_Hz}, {30_Hz, 60_Hz}}));
    EXPECT_EQ(kModes.end(), choose(0, {{144_Hz, 144_Hz}, {144_Hz, 144_Hz}}));
}

} // namespace
} // namespace android::scheduler
