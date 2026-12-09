#pragma once
// Network I/O thread. The game thread never touches a socket: it pushes local transforms into
// `outbound` and drains `inbound` once per frame (SPSC each way).
#include <atomic>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>
#include "clock_sync.hpp"
#include "protocol.hpp"
#include "spsc_ring.hpp"

#ifdef _WIN32
  #include <winsock2.h>
  #include <ws2tcpip.h>
  using sock_t = SOCKET;
  static const sock_t kBadSock = INVALID_SOCKET;
  inline void closeSock(sock_t s) { closesocket(s); }
#else
  #include <arpa/inet.h>
  #include <netinet/in.h>
  #include <poll.h>
  #include <sys/socket.h>
  #include <unistd.h>
  using sock_t = int;
  static const sock_t kBadSock = -1;
  inline void closeSock(sock_t s) { ::close(s); }
#endif

namespace x4mp {

struct InEvent {
    enum Type : uint8_t { Spawn, Update, Despawn, Rejected } type{};
    uint32_t netId = 0;
    double serverMs = 0;  // unwrapped server time of the sample
    Transform tf{};
};

enum class NetState : int { Idle, Connecting, Connected, Rejected, Failed };

class NetWorker {
public:
    NetWorker(std::string host, uint16_t port, uint32_t sector, float maxSpeed)
        : host_(std::move(host)), port_(port), sector_(sector), maxSpeed_(maxSpeed) {}
    ~NetWorker() { stop(); }

    bool start() {
        if (running_.exchange(true)) return false;
        th_ = std::thread([this] { run(); });
        return true;
    }
    void stop() {
        if (!running_.exchange(false)) return;
        if (th_.joinable()) th_.join();
    }

    // Game thread API ------------------------------------------------------------------
    bool pushLocalState(const Transform& t) { return outbound_.push(t); }
    std::optional<InEvent> popEvent() { return inbound_.pop(); }
    NetState state() const { return state_.load(); }
    uint32_t localNetId() const { return netId_.load(); }
    // Estimated server clock; call from the game thread each frame for interpolation.
    double serverNowMs() const { return nowMs() + offset_.load(std::memory_order_relaxed); }
    bool clockValid() const { return clockValid_.load(); }
    uint64_t droppedInbound() const { return dropped_.load(); }

    static double nowMs() {
        using namespace std::chrono;
        return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
    }

private:
    void run() {
#ifdef _WIN32
        WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
#endif
        sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = htons(port_);
        sock_t s = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (s == kBadSock || inet_pton(AF_INET, host_.c_str(), &to.sin_addr) != 1 ||
            ::connect(s, reinterpret_cast<sockaddr*>(&to), sizeof(to)) != 0) {
            state_ = NetState::Failed; if (s != kBadSock) closeSock(s); running_ = false; return;
        }
        state_ = NetState::Connecting;
        const auto hello = encodeHello(sector_, maxSpeed_);
        auto send = [&](const std::vector<uint8_t>& d) { ::send(s, reinterpret_cast<const char*>(d.data()), static_cast<int>(d.size()), 0); };

        double lastHello = -1e9, lastSend = -1e9;
        uint32_t seq = 0; Transform last{}; bool haveLast = false;
        uint8_t buf[2048];

        while (running_) {
            const double t = nowMs();
            const NetState st = state_.load();
            if (st == NetState::Rejected) break;
            if (st == NetState::Connecting && t - lastHello > 250) { send(hello); lastHello = t; }

            if (st == NetState::Connected) {
                while (auto tf = outbound_.pop()) { last = *tf; haveLast = true; send(encodeState(++seq, last)); lastSend = t; }
                if (haveLast && t - lastSend > 1000) { send(encodeState(++seq, last)); lastSend = t; }  // keepalive
            } else { while (outbound_.pop()) {} }

            for (int timeout = 2;; timeout = 0) {   // wait up to 2 ms once, then drain without blocking
#ifdef _WIN32
                WSAPOLLFD p{s, POLLRDNORM, 0}; int r = WSAPoll(&p, 1, timeout);
#else
                pollfd p{s, POLLIN, 0}; int r = ::poll(&p, 1, timeout);
#endif
                if (r <= 0) break;
                int n = static_cast<int>(::recv(s, reinterpret_cast<char*>(buf), sizeof(buf), 0));
                if (n <= 0) break;
                handle(buf, n);
            }
        }
        if (state_.load() == NetState::Connected || state_.load() == NetState::Connecting) {
            const auto b = encodeLeave(); for (int i = 0; i < 3; ++i) send(b);
        }
        closeSock(s);
#ifdef _WIN32
        WSACleanup();
#endif
    }

    void emit(const InEvent& e) { if (!inbound_.push(e)) ++dropped_; }

    void handle(const uint8_t* d, int n) {
        const double local = nowMs();
        switch (d[0]) {
        case kWelcome: {
            uint32_t id; if (!detail::get(d, n, 1, id)) return;
            netId_ = id; state_ = NetState::Connected; break;
        }
        case kSnapshot: {
            auto sn = decodeSnapshot(d, n); if (!sn) return;
            const double sms = clock_.update(sn->serverMs, local);
            offset_.store(clock_.serverNow(0), std::memory_order_relaxed);
            clockValid_ = true;
            for (auto& e : sn->entries) {
                InEvent ev; ev.netId = e.netId; ev.serverMs = sms; ev.tf = e.tf;
                ev.type = known_.insert(e.netId) ? InEvent::Spawn : InEvent::Update;
                emit(ev);
            }
            break;
        }
        case kDespawn: {
            uint32_t id; if (!detail::get(d, n, 1, id)) return;
            known_.erase(id); InEvent ev; ev.type = InEvent::Despawn; ev.netId = id; emit(ev); break;
        }
        case kReject: { InEvent ev; ev.type = InEvent::Rejected; emit(ev); state_ = NetState::Rejected; break; }
        }
    }

    std::string host_; uint16_t port_; uint32_t sector_; float maxSpeed_;
    std::thread th_;
    std::atomic<bool> running_{false}, clockValid_{false};
    std::atomic<NetState> state_{NetState::Idle};
    std::atomic<uint32_t> netId_{0};
    std::atomic<uint64_t> dropped_{0};
    SpscRing<Transform, 256> outbound_;
    SpscRing<InEvent, 4096> inbound_;
    ClockSync clock_;                 // worker-thread only
    std::atomic<double> offset_{0};   // published copy for the game thread
    struct IdSet { // tiny open set, worker-thread only
        std::vector<uint32_t> v;
        bool insert(uint32_t x) { for (auto y : v) if (y == x) return false; v.push_back(x); return true; }
        void erase(uint32_t x) { for (auto& y : v) if (y == x) { y = v.back(); v.pop_back(); return; } }
    } known_;
};

}  // namespace x4mp
