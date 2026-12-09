#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
#include "x4mp/clock_sync.hpp"
#include "x4mp/interpolation.hpp"
#include "x4mp/session.hpp"
#include "x4mp/spsc_ring.hpp"

using namespace x4mp;
static bool near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }

static void ring() {
    SpscRing<int, 1024> r;
    constexpr int N = 200000;
    std::thread prod([&] { for (int i = 0; i < N;) if (r.push(i)) ++i; });
    int expect = 0;
    while (expect < N) if (auto v = r.pop()) { assert(*v == expect); ++expect; }
    prod.join();
    assert(!r.pop());
    SpscRing<int, 2> small;
    assert(small.push(1) && small.push(2) && !small.push(3));
}

static void codec() {
    Transform t; t.pos = {1, 2, 3}; t.rot = {0, 0, 0.6f, 0.8f}; t.vel = {4, 5, 6}; t.angVel = {7, 8, 9};
    auto b = encodeState(42, t);
    assert(b.size() == 1 + 4 + kTransformBytes);
    Transform u; assert(readTransform(b.data(), b.size(), 5, u));
    assert(u.pos == t.pos && u.rot == t.rot && u.vel == t.vel && u.angVel == t.angVel);

    // Hand-built snapshot as the Rust server emits it.
    std::vector<uint8_t> s{kSnapshot}; detail::put<uint32_t>(s, 1234); s.push_back(1);
    detail::put<uint32_t>(s, 9); writeTransform(s, t);
    auto snap = decodeSnapshot(s.data(), s.size());
    assert(snap && snap->serverMs == 1234 && snap->entries[0].netId == 9);
    assert(!decodeSnapshot(s.data(), s.size() - 1));  // truncated
    auto h = encodeHello(7, 500.f); assert(h.size() == 10 && h[1] == kProtocolVersion);
}

static void interp() {
    Transform a, b; a.pos = {0, 0, 0}; b.pos = {100, 0, 0}; a.vel = b.vel = {2000, 0, 0};  // 100m in 50ms
    b.rot = {0, 0, std::sin(0.5f), std::cos(0.5f)};  // 1 rad about z
    InterpolationBuffer buf(100.0);
    assert(!buf.sample(0));
    buf.push(1000, a); buf.push(1050, b);
    buf.push(1020, a);  // reordered, dropped
    auto m = buf.sample(1125);  // render time 1025 -> halfway
    assert(m && near(m->pos[0], 50.f, 0.5f));
    assert(near(m->rot[2], std::sin(0.25f)) && near(m->rot[3], std::cos(0.25f)));
    auto e = buf.sample(1250);  // render 1150: 100 ms past newest -> extrapolate 0.1s
    assert(e && near(e->pos[0], 100.f + 200.f, 0.01f));
    auto cap = buf.sample(10000);  // capped at 250 ms
    assert(near(cap->pos[0], 100.f + 500.f, 0.01f));
    auto before = InterpolationBuffer(100).sample(5);
    assert(!before);
    // slerp shortest arc: q and -q are the same rotation
    auto r = slerp({0, 0, 0, 1}, {0, 0, 0, -1}, 0.5f);
    assert(near(std::fabs(r[3]), 1.f));
}

static void clockSync() {
    ClockSync c;
    double u = c.update(1000, 5000);                 // offset -4000
    assert(u == 1000 && near(c.serverNow(5000), 1000, 1e-6f));
    c.update(1100, 5200);                            // delayed packet: sample -4100 < est, barely moves
    assert(c.serverNow(5200) > 1190);
    c.update(1300, 5200);                            // fast packet: snap up
    assert(near(c.serverNow(5200), 1300, 1e-6f));
    ClockSync w; w.update(4294967290u, 100);         // u32 wrap
    double after = w.update(10, 120);                // server clock wrapped
    assert(after > 4294967296.0 && near(float(after - 4294967296.0), 10.f));
}

struct FakeNet {
    NetState st = NetState::Connected; bool clk = true; double now = 0;
    std::deque<InEvent> in; std::vector<Transform> sent;
    NetState state() const { return st; }
    bool pushLocalState(const Transform& t) { sent.push_back(t); return true; }
    std::optional<InEvent> popEvent() { if (in.empty()) return std::nullopt; auto e = in.front(); in.pop_front(); return e; }
    bool clockValid() const { return clk; }
    double serverNowMs() const { return now; }
};
struct RecApi : IGameApi {
    std::vector<std::string> log; Transform moved{};
    bool getLocalShip(Transform& t) override { t.pos = {1, 2, 3}; return true; }
    void spawnRemote(uint32_t id, const Transform&) override { log.push_back("spawn" + std::to_string(id)); }
    void moveRemote(uint32_t, const Transform& t) override { log.push_back("move"); moved = t; }
    void despawnRemote(uint32_t id) override { log.push_back("despawn" + std::to_string(id)); }
};

static void session() {
    FakeNet n; RecApi a; Session<FakeNet> s(n, a);
    InEvent e; e.type = InEvent::Spawn; e.netId = 5; e.serverMs = 1000; e.tf.pos = {0, 0, 0}; e.tf.vel = {1000, 0, 0};
    n.in.push_back(e);
    e.type = InEvent::Update; e.serverMs = 1050; e.tf.pos = {50, 0, 0}; n.in.push_back(e);
    n.now = 1125;  // render time 1025
    s.tick(100);
    assert(n.sent.size() == 1 && n.sent[0].pos[0] == 1.f);
    assert(a.log.size() == 2 && a.log[0] == "spawn5" && a.log[1] == "move" && near(a.moved.pos[0], 25.f, 0.5f));
    s.tick(110); assert(n.sent.size() == 1);   // rate limited to 20 Hz
    s.tick(160); assert(n.sent.size() == 2);
    n.clk = false; a.log.clear(); s.tick(300); assert(a.log.empty());  // no moves before clock sync
    n.clk = true;
    InEvent d; d.type = InEvent::Despawn; d.netId = 5; n.in.push_back(d); n.in.push_back(d);
    s.tick(400); assert(s.remoteCount() == 0 && a.log.back() == "despawn5");
    int cnt = 0; for (auto& l : a.log) cnt += l == "despawn5"; assert(cnt == 1);
    FakeNet n2; RecApi a2; Session<FakeNet> s2(n2, a2);   // update for unseen id spawns lazily
    InEvent u; u.type = InEvent::Update; u.netId = 9; u.serverMs = 1; n2.in.push_back(u); s2.tick(0);
    assert(a2.log[0] == "spawn9");
}

int main() { session(); ring(); codec(); interp(); clockSync(); std::puts("all native tests passed"); }
