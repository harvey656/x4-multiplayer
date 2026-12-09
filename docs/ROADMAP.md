# Roadmap

Topology: X4 client plugin (C++20 DLL + MD/Lua) ⇄ Server 1 sector relay (20–30 Hz, Rust)
⇄ inter-server bus (gRPC/NATS) ⇄ Server 2 galaxy worker (.NET 8/Go + SQLite/Postgres, 0.2–1 Hz).
Invariant: a ship UUID is owned by exactly one of Server 1 / Server 2 at any instant
(PROMOTE_ENTITY / DEMOTE_ENTITY handoffs).

## Phase 1 – single-sector puppet sync
- [x] Relay: sector instancing, AOI, validation, snapshots (`server1`)
- [x] Client core: SPSC queues, codec, interpolation (`client/native`)
- [x] Network worker thread (UDP, handshake, keepalive, clock sync) + headless bot + `tools/e2e.sh`
- [x] Plugin C ABI (`client/native/plugin`) + `Session` glue, tested via ctypes (`tools/plugin_e2e.py`)
- [ ] In-game: sampling, proxy movement, DLL loading — see `docs/X4_INTEGRATION.md`
- [~] Inert mode diffs (`mod/x4mp_core/libraries`) written, untested; single-sector galaxy + pause/SETA lockout TODO
- Goal: two players in Argon Prime at 20 Hz, smooth interpolation
- Needs a real X4 install to verify the DLL hook; the exported-function names in the design
  (GetComponentPosition, SetVelocity, …) must be confirmed against the actual API.

## Phase 2 – combat & gates
Weapon-fire events, shield/hull authority + sub-component bitmasks, destruction, gate transitions.

## Phase 3 – Server 2 economy
SQLite persistence, 5-sector graph, production ticks, atomic TRADE_REQUEST/COMMIT, Lua trade UI injection.

## Phase 4 – IS ↔ OOS handoff & faction AI
Promote/demote bus, 50+ OOS freighters, abstract OOS combat, faction director.
