/* SPDX-License-Identifier: Apache-2.0 */
#pragma once

#include <cstdint>

namespace android::adpf::impl {

// Conservative hysteresis: full reserve on entry or a tight deadline, half
// reserve only after sustained GPU slack. CPU timings do not enter this policy.
class FrameGenerationGpuPolicy {
public:
    void observe(int64_t period, int64_t slack) {
        if (period <= 0 || slack < period / 4) {
            mComfortable = 0;
        } else if (slack >= period * 2 / 5 && mComfortable < kComfortableFrames) {
            ++mComfortable;
        } else if (slack < period * 2 / 5 && mComfortable < kComfortableFrames) {
            mComfortable = 0;
        }
    }

    bool needsFullReserve() const { return mComfortable < kComfortableFrames; }
    void reset() { mComfortable = 0; }

private:
    static constexpr int kComfortableFrames = 16;
    int mComfortable = 0;
};

} // namespace android::adpf::impl
