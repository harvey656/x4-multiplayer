#pragma once
#include <cmath>
#include <cstdint>

namespace x4mp {

// Maps local monotonic ms -> server ms. The server stamps snapshots with a wrapping u32 ms clock.
// Lowest-latency packets give the largest (server - local) offset, so we snap up to those
// and let the estimate decay slowly downward to follow clock drift / route changes.
class ClockSync {
public:
    explicit ClockSync(double decay = 0.01) : decay_(decay) {}

    // Returns the unwrapped server time of this stamp.
    double update(uint32_t serverMs, double localMs) {
        constexpr double kWrap = 4294967296.0;
        double s = serverMs;
        if (valid_) s += std::round((localMs + offset_ - s) / kWrap) * kWrap;
        const double sample = s - localMs;
        if (!valid_ || sample > offset_) offset_ = sample;
        else offset_ += (sample - offset_) * decay_;
        valid_ = true;
        return s;
    }
    bool valid() const { return valid_; }
    double serverNow(double localMs) const { return localMs + offset_; }
private:
    double offset_ = 0, decay_;
    bool valid_ = false;
};

}  // namespace x4mp
