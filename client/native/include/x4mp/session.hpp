#pragma once
// Game-thread glue: local sampling at 20 Hz, event draining, per-ship interpolation.
// Net is NetWorker (or a fake in tests); Api is whatever touches the game.
#include <map>
#include "interpolation.hpp"
#include "net_worker.hpp"

namespace x4mp {

struct IGameApi {
    virtual ~IGameApi() = default;
    virtual bool getLocalShip(Transform& out) = 0;   // false if no ship/not in space
    virtual void spawnRemote(uint32_t netId, const Transform& t) = 0;
    virtual void moveRemote(uint32_t netId, const Transform& t) = 0;
    virtual void despawnRemote(uint32_t netId) = 0;
};

template <class Net>
class Session {
public:
    Session(Net& net, IGameApi& api, double sendHz = 20, double delayMs = 100)
        : net_(net), api_(api), sendPeriod_(1000.0 / sendHz), delay_(delayMs) {}

    // Call once per frame. localNowMs: monotonic local clock.
    void tick(double localNowMs) {
        if (net_.state() == NetState::Connected && localNowMs >= nextSend_) {
            nextSend_ += sendPeriod_;
            if (nextSend_ <= localNowMs) nextSend_ = localNowMs + sendPeriod_;   // first send, or stalled frame: re-anchor
            Transform t;
            if (api_.getLocalShip(t)) net_.pushLocalState(t);
        }
        while (auto e = net_.popEvent()) {
            switch (e->type) {
            case InEvent::Spawn:
                if (!bufs_.count(e->netId)) { bufs_.emplace(e->netId, InterpolationBuffer(delay_)); api_.spawnRemote(e->netId, e->tf); }
                [[fallthrough]];
            case InEvent::Update: {
                auto it = bufs_.find(e->netId);
                if (it == bufs_.end()) { it = bufs_.emplace(e->netId, InterpolationBuffer(delay_)).first; api_.spawnRemote(e->netId, e->tf); }
                it->second.push(e->serverMs, e->tf); break;
            }
            case InEvent::Despawn:
                if (bufs_.erase(e->netId)) api_.despawnRemote(e->netId);
                break;
            case InEvent::Rejected: rejected_ = true; break;
            }
        }
        if (net_.clockValid()) {
            const double now = net_.serverNowMs();
            for (auto& [id, b] : bufs_) if (auto s = b.sample(now)) api_.moveRemote(id, *s);
        }
    }
    size_t remoteCount() const { return bufs_.size(); }
    bool rejected() const { return rejected_; }
private:
    Net& net_; IGameApi& api_;
    std::map<uint32_t, InterpolationBuffer> bufs_;
    double sendPeriod_, delay_, nextSend_ = 0;
    bool rejected_ = false;
};

}  // namespace x4mp
