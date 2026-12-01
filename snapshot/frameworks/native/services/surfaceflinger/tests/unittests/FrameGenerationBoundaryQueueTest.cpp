/* SPDX-License-Identifier: Apache-2.0 */
#include <binder/Binder.h>
#include <gtest/gtest.h>

#include "FrontEnd/TransactionHandler.h"

namespace android::surfaceflinger::frontend {
namespace {

TEST(FrameGenerationBoundaryQueueTest, BoundaryBehindBlockedHeadRetiresIndependentlyOfOtherTokens) {
    TransactionHandler handler;
    const auto wm = sp<BBinder>::make();
    const auto other = sp<BBinder>::make();
    const auto enqueue = [&](const sp<IBinder>& token, uint64_t id, bool boundary) {
        QueuedTransactionState txn{};
        txn.id = id;
        txn.applyToken = token;
        if (boundary) {
            gui::FocusRequest focus;
            focus.displayId = ui::LogicalDisplayId::DEFAULT.val();
            txn.inputWindowCommands.addFocusRequest(focus);
        }
        handler.queueTransaction(std::move(txn));
    };
    using Ready = TransactionHandler::TransactionReadiness;
    bool releaseWm = false;
    handler.addTransactionReadyFilter([&](const auto& state) {
        switch (state.transaction->id) {
            case 1:
                return releaseWm ? Ready::Ready : Ready::NotReady;
            case 3:
                return Ready::NotReadyUnsignaled;
            case 4:
                return Ready::NotReady;
            default:
                return Ready::Ready;
        }
    });

    enqueue(other, 4, false);
    enqueue(wm, 1, false);
    EXPECT_FALSE(handler.hasPendingFrameGenerationBoundary());
    enqueue(wm, 2, true);
    enqueue(wm, 3, true);
    EXPECT_TRUE(handler.hasPendingFrameGenerationBoundary()); // before collect
    handler.collectTransactions();
    EXPECT_TRUE(handler.flushTransactions().empty()); // neither visible head is a boundary
    EXPECT_TRUE(handler.hasPendingFrameGenerationBoundary());

    releaseWm = true;
    const auto first = handler.flushTransactions();
    ASSERT_EQ(2u, first.size());
    EXPECT_EQ(1u, first.front().id);
    EXPECT_EQ(2u, first.back().id);
    EXPECT_TRUE(handler.hasPendingFrameGenerationBoundary());
    const auto last = handler.flushTransactions(); // unsignaled single-transaction shortcut
    ASSERT_EQ(1u, last.size());
    EXPECT_EQ(3u, last.front().id);
    EXPECT_FALSE(handler.hasPendingFrameGenerationBoundary());
    EXPECT_TRUE(handler.hasPendingTransactions()); // unrelated stalled FIFO cannot keep FG off
}

} // namespace
} // namespace android::surfaceflinger::frontend
