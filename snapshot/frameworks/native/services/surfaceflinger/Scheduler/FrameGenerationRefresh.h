/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <utility>

#include <scheduler/Fps.h>

namespace android::scheduler {

struct FrameGenerationRefreshRate {
    int group;
    Fps physical;
    Fps render;
};

template <typename Modes, typename Describe>
auto findFrameGenerationMode(const Modes& modes, int activeGroup, const FpsRanges& primary,
                             const FpsRanges& appRequest, Describe describe) {
    // Nominal 120 Hz panels can report slightly above 120 (e.g. an 8.28 ms period).
    constexpr Fps kMaxPhysical = 121_Hz;
    auto best = modes.end();
    std::pair<float, float> bestRates{};
    for (auto it = modes.begin(); it != modes.end(); ++it) {
        const auto [group, physical, render] = describe(*it);
        if (group != activeGroup || isStrictlyLess(kMaxPhysical, physical) ||
            !primary.physical.includes(physical) || !primary.render.includes(render) ||
            !appRequest.physical.includes(physical) || !appRequest.render.includes(render)) {
            continue;
        }
        const std::pair rates{physical.getValue(), render.getValue()};
        if (rates > bestRates) {
            bestRates = rates;
            best = it;
        }
    }
    return best;
}

} // namespace android::scheduler
