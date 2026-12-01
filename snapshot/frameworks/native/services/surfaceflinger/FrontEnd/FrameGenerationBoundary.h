/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <gui/ISurfaceComposer.h>
#include <private/android_filesystem_config.h>
#include <algorithm>

#include "QueuedTransactionState.h"

namespace android::surfaceflinger::frontend {

template <typename PrivilegedTransitionOwner>
bool isFrameGenerationBoundary(const QueuedTransactionState& txn,
                               PrivilegedTransitionOwner&& privilegedTransitionOwner) {
    // Both early wakeup flags and focus commands have already passed SF's permission checks.
    if (txn.flags & (ISurfaceComposer::eEarlyWakeupStart | ISurfaceComposer::eEarlyWakeupEnd)) {
        return true;
    }
    for (const auto& request : txn.inputWindowCommands.getFocusRequests()) {
        if (request.displayId == ui::LogicalDisplayId::DEFAULT.val()) return true;
    }

    bool reparent = false;
    for (const auto& resolved : txn.states) {
        const auto& s = resolved.state;
        if (s.what & layer_state_t::eInputInfoChanged) {
            const auto& w = s.getWindowInfo();
            if (w.displayId == ui::LogicalDisplayId::DEFAULT && w.ownerUid.val() == AID_SYSTEM &&
                w.layoutParamsType == gui::WindowInfo::Type::INPUT_CONSUMER &&
                w.name == "recents_animation_input_consumer") {
                return true;
            }
        }
        // SystemPerformanceHinter writes both fields on the same WM display surface. A
        // single category/strategy/Hz vote (e.g. from a focused window) is not this signal.
        constexpr uint64_t kHint = layer_state_t::eFrameRateCategoryChanged |
                layer_state_t::eFrameRateSelectionStrategyChanged;
        if ((s.what & kHint) == kHint && txn.originUid == AID_SYSTEM &&
            !s.frameRateCategorySmoothSwitchOnly &&
            ((s.frameRateCategory == ANATIVEWINDOW_FRAME_RATE_CATEGORY_HIGH &&
              s.frameRateSelectionStrategy ==
                      ANATIVEWINDOW_FRAME_RATE_SELECTION_STRATEGY_OVERRIDE_CHILDREN) ||
             (s.frameRateCategory == ANATIVEWINDOW_FRAME_RATE_CATEGORY_DEFAULT &&
              s.frameRateSelectionStrategy ==
                      ANATIVEWINDOW_FRAME_RATE_SELECTION_STRATEGY_PROPAGATE))) {
            return true;
        }
        if ((s.what & layer_state_t::eReparent) && resolved.layerId != UNASSIGNED_LAYER_ID) {
            reparent = true;
        }
    }
    // In particular do not check Binder permissions for steady BLAST buffer/geometry updates.
    return (reparent ||
            std::any_of(txn.displays.begin(), txn.displays.end(),
                        [](const DisplayState& s) { return s.what != 0; })) &&
            privilegedTransitionOwner();
}

} // namespace android::surfaceflinger::frontend
