-- Thin per-frame driver of the native plugin (client/native/plugin/x4mp_plugin.h).
-- Pure plugin-ABI logic; all game access goes through x4_adapter.lua.
local ffi = require("ffi")
local adapter = require("extensions.x4mp_core.ui.x4mp.x4_adapter")  -- VERIFY: require path for extension Lua

ffi.cdef[[
  typedef struct X4MPOp { int32_t type; uint32_t net_id; float t[13]; } X4MPOp;
  int x4mp_abi_version(void);
  int x4mp_connect(const char* ipv4, int port, uint32_t sector, float max_speed);
  void x4mp_disconnect(void);
  int x4mp_state(void);
  void x4mp_submit_local(const float t[13]);
  void x4mp_update(void);
  int x4mp_next_op(X4MPOp* out);
]]

local Bridge = { cfg = { host = "127.0.0.1", port = 27015, sector = 1, max_speed = 600, macro = "ship_arg_s_fighter_01_a_macro" } }
local lib, op, local_t = nil, ffi.new("X4MPOp[1]"), ffi.new("float[13]")

function Bridge.start()
  -- VERIFY: whether ffi.load of an extension DLL is permitted by the game's Lua sandbox.
  lib = ffi.load("extensions/x4mp_core/x4mp_plugin.dll")
  assert(lib.x4mp_abi_version() == 1, "x4mp plugin ABI mismatch")
  lib.x4mp_connect(Bridge.cfg.host, Bridge.cfg.port, Bridge.cfg.sector, Bridge.cfg.max_speed)
end

function Bridge.frame()
  if not lib then return end
  if adapter.get_local_ship(local_t) then lib.x4mp_submit_local(local_t) end
  lib.x4mp_update()
  while lib.x4mp_next_op(op) == 1 do
    local o = op[0]
    if o.type == 1 then adapter.spawn(o.net_id, Bridge.cfg.macro, Bridge.cfg.sector, o.t[0], o.t[1], o.t[2])
    elseif o.type == 2 then adapter.move(o.net_id, o.t)
    elseif o.type == 3 then adapter.despawn(o.net_id) end
  end
end

function Bridge.stop() if lib then lib.x4mp_disconnect(); lib = nil end end

-- VERIFY: per-frame hook. Candidates: RegisterEvent("onUpdate"), SetScript("onUpdate", ...) on a frame.
return Bridge
