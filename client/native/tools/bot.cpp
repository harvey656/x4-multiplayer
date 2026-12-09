// Headless test client: flies a circle (radius R, speed V) in a sector and reports what it sees.
// usage: x4mp_bot <host> <port> <sector> <seconds> [radius=0 -> stationary] [speed=200]
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <thread>
#include "x4mp/interpolation.hpp"
#include "x4mp/net_worker.hpp"

using namespace x4mp;

int main(int argc, char** argv) {
    if (argc < 5) { std::fprintf(stderr, "usage: %s host port sector seconds [radius] [speed]\n", argv[0]); return 2; }
    const float R = argc > 5 ? std::atof(argv[5]) : 0.f, V = argc > 6 ? std::atof(argv[6]) : 200.f;
    const double secs = std::atof(argv[4]);
    NetWorker net(argv[1], static_cast<uint16_t>(std::atoi(argv[2])), std::atoi(argv[3]), 500.f);
    if (!net.start()) return 1;

    std::map<uint32_t, InterpolationBuffer> remotes;
    std::map<uint32_t, Transform> lastSeen;
    int updates = 0, spawns = 0, despawns = 0;
    const double t0 = NetWorker::nowMs();
    double nextSend = 0;

    while (NetWorker::nowMs() - t0 < secs * 1000) {
        const double t = NetWorker::nowMs(), el = (t - t0) / 1000.0;
        if (net.state() == NetState::Rejected || net.state() == NetState::Failed) { std::puts("FAIL rejected/failed"); return 1; }
        if (t >= nextSend && net.state() == NetState::Connected) {   // 20 Hz
            nextSend = t + 50;
            Transform tf;
            if (R > 0) {
                const float w = V / R, a = static_cast<float>(w * el);
                tf.pos = {R * std::cos(a), 0, R * std::sin(a)};
                tf.vel = {-V * std::sin(a), 0, V * std::cos(a)};
            }
            net.pushLocalState(tf);
        }
        while (auto e = net.popEvent()) {
            switch (e->type) {
            case InEvent::Spawn: ++spawns; [[fallthrough]];
            case InEvent::Update: ++updates; remotes[e->netId].push(e->serverMs, e->tf); break;
            case InEvent::Despawn: ++despawns; remotes.erase(e->netId); break;
            default: break;
            }
        }
        if (net.clockValid())
            for (auto& [id, b] : remotes) if (auto s = b.sample(net.serverNowMs())) lastSeen[id] = *s;
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
    }
    net.stop();
    std::printf("BOT id=%u spawns=%d updates=%d despawns=%d\n", net.localNetId(), spawns, updates, despawns);
    for (auto& [id, s] : lastSeen)
        std::printf("REMOTE id=%u radius=%.1f y=%.2f\n", id, std::hypot(s.pos[0], s.pos[2]), s.pos[1]);
    return 0;
}
