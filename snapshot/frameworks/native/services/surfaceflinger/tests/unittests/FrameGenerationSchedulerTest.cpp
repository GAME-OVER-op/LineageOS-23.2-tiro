/* SPDX-License-Identifier: Apache-2.0 */
#include <com_android_graphics_surfaceflinger_flags.h>
#include <common/test/FlagUtils.h>

#include "SurfaceFlingerDefaultFactory.h"
#include "TestableScheduler.h"
#include "mock/DisplayHardware/MockDisplayMode.h"
#include "mock/MockSchedulerCallback.h"
#include "mock/MockTimeStats.h"

namespace android::scheduler {
namespace {
using namespace com::android::graphics::surfaceflinger;
using android::mock::createDisplayMode;
using display::DisplayModeRequest;
using testing::ElementsAre;
using testing::Field;

struct Panel {
    explicit Panel(PhysicalDisplayId id)
          : low{60_Hz, ftl::as_non_null(createDisplayMode(id, DisplayModeId(0), 60_Hz))},
            high{120_Hz, ftl::as_non_null(createDisplayMode(id, DisplayModeId(1), 120_Hz))},
            selector(std::make_shared<RefreshRateSelector>(
                    makeModes(low.modePtr, high.modePtr), low.modePtr->getId(),
                    RefreshRateSelector::Config{.enableFrameRateOverride = true})) {}

    FrameRateMode low, high;
    std::shared_ptr<RefreshRateSelector> selector;
};

class FrameGenerationSchedulerTest : public testing::Test {
protected:
    static constexpr PhysicalDisplayId kPrimary = PhysicalDisplayId::fromPort(0);
    static constexpr PhysicalDisplayId kExternal = PhysicalDisplayId::fromPort(1);
    Panel panel{kPrimary};
    surfaceflinger::DefaultFactory factory;
    android::mock::TimeStats stats;
    mock::SchedulerCallback callback;
    TestableScheduler scheduler{std::make_unique<android::mock::VsyncController>(),
                                std::make_shared<android::mock::VSyncTracker>(), panel.selector,
                                factory, stats, callback};

    void SetUp() override {
        scheduler.setDisplayPowerMode(kPrimary, hal::PowerMode::ON);
        scheduler.setTouchStateAndIdleTimerPolicy(kPrimary, {.idle = true});
    }
};

TEST_F(FrameGenerationSchedulerTest, OverridesIdleButNotGameFpsOrDisplayPolicy)
        FTL_FAKE_GUARD(kMainThreadContext) {
    constexpr uid_t kGameUid = 10999;
    scheduler.setContentRequirements({{.ownerUid = kGameUid,
                                       .vote = RefreshRateSelector::LayerVoteType::ExplicitExact,
                                       .desiredRefreshRate = 30_Hz, .weight = 1.f}});
    ASSERT_EQ(panel.low, scheduler.getPreferredDisplayMode());

    // No buffers, generated inserts, touch hint or idle timer reset needed to enter 120 Hz.
    EXPECT_CALL(callback, requestDisplayModes(ElementsAre(Field(&DisplayModeRequest::mode,
                                                               panel.high))));
    scheduler.setFrameGenerationRefresh(true);
    scheduler.setFrameGenerationRefresh(true);
    EXPECT_FALSE(scheduler.isTouchActive());
    const auto gameFps = scheduler.getFrameRateOverride(kGameUid);
    ASSERT_TRUE(gameFps);
    EXPECT_TRUE(isApproxEqual(*gameFps, 30_Hz));

    const FpsRanges low{{60_Hz, 60_Hz}, {60_Hz, 60_Hz}};
    const FpsRanges full{{60_Hz, 120_Hz}, {30_Hz, 120_Hz}};
    for (const auto& [primary, expected] : {std::pair{low, panel.low}, {full, panel.high}}) {
        panel.selector->setPolicy(RefreshRateSelector::DisplayManagerPolicy{
                panel.low.modePtr->getId(), primary, full});
        EXPECT_EQ(expected, scheduler.getPreferredDisplayMode());
    }

    EXPECT_CALL(callback, requestDisplayModes(ElementsAre(Field(&DisplayModeRequest::mode,
                                                               panel.low))));
    scheduler.setFrameGenerationRefresh(false); // Recents, still idle: restore immediately.
    scheduler.setFrameGenerationRefresh(false);
}

TEST_F(FrameGenerationSchedulerTest, DoesNotMigrateOrPropagateToFollowers)
        FTL_FAKE_GUARD(kMainThreadContext) {
    SET_FLAG_FOR_TEST(flags::pacesetter_selection, false);
    SET_FLAG_FOR_TEST(flags::follower_arbitrary_refresh_rate_selection, false);
    const Panel external{kExternal};
    scheduler.registerDisplay(kExternal, ui::DisplayConnectionType::External, external.selector,
                              kPrimary);
    scheduler.setDisplayPowerMode(kExternal, hal::PowerMode::ON);
    scheduler.setTouchStateAndIdleTimerPolicy(kPrimary, {.idle = true});
    EXPECT_CALL(callback, requestDisplayModes(testing::UnorderedElementsAre(
                                  Field(&DisplayModeRequest::mode, panel.high),
                                  Field(&DisplayModeRequest::mode, external.low))));
    scheduler.setFrameGenerationRefresh(true);

    ASSERT_TRUE(scheduler.designatePacesetterDisplay(kExternal));
    scheduler.setTouchStateAndIdleTimerPolicy(kExternal, {.idle = true});
    scheduler.setFrameGenerationRefresh(true);
    EXPECT_EQ(external.low, scheduler.getPreferredDisplayMode());
    ASSERT_TRUE(scheduler.designatePacesetterDisplay(kPrimary));
    scheduler.setTouchStateAndIdleTimerPolicy(kPrimary, {.idle = true});
    EXPECT_EQ(panel.low, scheduler.getPreferredDisplayMode());
    scheduler.setDisplayPowerMode(kPrimary, hal::PowerMode::DOZE);
    scheduler.setFrameGenerationRefresh(true);
    scheduler.setDisplayPowerMode(kPrimary, hal::PowerMode::ON);
    EXPECT_EQ(panel.low, scheduler.getPreferredDisplayMode());
}

TEST_F(FrameGenerationSchedulerTest, ReconcilesRequestThatOutlivesForeground)
        FTL_FAKE_GUARD(kMainThreadContext) {
    // Release while a high request is in the SF callback. The next commit must re-issue 60 Hz
    // even though the summary hasn't changed and the requested-mode cache already says 60.
    EXPECT_CALL(callback, requestDisplayModes(ElementsAre(Field(&DisplayModeRequest::mode,
                                                               panel.low)))).Times(2);
    EXPECT_CALL(callback, requestDisplayModes(ElementsAre(Field(&DisplayModeRequest::mode,
                                                               panel.high))))
            .WillOnce([&](const auto&) {
                FTL_FAKE_GUARD(kMainThreadContext, scheduler.setFrameGenerationRefresh(false));
            });
    EXPECT_CALL(scheduler, scheduleFrame(testing::_));
    scheduler.setFrameGenerationRefresh(true);
    scheduler.chooseRefreshRateForContent(nullptr, false);
}

} // namespace
} // namespace android::scheduler
