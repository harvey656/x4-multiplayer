#pragma once
// Wire protocol v1; mirrors server1/src/protocol.rs. Little-endian hosts only (x86/ARM Windows).
#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

namespace x4mp {

constexpr uint8_t kProtocolVersion = 1;
enum Msg : uint8_t { kHello = 1, kWelcome, kState, kSnapshot, kDespawn, kLeave, kReject };

struct Transform {
    std::array<float, 3> pos{};
    std::array<float, 4> rot{0, 0, 0, 1};  // x,y,z,w
    std::array<float, 3> vel{};
    std::array<float, 3> angVel{};
};
constexpr std::size_t kTransformBytes = 13 * 4;

namespace detail {
template <typename T> void put(std::vector<uint8_t>& o, T v) {
    uint8_t b[sizeof(T)]; std::memcpy(b, &v, sizeof(T)); for (uint8_t c : b) o.push_back(c);
}
template <typename T> bool get(const uint8_t* d, std::size_t n, std::size_t off, T& v) {
    if (off + sizeof(T) > n) return false;
    std::memcpy(&v, d + off, sizeof(T)); return true;
}
}  // namespace detail

inline void writeTransform(std::vector<uint8_t>& o, const Transform& t) {
    for (float f : t.pos) detail::put(o, f);
    for (float f : t.rot) detail::put(o, f);
    for (float f : t.vel) detail::put(o, f);
    for (float f : t.angVel) detail::put(o, f);
}

inline bool readTransform(const uint8_t* d, std::size_t n, std::size_t off, Transform& t) {
    float f[13];
    for (int i = 0; i < 13; ++i) if (!detail::get(d, n, off + i * 4, f[i])) return false;
    std::memcpy(t.pos.data(), f, 12); std::memcpy(t.rot.data(), f + 3, 16);
    std::memcpy(t.vel.data(), f + 7, 12); std::memcpy(t.angVel.data(), f + 10, 12);
    return true;
}

inline std::vector<uint8_t> encodeHello(uint32_t sector, float maxSpeed) {
    std::vector<uint8_t> o{kHello, kProtocolVersion};
    detail::put(o, sector); detail::put(o, maxSpeed); return o;
}
inline std::vector<uint8_t> encodeState(uint32_t seq, const Transform& t) {
    std::vector<uint8_t> o{kState}; detail::put(o, seq); writeTransform(o, t); return o;
}
inline std::vector<uint8_t> encodeLeave() { return {kLeave}; }

struct SnapshotEntry { uint32_t netId; Transform tf; };
struct Snapshot { uint32_t serverMs; std::vector<SnapshotEntry> entries; };

inline std::optional<Snapshot> decodeSnapshot(const uint8_t* d, std::size_t n) {
    if (n < 6 || d[0] != kSnapshot) return std::nullopt;
    Snapshot s{}; detail::get(d, n, 1, s.serverMs);
    const std::size_t count = d[5]; std::size_t off = 6;
    for (std::size_t i = 0; i < count; ++i, off += 4 + kTransformBytes) {
        SnapshotEntry e{};
        if (!detail::get(d, n, off, e.netId) || !readTransform(d, n, off + 4, e.tf)) return std::nullopt;
        s.entries.push_back(e);
    }
    return s;
}

}  // namespace x4mp
