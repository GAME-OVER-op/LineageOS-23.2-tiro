/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>
#include "FrameGenerationPair.h"
#include "FrameGenerationSession.h"
#include <vector>

namespace android::surfaceflinger {
namespace {
constexpr FrameGenerationWindow game{10124, 54, {0, 0, 2480, 1116}};
constexpr FrameGenerationWindow home{10125, 38, {0, 0, 1116, 2480}};

TEST(FrameGenerationSessionTest, NoPhaseSurvivesTouchModeTransitionOrWrongPredictorPeriod) {
    FrameGenerationModeClock clock;
    constexpr int64_t hi = 8'333'333, lo = 16'666'667;
    int64_t now = 1'000'000'000;
    for (int n = 0; n < 4; ++n) clock.observe(0, lo, lo, now += lo, false);
    EXPECT_TRUE(clock.observe(0, lo, lo, now += lo, false));
    EXPECT_FALSE(clock.observe(0, lo, lo, now += lo, true));
    EXPECT_FALSE(clock.observe(1, hi, lo, now += hi, false));
    EXPECT_FALSE(clock.observe(1, hi, hi, now += hi, false));
    EXPECT_FALSE(clock.observe(1, hi, hi, now, false)); // same commit must not count twice
    for (int n = 0; n < 3; ++n) clock.observe(1, hi, hi, now += hi, false);
    EXPECT_TRUE(clock.observe(1, hi, hi - 45'000, now += hi, false));
    EXPECT_FALSE(clock.observe(2, hi, hi, now += hi, false)); // mode ID changed, same Hz
}

TEST(FrameGenerationSessionTest, OverviewCancelsHeldGameBeforeItLosesFocus) {
    FrameGenerationSession s;
    EXPECT_FALSE(s.allows(game.uid));
    EXPECT_TRUE(s.update(game, false));
    ASSERT_TRUE(s.allows(game.uid));
    EXPECT_TRUE(s.wantsRefresh(true, true));
    // The live tile still posts buffers and WM still names the game during gesture handoff.
    EXPECT_TRUE(s.update(game, true));
    EXPECT_FALSE(s.allows(game.uid));
    EXPECT_FALSE(s.wantsRefresh(true, true));
    EXPECT_FALSE(s.update(game, true));
    EXPECT_TRUE(s.update(home, false));
    EXPECT_FALSE(s.allows(game.uid));
    EXPECT_TRUE(s.allows(home.uid));
}

TEST(FrameGenerationSessionTest, RefreshLeaseDoesNotDependOnTouchOrSpareVblank) {
    FrameGenerationSession s;
    s.update(game, false);
    for (int frame = 0; frame < 360; ++frame) {
        EXPECT_FALSE(s.update(game, false));
        EXPECT_TRUE(s.wantsRefresh(true, true));
    }
    EXPECT_FALSE(s.wantsRefresh(false, true)); // Off/not selected/power saving
    EXPECT_FALSE(s.wantsRefresh(true, false)); // No eligible content (or Video-only without codec)
    EXPECT_TRUE(s.update(std::nullopt, false));
    EXPECT_FALSE(s.wantsRefresh(true, true));
}

TEST(FrameGenerationSessionTest, RootTransitionPrecedesInputConsumerAndFocusHandoff) {
    FrameGenerationSession s;
    ASSERT_TRUE(s.update(game, false));
    EXPECT_TRUE(s.update(game, false, true)); // old app still focused; no Recents consumer yet
    EXPECT_FALSE(s.allows(game.uid));
    EXPECT_FALSE(s.wantsRefresh(true, true));
    EXPECT_TRUE(s.update(game, true, true));
    EXPECT_TRUE(s.update(home, true, false));
    EXPECT_FALSE(s.allows(home.uid));
    EXPECT_TRUE(s.update(game, false, false)); // cancelled gesture: cold start on originals
    EXPECT_TRUE(s.allows(game.uid));
}

TEST(FrameGenerationSessionTest, NewWindowOrMovingTaskGeometryInvalidatesOldPhases) {
    FrameGenerationSession s;
    s.update(game, false);
    auto moved = game;
    moved.bounds = {42, 50, 1850, 1024};
    EXPECT_TRUE(s.update(moved, false));
    EXPECT_FALSE(s.update(moved, false));
    ++moved.inputWindowId;
    EXPECT_TRUE(s.update(moved, false));
    EXPECT_TRUE(s.update(home, false));
    EXPECT_FALSE(s.allows(game.uid));
}

struct HeadTexture { uint64_t getId() const { return 99; } };
struct HeadState { int bufferData, crop; };
struct HeadEntry { uint32_t layerId; HeadState state; HeadTexture* externalTexture; };
struct HeadTxn {
    uint64_t id;
    std::vector<HeadEntry> states;
    std::vector<int> displays, transactionBarriers;
};
struct HeadQueue {
    HeadTxn txn;
    template <typename Fn> void forEachPendingQueueHead(Fn fn) { fn(txn); }
};
struct RequestedCrop {
    int crop;
    bool isSimpleBufferUpdate(const HeadState& s) const { return s.crop == crop; }
};

TEST(FrameGenerationSessionTest, ReadyHeadCannotReuseProducerCropAfterOtherTokenCommits) {
    struct Source { FrameGenerationPairId pair; uint32_t sequence; int nextData; };
    const Source src{{{7, 10, 90}, {7, 11, 99}, 123}, 3, 22};
    HeadTexture texture;
    HeadQueue queue{{123, {{3, {22, 1920}, &texture}}, {}, {}}};
    RequestedCrop requested{1920};
    ASSERT_TRUE(hasCompatibleFrameGenerationHead(queue, &requested, src));
    requested.crop = 1440; // Same current buffer and fence, different post-flush mapping.
    EXPECT_FALSE(hasCompatibleFrameGenerationHead(queue, &requested, src));
    requested.crop = 1920;
    ++queue.txn.id;
    EXPECT_FALSE(hasCompatibleFrameGenerationHead(queue, &requested, src));
    --queue.txn.id;
    queue.txn.transactionBarriers.push_back(1);
    EXPECT_FALSE(hasCompatibleFrameGenerationHead(queue, &requested, src));
}
} // namespace
} // namespace android::surfaceflinger
