#pragma once
#include <algorithm>
#include <cmath>
#include <deque>
#include <optional>
#include "protocol.hpp"

namespace x4mp {

inline std::array<float, 4> nlerpNormalize(std::array<float, 4> q) {
    float n = std::sqrt(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]);
    if (n < 1e-8f) return {0, 0, 0, 1};
    for (float& v : q) v /= n;
    return q;
}

inline std::array<float, 4> slerp(std::array<float, 4> a, std::array<float, 4> b, float t) {
    float dot = a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3];
    if (dot < 0) { for (float& v : b) v = -v; dot = -dot; }  // shortest arc
    if (dot > 0.9995f) {                                      // nearly parallel
        std::array<float, 4> r;
        for (int i = 0; i < 4; ++i) r[i] = a[i] + (b[i] - a[i]) * t;
        return nlerpNormalize(r);
    }
    const float th = std::acos(dot), s = std::sin(th);
    const float wa = std::sin((1 - t) * th) / s, wb = std::sin(t * th) / s;
    std::array<float, 4> r;
    for (int i = 0; i < 4; ++i) r[i] = wa * a[i] + wb * b[i];
    return r;
}

// Cubic Hermite using snapshot velocities as tangents (dt in seconds).
inline std::array<float, 3> hermite(const Transform& a, const Transform& b, float t, float dt) {
    const float t2 = t*t, t3 = t2*t;
    const float h00 = 2*t3 - 3*t2 + 1, h10 = t3 - 2*t2 + t, h01 = -2*t3 + 3*t2, h11 = t3 - t2;
    std::array<float, 3> r;
    for (int i = 0; i < 3; ++i)
        r[i] = h00*a.pos[i] + h10*dt*a.vel[i] + h01*b.pos[i] + h11*dt*b.vel[i];
    return r;
}

// Per-remote-entity jitter buffer. Rendering happens `delayMs` behind the newest
// snapshot so there are normally two samples bracketing the render time.
// Times are the server clock (ms); the caller maps local->server time.
class InterpolationBuffer {
public:
    explicit InterpolationBuffer(double delayMs = 100.0, double maxExtrapMs = 250.0)
        : delay_(delayMs), maxExtrap_(maxExtrapMs) {}

    void push(double serverMs, const Transform& t) {
        if (!samples_.empty() && serverMs <= samples_.back().t) return;  // drop reordered
        samples_.push_back({serverMs, t});
        while (samples_.size() > 32) samples_.pop_front();
    }

    // serverNowMs: estimated current server time.
    std::optional<Transform> sample(double serverNowMs) {
        if (samples_.empty()) return std::nullopt;
        const double rt = serverNowMs - delay_;
        while (samples_.size() > 2 && samples_[1].t <= rt) samples_.pop_front();
        const auto& a = samples_.front();
        if (samples_.size() == 1 || rt <= a.t) return a.tf;
        const auto& b = samples_[1];
        if (rt <= b.t) {
            const double span = b.t - a.t;
            const float t = static_cast<float>((rt - a.t) / span);
            Transform r = b.tf;
            r.pos = hermite(a.tf, b.tf, t, static_cast<float>(span / 1000.0));
            r.rot = slerp(a.tf.rot, b.tf.rot, t);
            for (int i = 0; i < 3; ++i) r.vel[i] = a.tf.vel[i] + (b.tf.vel[i] - a.tf.vel[i]) * t;
            return r;
        }
        // Starved: dead-reckon from the newest sample, bounded.
        const double ex = std::min(rt - b.t, maxExtrap_) / 1000.0;
        Transform r = b.tf;
        for (int i = 0; i < 3; ++i) r.pos[i] += b.tf.vel[i] * static_cast<float>(ex);
        return r;
    }

    bool empty() const { return samples_.empty(); }

private:
    struct S { double t; Transform tf; };
    std::deque<S> samples_;
    double delay_, maxExtrap_;
};

}  // namespace x4mp
