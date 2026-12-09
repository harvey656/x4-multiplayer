-- ALL calls into X4 live in this file, so it is the only thing to fix after checking the real API.
-- Everything marked VERIFY is an assumption, not known-good.
local ffi = require("ffi")
local C = ffi.C

ffi.cdef[[
  typedef uint64_t UniverseID;
  UniverseID GetPlayerOccupiedShipID(void);   // VERIFY: exact name/signature in lua exports
]]

local M = {}

local function id64(id) return ConvertStringTo64Bit(tostring(id)) end

-- Returns a 13-float array: pos(3) quat xyzw(4) vel(3) angvel(3), or nil when not flying.
function M.get_local_ship(out)
  local ship = C.GetPlayerOccupiedShipID()
  if ship == 0 then return nil end
  -- VERIFY: GetComponentData attributes for position/rotation/velocity and their units/handedness.
  local p = GetComponentData(id64(ship), "position")      -- VERIFY: table {x,y,z}?
  local r = GetComponentData(id64(ship), "rotation")      -- VERIFY: euler vs quaternion
  if not p then return nil end
  out[0], out[1], out[2] = p.x, p.y, p.z
  out[3], out[4], out[5], out[6] = 0, 0, 0, 1             -- TODO: convert r (euler) -> quaternion
  out[7], out[8], out[9] = 0, 0, 0                        -- TODO: velocity (finite-difference if no getter)
  out[10], out[11], out[12] = 0, 0, 0
  return out
end

function M.local_sector_id()
  return GetComponentData(id64(C.GetPlayerOccupiedShipID()), "sectorid")  -- VERIFY
end

-- Proxy lifecycle is delegated to md/x4mp.xml through ui events.
function M.spawn(net_id, macro, sector, x, y, z)
  AddUITriggeredEvent("x4mp", "spawn", { net_id, macro, sector, x, y, z })
end
function M.despawn(net_id) AddUITriggeredEvent("x4mp", "despawn", net_id) end

-- Per-frame proxy movement. THE hard open problem: needs an exported position setter or
-- a per-frame MD/physics approach. Left unimplemented on purpose.
function M.move(net_id, t)
  -- TODO(verify): no known-good API yet.
end

return M
