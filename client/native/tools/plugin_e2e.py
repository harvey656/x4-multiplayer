#!/usr/bin/env python3
"""Drives x4mp_plugin through its C ABI exactly as the Lua FFI will. usage: plugin_e2e.py <relay> <plugin.so>"""
import ctypes, math, subprocess, sys, time

relay, lib = sys.argv[1], sys.argv[2]
PORT = 27998

class Op(ctypes.Structure):
    _fields_ = [("type", ctypes.c_int32), ("net_id", ctypes.c_uint32), ("t", ctypes.c_float * 13)]

def load():
    d = ctypes.CDLL(lib)
    d.x4mp_connect.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_uint32, ctypes.c_float]
    d.x4mp_submit_local.argtypes = [ctypes.POINTER(ctypes.c_float)]
    d.x4mp_next_op.argtypes = [ctypes.POINTER(Op)]
    d.x4mp_local_net_id.restype = ctypes.c_uint32
    return d

def submit(d, pos, vel=(0, 0, 0)):
    t = (ctypes.c_float * 13)(*pos, 0, 0, 0, 1, *vel, 0, 0, 0)
    d.x4mp_submit_local(t)

def drain(d):
    ops, o = [], Op()
    while d.x4mp_next_op(ctypes.byref(o)):
        ops.append((o.type, o.net_id, list(o.t)))
    return ops

srv = subprocess.Popen([relay, f"127.0.0.1:{PORT}"], stderr=subprocess.DEVNULL)
try:
    time.sleep(0.5)
    a = load()
    assert a.x4mp_abi_version() == 1
    assert a.x4mp_connect(b"127.0.0.1", PORT, 1, ctypes.c_float(500)) == 1
    assert a.x4mp_connect(b"127.0.0.1", PORT, 1, ctypes.c_float(500)) == 0  # already connected
    # Second client runs in a child interpreter (the plugin has one global session).
    child = subprocess.Popen([sys.executable, "-c", f'''
import ctypes, time, math
d = ctypes.CDLL("{lib}")
d.x4mp_connect.argtypes = [ctypes.c_char_p, ctypes.c_int, ctypes.c_uint32, ctypes.c_float]
d.x4mp_submit_local.argtypes = [ctypes.POINTER(ctypes.c_float)]
assert d.x4mp_connect(b"127.0.0.1", {PORT}, 1, 500.0)
t0 = time.time()
while time.time() - t0 < 3:
    a = (time.time() - t0) * 0.2
    d.x4mp_submit_local((ctypes.c_float * 13)(1000 * math.cos(a * 1), 0, 1000 * math.sin(a), 0, 0, 0, 1, 0, 0, 0, 0, 0, 0))
    d.x4mp_update(); time.sleep(0.016)
d.x4mp_disconnect()
'''])
    submit(a, (0, 0, 0))
    spawned, moves, despawned, t0 = set(), 0, False, time.time()
    last = None
    while time.time() - t0 < 5:
        submit(a, (0, 0, 0))
        a.x4mp_update()
        for typ, nid, t in drain(a):
            if typ == 1: spawned.add(nid)
            elif typ == 2: moves += 1; last = t
            elif typ == 3: despawned = True
        time.sleep(0.016)
        if despawned: break
    assert a.x4mp_state() == 2, "not connected"
    assert a.x4mp_local_net_id() != 0
    assert len(spawned) == 1, spawned
    assert moves > 20, moves
    r = math.hypot(last[0], last[2]); assert abs(r - 1000) < 5, r
    assert despawned, "no DESPAWN op after the peer left"
    a.x4mp_disconnect(); assert a.x4mp_state() == 0
    child.wait()
    print(f"PLUGIN E2E PASS (moves={moves}, radius={r:.1f})")
finally:
    srv.terminate()
