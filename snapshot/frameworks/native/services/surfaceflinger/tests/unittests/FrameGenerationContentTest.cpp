/* SPDX-License-Identifier: Apache-2.0 */

#include <gtest/gtest.h>

#include <limits>

#include "FrameGenerationContent.h"

namespace android::surfaceflinger {
namespace {

constexpr int64_t kSlot = 8'333'333; // 120 Hz panel
constexpr int64_t kNow = 1'000'000'000;
constexpr int64_t kScreen = 1080 * 2400;

FrameGenerationContent moving(bool tagged, bool yuv, int64_t area, int64_t last = kNow) {
    FrameGenerationContent layer;
    for (uint32_t i = 0; i < 4; ++i) {
        layer.observe(i + 1, last - (3 - i) * 2 * kSlot, kSlot, tagged, yuv, area);
    }
    return layer;
}

TEST(FrameGenerationContentTest, PosterAndOneOffUpdateDoNotEstablishMotion) {
    FrameGenerationContent poster;
    poster.observe(10, kNow, kSlot, true, true, kScreen);
    for (int i = 1; i <= 8; ++i) {
        poster.observe(10, kNow + i * kSlot, kSlot, true, true, kScreen);
        EXPECT_EQ(0, poster.priority(kNow + i * kSlot, kSlot));
        EXPECT_FALSE(poster.bufferedVideo());
    }
    poster.observe(11, kNow + 10 * kSlot, kSlot, true, true, kScreen);
    EXPECT_EQ(0, poster.priority(kNow + 10 * kSlot, kSlot));
}

TEST(FrameGenerationContentTest, WeighsVideoEvidenceAgainstActualVisibleFootprint) {
    const auto game = moving(false, false, kScreen);
    const auto yuv = moving(false, true, kScreen / 3);
    const auto tagged = moving(true, false, kScreen / 3);
    const auto pip = moving(true, true, kScreen / 16);
    EXPECT_GT(game.priority(kNow, kSlot), 0);
    EXPECT_GT(yuv.priority(kNow, kSlot), game.priority(kNow, kSlot));
    EXPECT_GT(tagged.priority(kNow, kSlot), yuv.priority(kNow, kSlot));
    EXPECT_LT(pip.priority(kNow, kSlot), game.priority(kNow, kSlot));
    EXPECT_FALSE(game.bufferedVideo());
    EXPECT_TRUE(yuv.bufferedVideo());
    EXPECT_TRUE(tagged.bufferedVideo());
}

TEST(FrameGenerationContentTest, DuplicateUpdatesGeometryButKeepsTimeAndPerBufferEvidence) {
    auto video = moving(true, false, kScreen);
    const auto initial = video.priority(kNow, kSlot);
    video.observe(4, kNow + kSlot, kSlot, false, false, kScreen / 2);
    EXPECT_EQ(initial / 2, video.priority(kNow + kSlot, kSlot));
    EXPECT_TRUE(video.bufferedVideo());
    video.observe(5, kNow + 2 * kSlot, kSlot, false, false, kScreen);
    EXPECT_FALSE(video.bufferedVideo());
    EXPECT_EQ(moving(false, false, kScreen).priority(kNow, kSlot),
              video.priority(kNow + 2 * kSlot, kSlot));
    // A late marker for the same latched frame classifies it without counting a new frame.
    video.observe(5, kNow + 3 * kSlot, kSlot, true, false, kScreen);
    EXPECT_TRUE(video.bufferedVideo());
    EXPECT_EQ(initial, video.priority(kNow + 3 * kSlot, kSlot));
    video.observe(5, kNow + 3 * kSlot, kSlot, false, false, 0);
    EXPECT_EQ(0, video.priority(kNow + 3 * kSlot, kSlot));
    EXPECT_FALSE(video.bufferedVideo());
}

TEST(FrameGenerationContentTest, PausedVideoYieldsToScrollingAndMustReestablishMotion) {
    auto video = moving(true, true, kScreen);
    // No callback is needed to expire priority on the queue path.
    EXPECT_EQ(0, video.priority(kNow + 4 * kSlot, kSlot));
    for (int i = 1; i <= 12; ++i) {
        video.observe(4, kNow + i * kSlot, kSlot, false, false, kScreen);
    }
    const int64_t resume = kNow + 13 * kSlot;
    EXPECT_FALSE(video.bufferedVideo());
    const auto scroll = moving(false, false, kScreen / 2, resume);
    EXPECT_GT(scroll.priority(resume, kSlot), video.priority(resume, kSlot));
    video.observe(5, resume, kSlot, true, false, kScreen);
    EXPECT_EQ(0, video.priority(resume, kSlot));
    video.observe(6, resume + 2 * kSlot, kSlot, true, false, kScreen);
    EXPECT_EQ(0, video.priority(resume + 2 * kSlot, kSlot));
    video.observe(7, resume + 4 * kSlot, kSlot, true, false, kScreen);
    EXPECT_GT(video.priority(resume + 4 * kSlot, kSlot), 0);
}

TEST(FrameGenerationContentTest, PanelRateCannotWinEvenOnAnExplicitlyTaggedLayer) {
    auto layer = moving(true, true, kScreen);
    for (uint32_t i = 1; i <= 8; ++i) {
        const auto time = kNow + i * (kSlot - 40'000);
        layer.observe(4 + i, time, kSlot, true, true, kScreen);
        EXPECT_EQ(0, layer.priority(time, kSlot));
        EXPECT_FALSE(layer.bufferedVideo());
    }
}

TEST(FrameGenerationContentTest, RepeatingNinetyOn120KeepsPriorityAcrossBothSingleSlots) {
    FrameGenerationContent game;
    int64_t time = kNow;
    uint64_t frame = 1;
    game.observe(frame, time, kSlot, false, false, kScreen);
    for (int cycle = 0; cycle < 5; ++cycle) {
        for (int slots : {2, 1, 1}) {
            if (slots == 2) {
                game.observe(frame, time + kSlot, kSlot, false, false, kScreen);
                if (cycle >= 2) {
                    EXPECT_GT(game.priority(time + kSlot, kSlot), 0);
                }
            }
            time += slots * kSlot;
            game.observe(++frame, time, kSlot, false, false, kScreen);
            if (cycle >= 2) {
                EXPECT_GT(game.priority(time, kSlot), 0);
            }
        }
    }
    for (int i = 0; i < 6; ++i) {
        time += kSlot;
        game.observe(++frame, time, kSlot, false, false, kScreen);
    }
    EXPECT_EQ(0, game.priority(time, kSlot));
}

TEST(FrameGenerationContentTest, SingleMissInNative120DoesNotClaimTheUid) {
    FrameGenerationContent video;
    int64_t time = kNow;
    for (uint32_t frame = 1; frame <= 30; ++frame) {
        time += (frame == 15 ? 2 : 1) * kSlot;
        video.observe(frame, time, kSlot, true, true, kScreen);
        EXPECT_EQ(0, video.priority(time, kSlot));
        EXPECT_FALSE(video.bufferedVideo());
    }
}

TEST(FrameGenerationContentTest, MissingEveryOtherBufferIsNotEvidenceOfHalfRateMotion) {
    FrameGenerationContent layer;
    for (uint32_t i = 0; i < 8; ++i) {
        const auto time = kNow + 2 * i * kSlot;
        layer.observe(1 + 2 * i, time, kSlot, true, false, kScreen);
        EXPECT_EQ(0, layer.priority(time, kSlot));
    }
}

TEST(FrameGenerationContentTest, SlowVideoStaysActiveThroughItsExpectedNextOriginal) {
    FrameGenerationContent video;
    // The visible-snapshot walk sees each 24 fps buffer five times on a 120 Hz display.
    for (uint32_t i = 0; i <= 15; ++i) {
        video.observe(1 + i / 5, kNow - (15 - i) * kSlot, kSlot, false, true, kScreen);
    }
    EXPECT_GT(video.priority(kNow + 5 * kSlot, kSlot), 0);
    EXPECT_EQ(0, video.priority(kNow + 8 * kSlot, kSlot));
}

TEST(FrameGenerationContentTest, TwiceDeferredQuarterRateVideoSurvivesRefitButNotAPause) {
    constexpr int64_t refit = kSlot + 45'000;
    for (bool tagged : {false, true}) {
        FrameGenerationContent video;
        for (uint32_t i = 0; i <= 4; ++i) {
            video.observe(i + 1, kNow - (4 - i) * 4 * kSlot, kSlot, tagged, !tagged, kScreen);
        }
        // The old buffer is still visible at physical tick 5. The next is released at tick 6,
        // but observe() receives its original nominal tick 4, earlier than the duplicate visit.
        for (uint32_t i = 0; i < 2; ++i) {
            const auto nominal = kNow + i * 4 * kSlot;
            video.observe(5 + i, nominal + 5 * refit, refit, false, false, kScreen);
            EXPECT_TRUE(video.bufferedVideo());
            EXPECT_GT(video.priority(nominal + 6 * refit, refit), 0);
            video.observe(6 + i, nominal + 4 * kSlot, refit, tagged, !tagged, kScreen);
            EXPECT_GT(video.priority(nominal + 6 * refit, refit), 0);
        }
        const auto pause = kNow + 8 * kSlot + 6 * refit + refit / 2;
        EXPECT_EQ(0, video.priority(pause, refit));
        video.observe(7, pause, refit, false, false, kScreen);
        EXPECT_FALSE(video.bufferedVideo());
    }
    FrameGenerationContent game;
    for (uint32_t i = 0; i <= 4; ++i) {
        game.observe(i + 1, kNow - (4 - i) * 4 * kSlot, kSlot, false, false, kScreen);
    }
    EXPECT_EQ(0, game.priority(kNow + 6 * kSlot, kSlot));
}

TEST(FrameGenerationContentTest, AllowsVsyncRefitAndAdjacentSlotLengthsWhileScrolling) {
    auto scroll = moving(false, false, kScreen);
    const auto refit = kSlot + 40'000;
    const auto time = kNow + 3 * kSlot;
    scroll.observe(5, time, refit, false, false, kScreen);
    EXPECT_GT(scroll.priority(time + kSlot, kSlot), 0);
    EXPECT_EQ(0, scroll.priority(time + kSlot, 2 * kSlot));
    scroll.observe(5, time + 2 * kSlot, 2 * kSlot, false, false, kScreen);
    EXPECT_EQ(0, scroll.priority(time + 2 * kSlot, 2 * kSlot));
    scroll.observe(6, time + 4 * kSlot, 2 * kSlot, false, false, kScreen);
    EXPECT_EQ(0, scroll.priority(time + 4 * kSlot, 2 * kSlot));
}

TEST(FrameGenerationContentTest, DiscontinuitiesBreakTheRun) {
    auto restarted = moving(true, true, kScreen);
    restarted.observe(1, kNow + 2 * kSlot, kSlot, true, true, kScreen);
    EXPECT_EQ(0, restarted.priority(kNow + 2 * kSlot, kSlot));
    EXPECT_FALSE(restarted.bufferedVideo());
    auto seek = moving(false, true, kScreen);
    seek.observe(5, kNow + 500'000'000, kSlot, false, true, kScreen);
    EXPECT_EQ(0, seek.priority(kNow + 500'000'000, kSlot));
    auto reversed = moving(true, false, kScreen);
    reversed.observe(5, kNow - kSlot, kSlot, true, false, kScreen);
    EXPECT_EQ(0, reversed.priority(kNow, kSlot));
}

TEST(FrameGenerationContentTest, ScoreCannotWrapAndInvalidGeometryOrTimeCannotWin) {
    auto video = moving(true, true, std::numeric_limits<int64_t>::max());
    EXPECT_GT(video.priority(kNow, kSlot), 0);
    EXPECT_EQ(0, video.priority(kNow - 1, kSlot));
    EXPECT_EQ(0, video.priority(kNow, 0));
    video.observe(4, kNow, kSlot, true, true, -1);
    EXPECT_EQ(0, video.priority(kNow, kSlot));
}

TEST(FrameGenerationContentTest, PerUidChoiceIgnoresInactiveAndBreaksTiesInEitherOrder) {
    FrameGenerationContentChoice first, second;
    EXPECT_FALSE(first.consider(1, 0));
    EXPECT_TRUE(first.consider(27, 100));
    EXPECT_TRUE(first.consider(13, 100));
    EXPECT_FALSE(first.consider(6, 99));
    EXPECT_TRUE(second.consider(13, 100));
    EXPECT_FALSE(second.consider(27, 100));
    EXPECT_EQ(13u, first.sequence);
    EXPECT_EQ(first.sequence, second.sequence);
    EXPECT_TRUE(second.consider(42, 101));
    EXPECT_EQ(42u, second.sequence);
}

} // namespace
} // namespace android::surfaceflinger
