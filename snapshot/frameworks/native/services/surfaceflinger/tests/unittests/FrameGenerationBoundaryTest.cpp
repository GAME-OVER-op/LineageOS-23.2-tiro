/* SPDX-License-Identifier: Apache-2.0 */
#include <gtest/gtest.h>

#include "FrontEnd/FrameGenerationBoundary.h"

namespace android::surfaceflinger::frontend {
namespace {

TEST(FrameGenerationBoundaryTest, PrimaryFocusIncludingClearButNotOtherDisplays) {
    QueuedTransactionState txn{};
    gui::FocusRequest request;
    request.displayId = 4;
    txn.inputWindowCommands.addFocusRequest(request);
    EXPECT_FALSE(isFrameGenerationBoundary(txn, [] { return true; }));
    request.displayId = ui::LogicalDisplayId::DEFAULT.val();
    txn.inputWindowCommands.addFocusRequest(request);
    EXPECT_TRUE(isFrameGenerationBoundary(txn, [] { return false; }));
}

TEST(FrameGenerationBoundaryTest, RecentsRequiresPrimaryWmOwnedInputConsumer) {
    QueuedTransactionState txn{};
    auto& s = txn.states.emplace_back().state;
    s.what = layer_state_t::eInputInfoChanged;
    auto& w = *s.editWindowInfo();
    w.ownerUid = gui::Uid{AID_SYSTEM};
    w.displayId = ui::LogicalDisplayId::DEFAULT;
    w.layoutParamsType = gui::WindowInfo::Type::INPUT_CONSUMER;
    w.name = "recents_animation_input_consumer";
    const auto check = [&] { return isFrameGenerationBoundary(txn, [] { return false; }); };
    EXPECT_TRUE(check());
    w.ownerUid = gui::Uid{10123};
    EXPECT_FALSE(check());
    w.ownerUid = gui::Uid{AID_SYSTEM};
    w.displayId = ui::LogicalDisplayId::INVALID;
    EXPECT_FALSE(check());
    w.displayId = ui::LogicalDisplayId::DEFAULT;
    w.layoutParamsType = gui::WindowInfo::Type::APPLICATION;
    EXPECT_FALSE(check());
}

TEST(FrameGenerationBoundaryTest, PairedWmDisplayHintButNotRegularBlastOrIndividualVotes) {
    QueuedTransactionState txn{};
    txn.originUid = AID_SYSTEM;
    auto& s = txn.states.emplace_back().state;
    s.what = layer_state_t::eBufferChanged | layer_state_t::ePositionChanged |
            layer_state_t::eMatrixChanged | layer_state_t::eCropChanged;
    const auto check = [&] {
        return isFrameGenerationBoundary(txn, [] {
            ADD_FAILURE() << "ordinary layer changes must not query permissions";
            return false;
        });
    };
    EXPECT_FALSE(check());
    s.what |= layer_state_t::eFrameRateCategoryChanged;
    s.frameRateCategory = ANATIVEWINDOW_FRAME_RATE_CATEGORY_HIGH;
    EXPECT_FALSE(check());
    s.what |= layer_state_t::eFrameRateSelectionStrategyChanged;
    s.frameRateSelectionStrategy = ANATIVEWINDOW_FRAME_RATE_SELECTION_STRATEGY_OVERRIDE_CHILDREN;
    EXPECT_TRUE(check());
    s.frameRateCategorySmoothSwitchOnly = true;
    EXPECT_FALSE(check());
    s.frameRateCategorySmoothSwitchOnly = false;
    txn.originUid = 10123;
    EXPECT_FALSE(check());
    txn.originUid = AID_SYSTEM;
    s.frameRateCategory = ANATIVEWINDOW_FRAME_RATE_CATEGORY_DEFAULT;
    EXPECT_FALSE(check());
    s.frameRateSelectionStrategy = ANATIVEWINDOW_FRAME_RATE_SELECTION_STRATEGY_PROPAGATE;
    EXPECT_TRUE(check());
}

TEST(FrameGenerationBoundaryTest, PrivilegedReparentBeyondFirstLayerAndEffectiveDisplayChanges) {
    QueuedTransactionState txn{};
    txn.states.resize(32);
    txn.states.back().state.what = layer_state_t::eReparent;
    txn.states.back().layerId = 55;
    const auto check = [&](bool privileged) {
        return isFrameGenerationBoundary(txn, [=] { return privileged; });
    };
    EXPECT_FALSE(check(false));
    EXPECT_TRUE(check(true));
    txn.states.clear();
    auto& display = txn.displays.emplace_back();
    display.what = 0; // setTransactionState stripped all effective changes
    EXPECT_FALSE(check(true));
    display.what = DisplayState::eDisplayProjectionChanged;
    EXPECT_FALSE(check(false));
    EXPECT_TRUE(check(true));
    txn.displays.clear();
    txn.flags = ISurfaceComposer::eEarlyWakeupStart; // already permission-sanitized
    EXPECT_TRUE(check(false));
    txn.flags = ISurfaceComposer::eEarlyWakeupEnd;
    EXPECT_TRUE(check(false));
}

} // namespace
} // namespace android::surfaceflinger::frontend
