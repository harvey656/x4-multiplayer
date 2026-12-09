#include "x4mp_plugin.h"
#include <cstring>
#include <deque>
#include <memory>
#include "x4mp/session.hpp"

using namespace x4mp;

namespace {
struct OpApi : IGameApi {
    Transform local{}; bool fresh = false;
    std::deque<X4MPOp> ops;
    static void fill(X4MPOp& o, int type, uint32_t id, const Transform& t) {
        o.type = type; o.net_id = id;
        std::memcpy(o.t, t.pos.data(), 12); std::memcpy(o.t + 3, t.rot.data(), 16);
        std::memcpy(o.t + 7, t.vel.data(), 12); std::memcpy(o.t + 10, t.angVel.data(), 12);
    }
    bool getLocalShip(Transform& out) override { if (!fresh) return false; out = local; return true; }
    void spawnRemote(uint32_t id, const Transform& t) override { X4MPOp o{}; fill(o, X4MP_OP_SPAWN, id, t); ops.push_back(o); }
    void moveRemote(uint32_t id, const Transform& t) override {
        // Coalesce: only the newest MOVE per ship matters if the game thread is behind.
        for (auto& p : ops) if (p.type == X4MP_OP_MOVE && p.net_id == id) { fill(p, X4MP_OP_MOVE, id, t); return; }
        X4MPOp o{}; fill(o, X4MP_OP_MOVE, id, t); ops.push_back(o);
    }
    void despawnRemote(uint32_t id) override {
        std::erase_if(ops, [&](const X4MPOp& p) { return p.net_id == id && p.type == X4MP_OP_MOVE; });
        X4MPOp o{}; o.type = X4MP_OP_DESPAWN; o.net_id = id; ops.push_back(o);
    }
};

struct Ctx {
    OpApi api; NetWorker net; Session<NetWorker> sess;
    Ctx(const char* h, int p, uint32_t s, float v) : net(h, static_cast<uint16_t>(p), s, v), sess(net, api) {}
};
std::unique_ptr<Ctx> g;
}  // namespace

extern "C" {
int x4mp_abi_version(void) { return 1; }

int x4mp_connect(const char* ip, int port, uint32_t sector, float max_speed) {
    if (g || !ip || port <= 0 || port > 65535) return 0;
    g = std::make_unique<Ctx>(ip, port, sector, max_speed);
    if (!g->net.start()) { g.reset(); return 0; }
    return 1;
}
void x4mp_disconnect(void) { g.reset(); }  // ~NetWorker stops the thread and sends LEAVE
int x4mp_state(void) { return g ? static_cast<int>(g->net.state()) : X4MP_ST_IDLE; }
uint32_t x4mp_local_net_id(void) { return g ? g->net.localNetId() : 0; }

void x4mp_submit_local(const float t[13]) {
    if (!g || !t) return;
    Transform& l = g->api.local;
    std::memcpy(l.pos.data(), t, 12); std::memcpy(l.rot.data(), t + 3, 16);
    std::memcpy(l.vel.data(), t + 7, 12); std::memcpy(l.angVel.data(), t + 10, 12);
    g->api.fresh = true;
}
void x4mp_update(void) { if (g) g->sess.tick(NetWorker::nowMs()); }
int x4mp_next_op(X4MPOp* out) {
    if (!g || !out || g->api.ops.empty()) return 0;
    *out = g->api.ops.front(); g->api.ops.pop_front(); return 1;
}
}
