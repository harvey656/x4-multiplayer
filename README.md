# X4 Multiplayer

Turns the local X4: Foundations client into a rendering/input terminal. Real-time sector
combat goes to **Server 1** (relay), galaxy logistics to **Server 2** (worker, Phase 3).

| Path | What | Status |
|---|---|---|
| `server1/` | Rust UDP sector relay: on-demand sector instancing (30 s grace), AOI throttling, speed sanity checks, timeouts | Phase 1 done, unit-tested |
| `client/native/` | Header-only C++20 core: SPSC rings, wire codec, 100 ms Hermite/SLERP jitter buffer | Phase 1 done, tested |
| `mod/x4mp_core/` | X4 extension skeleton | stub |
| `docs/ROADMAP.md` | Full design + remaining work | |

```
cd server1 && cargo test && cargo run          # relay on :27015 (X4MP_TICK_HZ, default 20)
cd client/native && cmake -S . -B build && cmake --build build && build/test_core
```

Wire format lives in `server1/src/protocol.rs` and `client/native/include/x4mp/protocol.hpp`
(keep in sync; FlatBuffers is the planned replacement).

End-to-end (relay + 2 bots, Linux): `cargo build --release -p x4mp-relay` in `server1/`, then
`client/native/tools/e2e.sh server1/target/release/x4mp-relay build/x4mp_bot`.
Game-thread usage: `NetWorker::pushLocalState()` each sample, `popEvent()` per frame into per-ship
`InterpolationBuffer`s, sample at `serverNowMs()`. The Windows (Winsock) path is written but not compiled here.
