-- SPDX-License-Identifier: GPL-3.0-or-later
-- lua test_simvars.lua [simvars.lua]: the directions that FlyByWire's modules get, with a stand-in for X-Plane whose local axes lean
-- against north. A wind and a way over the ground have to be the same from the north that the headings count from.
local v = {}
xp = setmetatable({ get = function(name) return v[name] or 0 end }, { __index = function() return function() return 0 end end })
local map = dofile(arg[1] or (arg[0]:match("^(.*[/\\])") or "") .. "simvars.lua")
local D = math.pi / 180
local function val(key) local e = map[key]; if type(e) == "function" then return e(1) end; return xp.get(e.dref) * (e.scale or 1) end
local function same(a, b, what) assert(math.abs((a - b + 540) % 360 - 180) < 0.01, what .. ": " .. a .. " is not " .. b) end
local function from(x, z) return math.atan(-x, -z) / D end
local position, wind = "sim/flightmodel/position/", "sim/weather/aircraft/wind_now_"
for _, variation in ipairs { 13, -13, 16, 0, -60 } do for lean = -3, 3, 1.5 do for heading = 0, 345, 15 do
  local track, blows = heading + 4, heading + 70                 -- true; the wind from the right
  v[position .. "true_psi"], v[position .. "mag_psi"], v[position .. "psi"] = heading, (heading - variation) % 360, (heading - lean) % 360
  v["sim/cockpit2/gauges/indicators/ground_track_mag_pilot"] = (track - variation) % 360
  v[position .. "local_vx"], v[position .. "local_vz"] = 80 * math.sin((track - lean) * D), -80 * math.cos((track - lean) * D)
  v[position .. "local_ax"], v[position .. "local_az"] = 2 * math.sin((track - lean) * D), -2 * math.cos((track - lean) * D)
  v[wind .. "direction_degt"], v[wind .. "x_msc"], v[wind .. "z_msc"] = blows % 360, -15 * math.sin((blows - lean) * D), 15 * math.cos((blows - lean) * D)
  same(val("PLANE HEADING DEGREES TRUE") / D, heading, "true heading"); same(val("GPS GROUND TRUE HEADING") / D, heading, "true heading")
  same((val("PLANE HEADING DEGREES MAGNETIC") + val("MAGVAR")) / D, heading, "variation"); same(val("GPS GROUND TRUE TRACK") / D, track, "true track")
  same(from(-val("VELOCITY WORLD X"), -val("VELOCITY WORLD Z")), track, "way over the ground"); same(from(-val("ACCELERATION WORLD X"), -val("ACCELERATION WORLD Z")), track, "acceleration")
  same(from(val("AMBIENT WIND X"), val("AMBIENT WIND Z")), val("AMBIENT WIND DIRECTION") / D, "wind"); same(val("AMBIENT WIND DIRECTION") / D, blows, "wind")
  same(math.atan(val("VELOCITY BODY X"), val("VELOCITY BODY Z")) / D, 4, "drift")
end end end
print("simvars.lua: headings, tracks, ways and winds of FlyByWire's modules count from one north")
