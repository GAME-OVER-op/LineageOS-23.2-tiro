/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>
#include "FrameGenerationCadence.h"
#include "FrameGenerationContent.h"
#include "FrameGenerationPair.h"

namespace android::surfaceflinger {
TEST(FrameGenerationPairTest, StableCodecPhaseIsNotASeekOrAnUnreadyBuffer) {
    constexpr int64_t slot = 1'000'000'000, period = 8'280'000;
    EXPECT_EQ(FrameGenerationEvent::UsablePair,
              readyPairTime(false, true, slot - 16'624'382, slot - 96'139, slot, period));
    EXPECT_EQ(FrameGenerationEvent::DesiredWindow,
              readyPairTime(false, false, slot - 16'624'382, slot, slot, period));
    EXPECT_NE(FrameGenerationEvent::UsablePair,
              readyPairTime(false, true, slot - 100'000'000, slot, slot, period));
    EXPECT_NE(FrameGenerationEvent::UsablePair,
              readyPairTime(false, true, slot + period * 3, slot, slot, period));
    EXPECT_NE(FrameGenerationEvent::UsablePair,
              readyPairTime(false, true, slot - period * 2, 0, slot, period));
    EXPECT_NE(FrameGenerationEvent::UsablePair,
              readyPairTime(false, true, slot - period * 2, slot + period, slot, period));
}
using Event = FrameGenerationEvent;
constexpr FrameGenerationPairId kAB{{7, 17, 81}, {7, 18, 82}, 123};
constexpr int64_t kTick = 8'300'000;

TEST(FrameGenerationPairTest, LateGpuOnSecondTickRedrawsSameMidpointForUiCommit) {
    int producerFence{}, firstRead{}, secondRead{};
    FrameGenerationPhase<const int*> phase;
    auto decide = [&](Event head, const int* queued, bool ready, int tick, bool held, bool missed) {
        return phase.decide(kAB, queued, true, ready, tick * kTick, kTick, head, held, missed);
    };
    EXPECT_EQ(Event::IncomingFence, decide(Event::ReadyHead, &producerFence, false, 4, false, false));
    EXPECT_EQ(Event::DisplayMissed, decide(Event::PendingHead, &producerFence, true, 4, false, true));
    ASSERT_EQ(Event::UsablePair, decide(Event::ReadyHead, &producerFence, true, 4, false, false));
    // Actual submission at 4T publishes its completion fence into B. An unrelated UI commit
    // requires composition at 5T even when B did not pass the platform's CPU-ready filter.
    phase.recordSubmission(kAB, 4 * kTick, 6 * kTick, .5f, &firstRead, false);
    // UI has its own ready transaction and a higher content score. SF still selects the video
    // layer for this composition only while its captured phase is active.
    const FrameGenerationPhase<const int*> ui;
    EXPECT_GT(phase.selectionRank(kAB, 5 * kTick, kTick, 40),
              ui.selectionRank({}, 5 * kTick, kTick, 100));
    EXPECT_LT(phase.selectionRank(kAB, 6 * kTick, kTick, 40),
              ui.selectionRank({}, 6 * kTick, kTick, 100));
    for (auto head : {Event::ReadyHead, Event::PendingHead}) {
        for (bool missed : {false, true}) {
            const auto expected = head == Event::PendingHead && !missed ? Event::UsablePair
                                                                        : Event::PhaseRedraw;
            EXPECT_EQ(expected, decide(head, &firstRead, false, 5, true, missed));
            EXPECT_EQ(expected, decide(head, &firstRead, true, 5, true, missed));
        }
    }
    phase.recordSubmission(kAB, 5 * kTick, 7 * kTick, .75f, &secondRead, true);
    EXPECT_EQ(5 * kTick, phase.at);
    EXPECT_EQ(6 * kTick, phase.until);
    EXPECT_EQ(.5f, phase.fraction);
    EXPECT_EQ(&secondRead, phase.readFence);
    for (int tick : {6, 7}) {
        for (auto head : {Event::ReadyHead, Event::PendingHead}) {
            EXPECT_EQ(Event::PhaseAlreadyUsed, decide(head, &secondRead, false, tick, true, false));
            EXPECT_EQ(Event::PhaseAlreadyUsed, decide(head, &secondRead, true, tick, true, false));
        }
    }
}

TEST(FrameGenerationPairTest, OnlyPreviouslySubmittedPairAndOwnReadFenceCanContinue) {
    int read{}, foreign{};
    FrameGenerationPhase<const int*> phase{kAB, 4 * kTick, 6 * kTick, .5f, &read};
    auto accepted = [&](FrameGenerationPairId id, const int* queued, bool originalReady,
                        bool nextReady) {
        const auto result = phase.decide(id, queued, originalReady, nextReady, 5 * kTick, kTick,
                                         Event::PendingHead, false, false);
        return result == Event::UsablePair || result == Event::PhaseRedraw;
    };
    EXPECT_FALSE(accepted(kAB, &read, false, true));
    for (bool ready : {false, true}) {
        EXPECT_TRUE(accepted(kAB, &read, true, ready));
        EXPECT_FALSE(accepted(kAB, &foreign, true, ready));
        EXPECT_FALSE(accepted(kAB, nullptr, true, ready));
        for (auto change : {+[](FrameGenerationPairId& p) { ++p.original.producer; },
                            +[](FrameGenerationPairId& p) { ++p.original.frame; },
                            +[](FrameGenerationPairId& p) { ++p.original.buffer; },
                            +[](FrameGenerationPairId& p) { ++p.next.producer; },
                            +[](FrameGenerationPairId& p) { ++p.next.frame; },
                            +[](FrameGenerationPairId& p) { ++p.next.buffer; },
                            +[](FrameGenerationPairId& p) { ++p.transaction; }}) {
            auto id = kAB;
            change(id);
            EXPECT_FALSE(accepted(id, &read, true, ready));
            EXPECT_EQ(nullptr, phase.orderedReadFor(id, &read));
        }
    }
    phase.pair.original = {}; // Only next was captured.
    EXPECT_FALSE(accepted(kAB, &read, true, false));
    phase = {};
    EXPECT_EQ(Event::AlreadyDeferred, phase.decide(kAB, &read, true, true, 5 * kTick, kTick,
                                                   Event::PendingHead, true, false));
}

TEST(FrameGenerationPairTest, EachFutureSlotCanAdvanceOnExactlyThePreviousRead) {
    constexpr int64_t last = 1'000'000'000, due = last + 5 * kTick;
    int reads[5]{}; // First the producer acquire, then four distinct GPU completions.
    FrameGenerationCadence cadence;
    for (int i = 0; i <= 4; ++i) cadence.observe(static_cast<uint64_t>(i + 1), last - (4 - i) * 5 * kTick, kTick);
    FrameGenerationPhase<const int*> phase;
    for (int step = 1; step < 5; ++step) {
        const auto now = last + step * kTick;
        auto decide = [&](const int* fence, Event stage, bool signaled) {
            return phase.decide(kAB, fence, true, signaled, now, kTick, stage, false, false);
        };
        if (step > 1) {
            EXPECT_EQ(&reads[step - 1], phase.orderedReadFor(kAB, &reads[step - 1]));
            EXPECT_EQ(Event::IncomingFence, decide(&reads[step - 2], Event::PendingHead, true));
            EXPECT_EQ(Event::PhaseAlreadyUsed, decide(&reads[step - 1], Event::ReadyHead, true));
        }
        EXPECT_EQ(Event::UsablePair, decide(&reads[step - 1], Event::PendingHead, step == 1));
        const auto [fraction, repeat] = phase.nextPhase(cadence.fraction(now, due, kTick, 120));
        EXPECT_FLOAT_EQ(static_cast<float>(step) / 5.f, fraction);
        EXPECT_FALSE(repeat);
        phase.recordSubmission(kAB, now, due, fraction, &reads[step], repeat);
        for (float stale : {0.f, fraction / 2.f, fraction, 1.f}) {
            EXPECT_EQ(std::make_pair(fraction, true), phase.nextPhase(stale));
        }
        EXPECT_EQ(Event::PhaseAlreadyUsed, decide(&reads[step], Event::PendingHead, true));
    }
    // No fifth phase or second deferral when the original reaches its slot.
    for (auto stage : {Event::PendingHead, Event::ReadyHead}) {
        EXPECT_EQ(Event::PhaseAlreadyUsed, phase.decide(kAB, &reads[4], true, true, due, kTick,
                                                        stage, false, false));
    }
}

TEST(FrameGenerationPairTest, NinetyOn120GetsThirtyUniqueOpportunitiesAfterSourceSelection) {
    FrameGenerationCadence cadence;
    FrameGenerationContent game;
    constexpr int64_t tick = 8'333'333;
    int64_t t = 1'000'000'000;
    int inserted = 0;
    for (uint64_t i = 0; i < 102; ++i) {
        cadence.observe(i + 1, t, tick);
        game.observe(i + 1, t, tick, false, false, 1116 * 2480);
        const auto end = t + (i % 3 == 0 ? 2 : 1) * tick;
        if (i >= 12 && t + tick < end && game.priority(t + tick, tick) > 0 &&
            cadence.fraction(t + tick, end, tick, 120) > 0) ++inserted;
        t = end;
    }
    EXPECT_EQ(30, inserted);
}

TEST(FrameGenerationPairTest, AdvancingUsesOrderedInputAndFallbackRetainsBothDependencies) {
    struct Read {
        unsigned work;
        bool isValid() const { return work != 0; }
    } first{1}, advance{}, fallback{4}, merged{}, invalid{};
    const Read* queued = &first;
    FrameGenerationPhase<const Read*> phase{kAB, kTick, 5 * kTick, .2f, queued};
    auto merge = [&](const Read* completion, const Read*& previous) {
        merged.work = completion->work | previous->work;
        previous = &merged;
    };
    auto ordered = phase.orderedReadFor(kAB, queued);
    ASSERT_EQ(&first, ordered);
    const auto [fraction, repeat] = phase.nextPhase(.4f);
    ASSERT_FALSE(repeat);
    advance.work = ordered->work | 2u; // GPU waited on first before sampling the same B.
    ASSERT_TRUE(publishFrameGenerationRead(queued, static_cast<const Read*>(&advance), true, merge));
    EXPECT_EQ(&advance, queued);
    phase.recordSubmission(kAB, 2 * kTick, 5 * kTick, fraction, queued, repeat);
    EXPECT_EQ(nullptr, phase.orderedReadFor(kAB, &first));
    EXPECT_EQ(queued, phase.orderedReadFor(kAB, queued));
    // The next advance falls back without importing B. Keep the independent completion
    // as well as both previous reads; neither a missing nor invalid fence can erase them.
    ASSERT_FALSE(phase.nextPhase(.6f).second);
    ASSERT_TRUE(publishFrameGenerationRead(queued, static_cast<const Read*>(&fallback), false, merge));
    EXPECT_EQ(7u, queued->work);
    EXPECT_EQ(nullptr, phase.orderedReadFor(kAB, queued)); // merged fallback is not a read token
    for (const Read* noRead : {static_cast<const Read*>(&invalid), static_cast<const Read*>(nullptr)}) {
        EXPECT_FALSE(publishFrameGenerationRead(queued, noRead, false, merge));
        EXPECT_EQ(7u, queued->work);
    }
}

TEST(FrameGenerationPairTest, LateOnlyThirtyUsesBothHeldTicksAt120ButJustOnePhaseAt60) {
    constexpr int64_t due = 1'000'000'000;
    for (int cap : {60, 120}) {
        FrameGenerationCadence cadence;
        for (int i = 0; i < 5; ++i) cadence.observe(static_cast<uint64_t>(i + 1), due - (5 - i) * 4 * kTick, kTick);
        FrameGenerationPhase<const int*> phase;
        int producer{}, first{}, second{};
        ASSERT_EQ(Event::UsablePair, phase.decide(kAB, &producer, true, true, due, kTick,
                                                  Event::ReadyHead, false, false));
        const auto hold = cadence.deferredTicks(due, kTick, cap, true) * kTick;
        ASSERT_EQ(2 * kTick, hold);
        // The slow-source budget holds the same midpoint without an explicit vote.
        EXPECT_EQ(hold, cadence.deferredTicks(due, kTick, cap, false) * kTick);
        phase.recordSubmission(kAB, due, due + hold, .5f, &first, false);
        const auto now = due + kTick;
        const auto decision = phase.decide(kAB, &first, true, false, now, kTick,
                                           Event::PendingHead, true, false);
        ASSERT_EQ(Event::UsablePair, decision);
        const auto [fraction, repeat] = phase.nextPhase(cadence.heldFraction(now, due, due + hold,
                                                                            kTick, cap));
        EXPECT_FLOAT_EQ(cap == 120 ? .75f : .5f, fraction);
        EXPECT_EQ(cap == 60, repeat);
        phase.recordSubmission(kAB, now, due + hold + kTick, fraction, &second, repeat);
        EXPECT_EQ(due + hold, phase.until);
        EXPECT_EQ(Event::PhaseAlreadyUsed, phase.decide(kAB, &second, true, true, due + hold, kTick,
                                                        Event::ReadyHead, true, false));
    }
}

TEST(FrameGenerationPairTest, TikTokYv12MidpointDoesNotLoseToFullSizeUiDuringBoundedHold) {
    constexpr int64_t tick = 8'280'000, screen = 1116 * 2480, start = 1'000'000'000;
    FrameGenerationCadence cadence;
    FrameGenerationContent ui, video;
    for (unsigned i = 0; i <= 20; ++i) {
        const auto t = start + i * tick;
        ui.observe(1 + i / 2, t, tick, false, false, screen);
        video.observe(1 + i / 4, t, tick, false, true, screen);
        cadence.observe(1 + i / 4, t, tick);
    }
    const auto due = start + 24 * tick;
    ui.observe(12, due - 2 * tick, tick, false, false, screen);
    EXPECT_GT(video.priority(due, tick), ui.priority(due, tick));
    EXPECT_EQ(2, cadence.deferredTicks(due, tick, 120, video.bufferedVideo()));
    int read{};
    FrameGenerationPhase<const int*> phase{kAB, due, due + 2 * tick, .5f, &read};
    video.observe(6, due + tick, tick, false, true, screen);
    EXPECT_GT(video.priority(due + tick, tick), 0);
    EXPECT_EQ(Event::UsablePair, phase.decide(kAB, &read, true, false, due + tick, tick,
                                              Event::PendingHead, true, false));
    EXPECT_EQ(std::make_pair(.75f, false),
              phase.nextPhase(cadence.heldFraction(due + tick, due, due + 2 * tick, tick, 120)));
    cadence.observe(7, due, tick); // nominal slot of original, released on due + 2 ticks
    EXPECT_EQ(2, cadence.deferredTicks(due + 4 * tick, tick, 120, true));
}
} // namespace android::surfaceflinger
