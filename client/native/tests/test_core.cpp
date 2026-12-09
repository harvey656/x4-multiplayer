#include <cassert>
#include <cmath>
#include <cstdio>
#include <thread>
#include "x4mp/clock_sync.hpp"
#include "x4mp/interpolation.hpp"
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

int main() { ring(); codec(); interp(); clockSync(); std::puts("all native tests passed"); }
