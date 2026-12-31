-- MSFS simvar -> X-Plane 12 dataref mapping for FlyByWire's A380X WASM modules (plugins/A380XWasm).
-- Base: the mapping written for the A350 port (generic MSFS -> X-Plane entries); A380X additions at the end.
--
-- Each entry yields the simvar in a BASE unit; the host converts to whatever
-- unit the WASM asks for ("feet", "knots", "Percent over 100", ...):
--   length m | speed m/s | angle rad | rate rad/s | mass kg | temp K | pressure Pa
--   ratio 0..1 (percent/position) | frequency Hz | raw for bool/number/enum
--
-- Table form:    { dref = "...", scale = 1, offset = 0, indexed = true, index_base = 1, writable = false }
--                value = dataref * scale + offset ; indexed simvars use dataref[index - index_base]
-- Function form: function(index) return <base value> end   (xp.get(name [, i]) reads a dataref)
--
-- Simvars the WASM asks for but this file doesn't map are listed in X-Plane's
-- Log.txt when the plugin stops. Coverage list: the drop tool's probe report (plugins/A380XWasm/report.json).

local DEG = math.pi / 180
local FT = 0.3048
local KT = 1852 / 3600
local FPM = 0.3048 / 60
local INHG = 3386.389

local G0 = 9.80665
local FUEL_DENSITY = 0.8029 * 1000 -- kg/m³ (X-Plane jet fuel, 6.7 lb/gal)

-- ---- clock and date -----------------------------------------------------------------
-- E:SIMULATION TIME / DELTA TIME come from the host's own clock (msfs-host Clocked);
-- everything below follows X-Plane's time of day and date.
local function is_leap(y) return (y % 4 == 0 and y % 100 ~= 0) or y % 400 == 0 end
local function month_day(y, doy) -- doy 1-based
  local len = { 31, is_leap(y) and 29 or 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }
  local m = 1
  while m < 12 and doy > len[m] do doy = doy - len[m]; m = m + 1 end
  return m, doy
end
-- X-Plane has no year dataref: use the computer's.
local function year() return os.date("!*t").year end
local function local_doy() return math.floor(xp.get("sim/time/local_date_days")) + 1 end
local function zulu_doy()
  local d = xp.get("sim/time/local_time_sec") - xp.get("sim/time/zulu_time_sec")
  local doy = local_doy()
  if d > 43200 then doy = doy - 1 elseif d < -43200 then doy = doy + 1 end -- local ahead/behind across midnight
  return math.max(1, doy)
end
local function days_before_year(y) -- days from 1 Jan 0000 to 1 Jan y
  local p = y - 1
  return y * 365 + math.floor(p / 4) - math.floor(p / 100) + math.floor(p / 400) + 1
end

-- ---- body/world kinematics: X-Plane OpenGL (x east, y up, z south) → MSFS ----------
-- MSFS world X east, Y up, Z north; body X right, Y up, Z forward.
local function world(prefix)
  return xp.get(prefix .. "x"), xp.get(prefix .. "y"), -xp.get(prefix .. "z")
end
-- the same against true north, as the headings: psi counts from X-Plane's axes, true_psi from north
local function earth(prefix, tail)
  local e, n = xp.get(prefix .. "x" .. tail), -xp.get(prefix .. "z" .. tail)
  local l = (xp.get("sim/flightmodel/position/true_psi") - xp.get("sim/flightmodel/position/psi")) * DEG
  return e * math.cos(l) + n * math.sin(l), n * math.cos(l) - e * math.sin(l)
end
local function to_body(e, u, n)
  local psi = xp.get("sim/flightmodel/position/psi") * DEG
  local th = xp.get("sim/flightmodel/position/theta") * DEG
  local ph = xp.get("sim/flightmodel/position/phi") * DEG
  local f = n * math.cos(psi) + e * math.sin(psi)
  local r = e * math.cos(psi) - n * math.sin(psi)
  local f2 = f * math.cos(th) + u * math.sin(th)
  local u2 = u * math.cos(th) - f * math.sin(th)
  local r3 = r * math.cos(ph) - u2 * math.sin(ph)
  local u3 = u2 * math.cos(ph) + r * math.sin(ph)
  return r3, u3, f2
end
local function body(prefix, axis)
  local x, y, z = to_body(world(prefix))
  return ({ x, y, z })[axis]
end

-- MSFS NAV:1/2 = X-Plane nav1/nav2; NAV:3 (the MMR/ILS receiver) = nav1.
local function nav(i) return (i == 2) and "nav2" or "nav1" end
local function is_loc_freq(i)
  local f = xp.get("sim/cockpit2/radios/actuators/" .. nav(i) .. "_frequency_hz") -- 10 kHz units
  return f >= 10800 and f <= 11195 and math.floor(f / 10) % 2 == 1
end
-- Tank capacity from the ACF (tank share × total fuel); acf_m_fuel_tot is in lbs on
-- ACFs that store it that way (> 130 t would be impossible in kg for this aircraft).
local function tank_capacity_m3(tank)
  local tot = xp.get("sim/aircraft/weight/acf_m_fuel_tot")
  local kg = tot > 130000 and tot * 0.45359237 or tot
  return xp.get("sim/aircraft/overflow/acf_tank_rat", tank) * kg / FUEL_DENSITY
end
-- Magnetic variation, east positive as in MSFS. X-Plane's texts do not say which side its own value counts as positive, so it is
-- what its two headings differ by (native/avionics/a380x_magvar.h).
local function variation() return (xp.get("sim/flightmodel/position/true_psi") - xp.get("sim/flightmodel/position/mag_psi") + 540) % 360 - 180 end
local function fuel_m3(tank) return xp.get("sim/flightmodel/weight/m_fuel", tank) / FUEL_DENSITY end

return {
  -- position / attitude (MSFS: pitch positive nose-DOWN, bank positive LEFT)
  ["PLANE LATITUDE"]                 = { dref = "sim/flightmodel/position/latitude", scale = DEG },
  ["PLANE LONGITUDE"]                = { dref = "sim/flightmodel/position/longitude", scale = DEG },
  ["PLANE ALTITUDE"]                 = { dref = "sim/flightmodel/position/elevation" },
  -- against the true vertical: X-Plane's local axes lean by 1 deg per 111 km from the scenery's reference point
  ["PLANE PITCH DEGREES"]            = { dref = "sim/flightmodel/position/true_theta", scale = -DEG },
  ["PLANE BANK DEGREES"]             = { dref = "sim/flightmodel/position/true_phi", scale = -DEG },
  ["PLANE HEADING DEGREES TRUE"]     = { dref = "sim/flightmodel/position/true_psi", scale = DEG },
  ["PLANE HEADING DEGREES MAGNETIC"] = { dref = "sim/flightmodel/position/mag_psi", scale = DEG },
  ["MAGVAR"]                         = function() return variation() * DEG end,
  ["GPS GROUND TRUE TRACK"]          = function() return (xp.get("sim/cockpit2/gauges/indicators/ground_track_mag_pilot") + variation()) % 360 * DEG end,
  ["GPS GROUND MAGNETIC TRACK"]      = { dref = "sim/cockpit2/gauges/indicators/ground_track_mag_pilot", scale = DEG },
  ["GPS GROUND TRUE HEADING"]        = { dref = "sim/flightmodel/position/true_psi", scale = DEG },
  ["INCIDENCE ALPHA"]                = { dref = "sim/flightmodel2/misc/AoA_angle_degrees", scale = DEG },
  -- sideslip, standard sense (+ = moving right of the nose), from the body velocities (X right, Z forward)
  ["INCIDENCE BETA"]                 = function() local v = "sim/flightmodel/position/local_v"; return math.atan(body(v, 1), body(v, 3)) end,
  -- MSFS body rates (FlyByWire: p = -Z, q = -X, r = +Y): X pitch nose-DOWN +, Y yaw nose-right +, Z roll LEFT +;
  -- X-Plane P roll right +, Q pitch nose-up +, R yaw right +. (The A350 port had X and Z unsigned: fixed 2026-12-01.)
  ["ROTATION VELOCITY BODY X"]       = { dref = "sim/flightmodel/position/Q", scale = -DEG },
  ["ROTATION VELOCITY BODY Y"]       = { dref = "sim/flightmodel/position/R", scale = DEG },
  ["ROTATION VELOCITY BODY Z"]       = { dref = "sim/flightmodel/position/P", scale = -DEG },
  ["G FORCE"]                        = { dref = "sim/flightmodel2/misc/gforce_normal" },
  ["ANIMATION DELTA TIME"]           = { dref = "sim/operation/misc/frame_rate_period" },

  -- air data
  ["AIRSPEED INDICATED"]             = { dref = "sim/flightmodel/position/indicated_airspeed", scale = KT },
  ["AIRSPEED TRUE"]                  = { dref = "sim/flightmodel/position/true_airspeed" },
  ["TRUE AIRSPEED"]                  = { dref = "sim/flightmodel/position/true_airspeed" },
  ["AIRSPEED MACH"]                  = { dref = "sim/flightmodel/misc/machno" },
  ["GROUND VELOCITY"]                = { dref = "sim/flightmodel/position/groundspeed" },
  ["GPS GROUND SPEED"]               = { dref = "sim/flightmodel/position/groundspeed" },
  ["VERTICAL SPEED"]                 = { dref = "sim/flightmodel/position/vh_ind_fpm", scale = FPM },
  ["INDICATED ALTITUDE"]             = { dref = "sim/cockpit2/gauges/indicators/altitude_ft_pilot", scale = FT },
  ["INDICATED ALTITUDE CALIBRATED"]  = { dref = "sim/cockpit2/gauges/indicators/altitude_ft_pilot", scale = FT },
  ["RADIO HEIGHT"]                   = { dref = "sim/cockpit2/gauges/indicators/radio_altimeter_height_ft_pilot", scale = FT },
  ["KOHLSMAN SETTING HG"]            = { dref = "sim/cockpit2/gauges/actuators/barometer_setting_in_hg_pilot", scale = INHG },
  ["KOHLSMAN SETTING MB"]            = { dref = "sim/cockpit2/gauges/actuators/barometer_setting_in_hg_pilot", scale = INHG },

  -- environment
  ["AMBIENT TEMPERATURE"]            = { dref = "sim/weather/aircraft/temperature_ambient_deg_c", offset = 273.15 },
  ["TOTAL AIR TEMPERATURE"]          = { dref = "sim/weather/aircraft/temperature_leadingedge_deg_c", offset = 273.15 },
  ["AMBIENT PRESSURE"]               = function() return sim.get("A380X AIR OUTSIDE") or xp.get("sim/weather/aircraft/barometer_current_pas") end, -- systems.lua, air_outside
  ["AMBIENT WIND DIRECTION"]         = { dref = "sim/weather/aircraft/wind_now_direction_degt", scale = DEG },
  ["AMBIENT WIND VELOCITY"]          = { dref = "sim/weather/aircraft/wind_now_speed_msc" },

  -- weight and balance
  ["TOTAL WEIGHT"]                   = { dref = "sim/flightmodel/weight/m_total" },
  ["EMPTY WEIGHT"]                   = { dref = "sim/aircraft/weight/acf_m_empty" },
  ["FUEL TOTAL QUANTITY WEIGHT"]     = { dref = "sim/flightmodel/weight/m_fuel_total" },
  ["CG PERCENT"]                     = function() return 0.28 end, -- placeholder 28% MAC until the ACF CG reference is defined

  -- ground / gear / brakes
  ["SIM ON GROUND"]                  = { dref = "sim/flightmodel/failures/onground_any" },
  ["CONTACT POINT IS ON GROUND"]     = { dref = "sim/flightmodel/failures/onground_any" },
  ["GEAR HANDLE POSITION"]           = { dref = "sim/cockpit2/controls/gear_handle_down" },
  ["GEAR ANIMATION POSITION"]        = { dref = "sim/flightmodel2/gear/deploy_ratio", indexed = true, index_base = 0 },
  ["BRAKE PARKING POSITION"]         = { dref = "sim/flightmodel/controls/parkbrake" },
  ["BRAKE PARKING INDICATOR"]        = { dref = "sim/flightmodel/controls/parkbrake" },
  ["BRAKE LEFT POSITION EX1"]        = { dref = "sim/cockpit2/controls/left_brake_ratio" },
  ["BRAKE RIGHT POSITION EX1"]       = { dref = "sim/cockpit2/controls/right_brake_ratio" },
  ["FLAPS HANDLE INDEX"]             = function() return math.floor(xp.get("sim/cockpit2/controls/flap_handle_request_ratio") * 4 + 0.5) end, -- A380: 0 1 2 3 FULL
  ["SPOILERS HANDLE POSITION"]       = { dref = "sim/cockpit2/controls/speedbrake_ratio", writable = true },

  -- engines (MSFS engine indices are 1-based)
  ["TURB ENG N1"]                    = { dref = "sim/flightmodel/engine/ENGN_N1_", indexed = true, scale = 0.01 },
  ["TURB ENG N2"]                    = { dref = "sim/flightmodel/engine/ENGN_N2_", indexed = true, scale = 0.01 },
  ["GENERAL ENG THROTTLE LEVER POSITION"] = { dref = "sim/cockpit2/engine/actuators/throttle_ratio", indexed = true, writable = true },
  ["ENG COMBUSTION"]                 = { dref = "sim/flightmodel2/engines/engine_is_burning_fuel", indexed = true },
  ["GENERAL ENG STARTER ACTIVE"]     = { dref = "sim/flightmodel2/engines/starter_is_running", indexed = true },

  -- radios
  ["COM ACTIVE FREQUENCY"]           = { dref = "sim/cockpit2/radios/actuators/com1_frequency_hz_833" },
  ["COM STANDBY FREQUENCY"]          = { dref = "sim/cockpit2/radios/actuators/com1_standby_frequency_hz_833" },
  ["NAV ACTIVE FREQUENCY"]           = { dref = "sim/cockpit2/radios/actuators/nav1_frequency_hz", scale = 10000 },
  ["NAV STANDBY FREQUENCY"]          = { dref = "sim/cockpit2/radios/actuators/nav1_standby_frequency_hz", scale = 10000 },
  ["ADF ACTIVE FREQUENCY"]           = { dref = "sim/cockpit2/radios/actuators/adf1_frequency_hz", scale = 1000 },
  ["TRANSPONDER CODE"]               = { dref = "sim/cockpit2/radios/actuators/transponder_code" },
  ["TRANSPONDER STATE"]              = { dref = "sim/cockpit2/radios/actuators/transponder_mode" },

  -- electrics (the aircraft simulates its own electrical system; these are sim-level inputs)
  ["EXTERNAL POWER ON"]              = { dref = "sim/cockpit/electrical/gpu_on" },
  ["ELECTRICAL MASTER BATTERY"]      = { dref = "sim/cockpit2/electrical/battery_on", indexed = true, index_base = 0 },
  ["AVIONICS MASTER SWITCH"]         = { dref = "sim/cockpit2/switches/avionics_power_on" },
  ["CIRCUIT ON"]                     = function() return 1 end,


  -- ---- clock and date (SIMULATION TIME / DELTA TIME: host clock) ----
  ["E:SIMULATION RATE"]              = function() local r = xp.get("sim/time/sim_speed"); return r > 0 and r or 1 end,
  ["E:ZULU TIME"]                    = { dref = "sim/time/zulu_time_sec" },
  ["E:LOCAL TIME"]                   = { dref = "sim/time/local_time_sec" },
  ["E:ZULU YEAR"]                    = function() return year() end,
  ["E:LOCAL YEAR"]                   = function() return year() end,
  ["E:ZULU DAY OF YEAR"]             = function() return zulu_doy() end,
  ["E:LOCAL DAY OF YEAR"]            = function() return local_doy() end,
  ["E:ZULU MONTH OF YEAR"]           = function() local m = month_day(year(), zulu_doy()); return m end,
  ["E:LOCAL MONTH OF YEAR"]          = function() local m = month_day(year(), local_doy()); return m end,
  ["E:ZULU DAY OF MONTH"]            = function() local _, d = month_day(year(), zulu_doy()); return d end,
  ["E:LOCAL DAY OF MONTH"]           = function() local _, d = month_day(year(), local_doy()); return d end,
  ["E:ABSOLUTE TIME"]                = function() local y = year(); return (days_before_year(y) + zulu_doy() - 1) * 86400 + xp.get("sim/time/zulu_time_sec") end,
  -- 0 dawn, 1 day, 2 dusk, 3 night
  ["E:TIME OF DAY"]                  = function()
    local sun = xp.get("sim/graphics/scenery/sun_pitch_degrees")
    if sun >= 6 then return 1 elseif sun <= -6 then return 3 end
    return xp.get("sim/time/local_time_sec") < 43200 and 0 or 2
  end,
  ["E:IS AVATAR"]                    = function() return 0 end,
  ["IS SLEW ACTIVE"]                 = function() return 0 end,

  -- ---- kinematics ----
  ["VELOCITY WORLD X"]               = function() return (earth("sim/flightmodel/position/local_v", "")) end,
  ["VELOCITY WORLD Y"]               = function() local _, u = world("sim/flightmodel/position/local_v"); return u end,
  ["VELOCITY WORLD Z"]               = function() return select(2, earth("sim/flightmodel/position/local_v", "")) end,
  ["VELOCITY BODY X"]                = function() return body("sim/flightmodel/position/local_v", 1) end,
  ["VELOCITY BODY Y"]                = function() return body("sim/flightmodel/position/local_v", 2) end,
  ["VELOCITY BODY Z"]                = function() return body("sim/flightmodel/position/local_v", 3) end,
  ["ACCELERATION WORLD X"]           = function() return (earth("sim/flightmodel/position/local_a", "")) end,
  ["ACCELERATION WORLD Y"]           = function() local _, u = world("sim/flightmodel/position/local_a"); return u end,
  ["ACCELERATION WORLD Z"]           = function() return select(2, earth("sim/flightmodel/position/local_a", "")) end,
  ["ACCELERATION BODY X"]            = function() return body("sim/flightmodel/position/local_a", 1) end,
  ["ACCELERATION BODY Y"]            = function() return body("sim/flightmodel/position/local_a", 2) end,
  ["ACCELERATION BODY Z"]            = function() return body("sim/flightmodel/position/local_a", 3) end,
  ["ROTATION ACCELERATION BODY X"]   = { dref = "sim/flightmodel/position/Q_dot", scale = -DEG },
  ["ROTATION ACCELERATION BODY Y"]   = { dref = "sim/flightmodel/position/R_dot", scale = DEG },
  ["ROTATION ACCELERATION BODY Z"]   = { dref = "sim/flightmodel/position/P_dot", scale = -DEG },
  ["PLANE HEADING DEGREES GYRO"]     = { dref = "sim/flightmodel/position/mag_psi", scale = DEG },
  ["PLANE ALT ABOVE GROUND"]         = { dref = "sim/flightmodel/position/y_agl" },
  ["PLANE ALT ABOVE GROUND MINUS CG"] = { dref = "sim/flightmodel/position/y_agl" }, -- X-Plane's is 0 on the wheels
  ["INDICATED ALTITUDE EX1"]         = { dref = "sim/cockpit2/gauges/indicators/altitude_ft_pilot", scale = FT },
  ["TURN COORDINATOR BALL"]          = function() return math.max(-1, math.min(1, xp.get("sim/cockpit2/gauges/indicators/slip_deg") / 8)) end,

  -- ---- controls / surfaces ----
  ["AILERON POSITION"]               = { dref = "sim/cockpit2/controls/yoke_roll_ratio" },
  ["ELEVATOR POSITION"]              = { dref = "sim/cockpit2/controls/yoke_pitch_ratio" },
  ["ELEVATOR DEFLECTION"]            = { dref = "sim/cockpit2/controls/yoke_pitch_ratio", scale = 30 * DEG },
  ["RUDDER POSITION"]                = { dref = "sim/cockpit2/controls/yoke_heading_ratio" },
  ["ELEVATOR TRIM POSITION"]         = { dref = "sim/flightmodel2/controls/elevator_trim", scale = 13.5 * DEG },
  ["ELEVATOR TRIM INDICATOR"]        = { dref = "sim/flightmodel2/controls/elevator_trim" },
  ["RUDDER TRIM PCT"]                = { dref = "sim/flightmodel2/controls/rudder_trim" },
  ["LEADING EDGE FLAPS LEFT PERCENT"]  = { dref = "sim/flightmodel2/controls/slat1_deploy_ratio" },
  ["LEADING EDGE FLAPS RIGHT PERCENT"] = { dref = "sim/flightmodel2/controls/slat1_deploy_ratio" },
  ["TRAILING EDGE FLAPS LEFT PERCENT"]  = { dref = "sim/flightmodel2/controls/flap1_deploy_ratio" },
  ["TRAILING EDGE FLAPS RIGHT PERCENT"] = { dref = "sim/flightmodel2/controls/flap1_deploy_ratio" },
  ["BRAKE LEFT POSITION"]            = { dref = "sim/cockpit2/controls/left_brake_ratio" },
  ["BRAKE RIGHT POSITION"]           = { dref = "sim/cockpit2/controls/right_brake_ratio" },
  ["WING FLEX PCT"]                  = function() return 0 end,
  ["CENTER WHEEL RPM"]               = function() return 0 end,

  -- ---- engines ----
  ["GENERAL ENG COMBUSTION"]         = { dref = "sim/flightmodel2/engines/engine_is_burning_fuel", indexed = true },
  ["GENERAL ENG COMBUSTION EX1"]     = { dref = "sim/flightmodel2/engines/engine_is_burning_fuel", indexed = true },
  ["GENERAL ENG RPM"]                = { dref = "sim/cockpit2/engine/indicators/engine_speed_rpm", indexed = true },
  ["GENERAL ENG MIXTURE LEVER POSITION"] = { dref = "sim/cockpit2/engine/actuators/mixture_ratio", indexed = true },
  ["GENERAL ENG FUEL VALVE"]         = function(i) return xp.get("sim/cockpit2/engine/actuators/mixture_ratio", math.max(i, 1) - 1) > 0.5 and 1 or 0 end,
  ["TURB ENG CORRECTED N1"]          = { dref = "sim/cockpit2/engine/indicators/N1_percent", indexed = true, scale = 0.01 },
  ["TURB ENG CORRECTED N2"]          = { dref = "sim/cockpit2/engine/indicators/N2_percent", indexed = true, scale = 0.01 },
  ["TURB ENG COMMANDED N1"]          = { dref = "sim/cockpit2/engine/indicators/N1_percent", indexed = true, scale = 0.01 },
  ["TURB ENG THROTTLE COMMANDED N1"] = { dref = "sim/cockpit2/engine/indicators/N1_percent", indexed = true, scale = 0.01 },
  ["TURB ENG CORRECTED FF"]          = { dref = "sim/cockpit2/engine/indicators/fuel_flow_kg_sec", indexed = true, scale = 3600 }, -- kg/h
  ["ENG ANTI ICE"]                   = { dref = "sim/cockpit2/ice/ice_inlet_heat_on_per_engine", indexed = true },
  ["BLEED AIR ENGINE"]               = function() return 1 end,

  -- ---- fuel tanks (ACF: 0 LeftMain, 1 RightMain, 2 Center1, 3 Center2) ----
  ["FUEL TANK LEFT MAIN QUANTITY"]   = function() return fuel_m3(0) end,
  ["FUEL TANK RIGHT MAIN QUANTITY"]  = function() return fuel_m3(1) end,
  ["FUEL TANK LEFT AUX QUANTITY"]    = function() return 0 end,
  ["FUEL TANK RIGHT AUX QUANTITY"]   = function() return 0 end,
  ["FUEL TANK EXTERNAL1 QUANTITY"]   = function() return 0 end,
  ["PAYLOAD STATION WEIGHT"]         = function(i) return i <= 9 and xp.get("sim/flightmodel/weight/m_stations", math.max(i, 1) - 1) or 0 end,   -- X-Plane has nine

  -- ---- radios / navigation ----
  ["NAV DME"]                        = function(i) return xp.get("sim/cockpit2/radios/indicators/" .. nav(i) .. "_dme_distance_nm") * 1852 end,
  ["NAV HAS DME"]                    = function(i) return xp.get("sim/cockpit2/radios/indicators/" .. nav(i) .. "_has_dme") end,
  ["NAV HAS NAV"]                    = function(i) return xp.get("sim/cockpit2/radios/indicators/" .. nav(i) .. "_display_horizontal") end,
  ["NAV HAS LOCALIZER"]              = function(i) return (is_loc_freq(i) and xp.get("sim/cockpit2/radios/indicators/" .. nav(i) .. "_display_horizontal") > 0) and 1 or 0 end,
  ["NAV HAS GLIDE SLOPE"]            = function(i) return xp.get("sim/cockpit2/radios/indicators/" .. nav(i) .. "_display_vertical") end,
  ["NAV OBS"]                        = function(i) return xp.get("sim/cockpit2/radios/actuators/" .. nav(i) .. "_obs_deg_mag_pilot") * DEG end,
  ["NAV LOCALIZER"]                  = function(i) return xp.get("sim/cockpit/radios/" .. nav(i) .. "_course_degm") * DEG end,
  ["NAV RADIAL ERROR"]               = function(i) return xp.get("sim/cockpit2/radios/indicators/" .. nav(i) .. "_hdef_dots_pilot") * (is_loc_freq(i) and 0.8 or 2) * DEG end, -- FlyByWire's scale: LOC 0.8 deg per dot
  ["NAV GLIDE SLOPE ERROR"]          = function(i) return xp.get("sim/cockpit2/radios/indicators/" .. nav(i) .. "_vdef_dots_pilot") * 0.4 * DEG end, -- G/S 0.4 deg per dot
  ["NAV RAW GLIDE SLOPE"]            = function(i) return xp.get("sim/cockpit/radios/" .. nav(i) .. "_slope_degt") * DEG end,
  ["NAV MAGVAR"]                     = function() return variation() * DEG end,
  ["INNER MARKER"]                   = { dref = "sim/cockpit2/radios/indicators/inner_marker_lit" },
  ["MIDDLE MARKER"]                  = { dref = "sim/cockpit2/radios/indicators/middle_marker_lit" },
  ["OUTER MARKER"]                   = { dref = "sim/cockpit2/radios/indicators/outer_marker_lit" },
  ["ADF STANDBY FREQUENCY"]          = { dref = "sim/cockpit2/radios/actuators/adf1_standby_frequency_hz", scale = 1000 },
  ["COM RECEIVE"]                    = function() return 1 end,
  ["COM VOLUME"]                     = function() return 1 end,
  ["PILOT TRANSMITTER TYPE"]         = function() return 0 end,
  ["COPILOT TRANSMITTER TYPE"]       = function() return 0 end,

  -- ---- X-Plane autopilot targets (the FCU is simulated by the WASM) ----
  ["AUTOPILOT AIRSPEED HOLD VAR"]    = { dref = "sim/cockpit2/autopilot/airspeed_dial_kts_mach", scale = KT },
  ["AUTOPILOT ALTITUDE LOCK VAR"]    = { dref = "sim/cockpit2/autopilot/altitude_dial_ft", scale = FT },
  ["AUTOPILOT HEADING LOCK DIR"]     = { dref = "sim/cockpit2/autopilot/heading_dial_deg_mag_pilot", scale = DEG },
  ["AUTOPILOT VERTICAL HOLD VAR"]    = { dref = "sim/cockpit2/autopilot/vvi_dial_fpm", scale = FPM },
  ["AUTOPILOT VERTICAL HOLD"]        = function() return xp.get("sim/cockpit2/autopilot/vvi_status") > 0 and 1 or 0 end,

  -- ---- lights / ice / weather / view ----
  ["LIGHT BEACON"]                   = { dref = "sim/cockpit2/switches/beacon_on" },
  ["LIGHT STROBE"]                   = { dref = "sim/cockpit2/switches/strobe_lights_on" },
  ["LIGHT CABIN"]                    = function() return 1 end,
  ["LIGHT GLARESHIELD"]              = function() return 1 end,
  ["LIGHT PANEL ON"]                 = function() return 1 end,
  ["LIGHT PEDESTRAL ON"]             = function() return 1 end,
  ["PITOT HEAT SWITCH"]              = { dref = "sim/cockpit2/ice/ice_pitot_heat_on_pilot" },
  ["WINDSHIELD DEICE SWITCH"]        = { dref = "sim/cockpit2/ice/ice_window_heat_on" },
  ["STRUCTURAL DEICE SWITCH"]        = { dref = "sim/cockpit2/ice/ice_surfce_heat_on" },
  ["STRUCTURAL ICE PCT"]             = { dref = "sim/flightmodel/failures/frm_ice" },
  ["AMBIENT PRECIP STATE"]           = function() return xp.get("sim/weather/aircraft/precipitation_on_aircraft_ratio") > 0.05 and 4 or 2 end, -- 2 none, 4 rain
  ["AMBIENT PRECIP RATE"]            = function() return xp.get("sim/weather/aircraft/precipitation_on_aircraft_ratio") * 0.01 end, -- m of water
  ["CAMERA STATE"]                   = function() return xp.get("sim/graphics/view/view_is_external") > 0 and 3 or 2 end,
  ["INTERACTIVE POINT OPEN"]         = function() return 0 end,
  ["INTERACTIVE POINT GOAL"]         = function() return 0 end,

  -- ---- sim-level electrics (the aircraft simulates its own network) ----
  ["APU GENERATOR SWITCH"]           = { dref = "sim/cockpit2/electrical/APU_generator_on" },
  ["ELECTRICAL BATTERY VOLTAGE"]     = { dref = "sim/cockpit2/electrical/battery_voltage_actual_volts", indexed = true },
  ["ELECTRICAL BATTERY LOAD"]        = { dref = "sim/cockpit2/electrical/battery_amps", indexed = true },
  ["ELECTRICAL BATTERY BUS VOLTAGE"] = { dref = "sim/cockpit2/electrical/bus_volts", indexed = true },
  ["ELECTRICAL BATTERY BUS AMPS"]    = { dref = "sim/cockpit2/electrical/bus_load_amps", indexed = true },


  -- ---- weights / tanks / gear details ----
  ["FLAPS HANDLE PERCENT"]           = { dref = "sim/cockpit2/controls/flap_handle_request_ratio" },
  ["FUEL TANK LEFT MAIN CAPACITY"]   = function() return tank_capacity_m3(0) end,
  ["FUEL TANK RIGHT MAIN CAPACITY"]  = function() return tank_capacity_m3(1) end,
  ["FUEL TANK CENTER CAPACITY"]      = function() return tank_capacity_m3(2) end,
  ["FUEL TANK CENTER2 CAPACITY"]     = function() return tank_capacity_m3(3) end,
  ["FUEL WEIGHT PER GALLON"]         = function() return 6.7 * 0.45359237 end, -- kg
  ["MAX GROSS WEIGHT"]               = { dref = "sim/aircraft/weight/acf_m_max" },
  ["WHEEL RPM"]                      = { dref = "sim/flightmodel2/gear/tire_rotation_speed_rad_sec", indexed = true, index_base = 0, scale = 60 / (2 * math.pi) },
  ["CONTACT POINT COMPRESSION"]      = function(i) return math.min(1, xp.get("sim/flightmodel2/gear/tire_vertical_deflection_mtr", i) / 0.3) end,
  ["PUSHBACK ATTACHED"]              = function() return 0 end,
  ["PUSHBACK AVAILABLE"]             = function() return 0 end,

  -- display / panel brightness knobs: full until the cockpit knobs drive them
  ["LIGHT POTENTIOMETER"]            = function() return 1 end,

  -- ---- A380X additions (the FlyByWire modules' work list, probe of the 2024.1.0 package) ----
  ["PRESSURE ALTITUDE"]              = { dref = "sim/flightmodel2/position/pressure_altitude", scale = FT },
  ["SIMULATION RATE"]                = { dref = "sim/time/sim_speed_actual" },
  -- systems.wasm asks for slugs per cubic foot, a unit the host does not know and hands over as it is: with kg/m3 the
  -- air pressed 515 times too hard on the surfaces, whose jacks then took all green and yellow pressure above 110 kt.
  -- (fbw.wasm asks for kg/m3, but does not use the value.)
  ["AMBIENT DENSITY"]                = { dref = "sim/weather/rho", scale = 1 / 515.3788 },
  ["AMBIENT IN CLOUD"]               = function() return 0 end,
  -- MSFS world wind components: X east, Y up, Z north; X-Plane local: x east, y up, z south
  ["AMBIENT WIND X"]                 = function() return (earth("sim/weather/aircraft/wind_now_", "_msc")) end,
  ["AMBIENT WIND Y"]                 = { dref = "sim/weather/aircraft/wind_now_y_msc" },
  ["AMBIENT WIND Z"]                 = function() return select(2, earth("sim/weather/aircraft/wind_now_", "_msc")) end,
  ["RELATIVE WIND VELOCITY BODY Z"]  = { dref = "sim/flightmodel/position/true_airspeed" },
  ["AI AUTOTRIM ACTIVE"]             = function() return 0 end,
  ["AI CONTROLS"]                    = function() return 0 end,
  ["ASSISTANCE LANDING ENABLED"]     = function() return 0 end,
  ["ASSISTANCE TAKEOFF ENABLED"]     = function() return 0 end,
  ["UNLIMITED FUEL"]                 = function() return 0 end,
  ["ANTISKID BRAKES ACTIVE"]         = function() return 1 end,
  ["SURFACE TYPE"]                   = function() return 0 end,                   -- concrete
  ["PUSHBACK STATE"]                 = function() return 3 end,                   -- no pushback
  ["PUSHBACK WAIT"]                  = function() return 0 end,
  -- aerodynamic constants FBW reads (A380-842, in base units)
  ["STALL ALPHA"]                    = function() return 15.5 * DEG end,
  ["ZERO LIFT ALPHA"]                = function() return -2.5 * DEG end,
  ["LINEAR CL ALPHA"]                = function() return 5.6 end,                 -- per radian
  ["TOTAL WEIGHT PITCH MOI"]         = function() return 5.2e7 end,               -- slug ft2
  ["TOTAL WEIGHT YAW MOI"]           = function() return 1.0e8 end,
  ["BETA DOT"]                       = function() return 0 end,
  ["STRUCT BODY ROTATION VELOCITY"]  = function() return 0 end, -- the host sends ROTATION VELOCITY BODY X / Y / Z
  ["STRUCT BODY ROTATION ACCELERATION"] = function() return 0 end,
  -- gear (MSFS CENTER = nose, LEFT / RIGHT = mains) and wheels
  ["GEAR CENTER POSITION"]           = { dref = "sim/flightmodel2/gear/deploy_ratio", indexed = true, index_base = 0 },
  ["GEAR LEFT POSITION"]             = function() return xp.get("sim/flightmodel2/gear/deploy_ratio", 1) end,
  ["GEAR RIGHT POSITION"]            = function() return xp.get("sim/flightmodel2/gear/deploy_ratio", 2) end,
  ["CENTER WHEEL ROTATION ANGLE"]    = function() return 0 end,
  ["LEFT WHEEL ROTATION ANGLE"]      = function() return 0 end,
  ["RIGHT WHEEL ROTATION ANGLE"]     = function() return 0 end,
  ["SPOILERS LEFT POSITION"]         = function() return xp.get("sim/flightmodel2/controls/speedbrake_ratio") end,
  ["SPOILERS RIGHT POSITION"]        = function() return xp.get("sim/flightmodel2/controls/speedbrake_ratio") end,
  -- engines (4; MSFS indices 1..4)
  ["GENERAL ENG OIL PRESSURE"]       = { dref = "sim/cockpit2/engine/indicators/oil_pressure_psi", indexed = true, scale = 6894.757 },
  ["GENERAL ENG OIL TEMPERATURE"]    = { dref = "sim/cockpit2/engine/indicators/oil_temperature_deg_C", indexed = true, offset = 273.15 },
  ["GENERAL ENG STARTER"]            = { dref = "sim/flightmodel2/engines/starter_is_running", indexed = true },
  ["GENERAL ENG MASTER ALTERNATOR"]  = function() return 1 end,
  ["GENERAL ENG THROTTLE MANAGED MODE"] = function() return 0 end,
  ["TURB ENG IGNITION SWITCH EX1"]   = function() return 1 end,                   -- NORM
  ["TURB ENG JET THRUST"]            = function(i) return xp.get("sim/flightmodel/engine/POINT_thrust", math.max(i, 1) - 1) / 4.448222 * 0.45359237 end, -- N -> lbf, as kg-equivalent mass base
  ["ENG ON FIRE"]                    = function() return 0 end,
  -- APU and bleed (the A380X plugin's APU)
  ["APU SWITCH"]                     = { dref = "a380x/xp12/apu/master_on" },
  ["BLEED AIR APU"]                  = { dref = "sim/cockpit2/bleedair/actuators/apu_bleed" },
  -- autopilot (FBW computes its own; X-Plane's state as input only)
  ["AUTOPILOT MASTER"]               = { dref = "sim/cockpit2/autopilot/servos_on" },
  ["AUTOTHROTTLE ACTIVE"]            = { dref = "sim/cockpit2/autopilot/autothrottle_on" },
  ["AUTOPILOT FLIGHT DIRECTOR ACTIVE"] = function() return xp.get("sim/cockpit2/autopilot/flight_director_mode") > 0 and 1 or 0 end,
  ["AUTOPILOT MANAGED SPEED IN MACH"] = function() return 0 end,
  ["AUTOPILOT SPEED SLOT INDEX"]     = function() return 1 end,
  ["KOHLSMAN SETTING STD"]           = function() return 0 end,
  -- GPS (FBW's FMS is the JS one; MSFS's GPS is unused)
  ["GPS COURSE TO STEER"]            = function() return 0 end,
  ["GPS IS ACTIVE FLIGHT PLAN"]      = function() return 0 end,
  ["GPS WP CROSS TRK"]               = function() return 0 end,
  ["GPS WP TRACK ANGLE ERROR"]       = function() return 0 end,
  -- ---- the A380X cockpit as FlyByWire reads it, and FlyByWire's outputs for the systems it owns (2026-12-01) ----
  -- Later entries replace the generic ones above. `owner`: written to X-Plane only while a380x/wasm/owns has it.
  -- ENG MASTER (X-Plane mixture, the cockpit switch): the FADEC reads it as the MSFS starter switch.
  ["GENERAL ENG STARTER"]            = function(i) return xp.get("sim/cockpit2/engine/actuators/mixture_ratio", math.max(i, 1) - 1) >= 0.5 and 1 or 0 end,
  -- ENG START selector, 0 CRANK 1 NORM 2 IGN START (MSFS: same numbers)
  ["TURB ENG IGNITION SWITCH EX1"]   = function() return xp.exists("a380x/xp12/eng_start/selector") and xp.get("a380x/xp12/eng_start/selector") or 1 end,
  ["TURB ENG IGNITION SWITCH"]       = function() return xp.exists("a380x/xp12/eng_start/selector") and xp.get("a380x/xp12/eng_start/selector") or 1 end,
  -- ELEC GEN / APU GEN A, B pushbuttons (systems.wasm copies these into its OVHD_ELEC_*_GEN_* pushbuttons)
  ["GENERAL ENG MASTER ALTERNATOR"]  = function(i) return xp.exists("a380x/xp12/elec/pb/gen1") and xp.get("a380x/xp12/elec/pb/gen" .. math.max(i, 1)) or 1 end,
  ["APU GENERATOR SWITCH"]           = function(i) return xp.exists("a380x/xp12/elec/pb/apu_gen_a") and xp.get(i == 2 and "a380x/xp12/elec/pb/apu_gen_b" or "a380x/xp12/elec/pb/apu_gen_a") or 1 end,
  ["STRUCTURAL DEICE SWITCH"]        = { dref = "sim/cockpit2/ice/ice_surface_hot_bleed_air_on" },
  ["ANTISKID BRAKES ACTIVE"]         = function() return xp.exists("a380x/xp12/center_right/antiskid_on") and xp.get("a380x/xp12/center_right/antiskid_on") or 1 end,
  -- Thrust: FlyByWire's FADEC / A/THR throttle (0..1 of the lever travel) commands X-Plane's engines through
  -- ENGN_thro_use (systems.lua holds override_throttles while it owns the engines); else the pilot's handle.
  ["GENERAL ENG THROTTLE LEVER POSITION"] = {
    owner = "engines",
    get = function(i)
      if owns("engines") then return xp.get("sim/flightmodel/engine/ENGN_thro_use", math.max(i, 1) - 1) end
      return xp.get("sim/cockpit2/engine/actuators/throttle_ratio", math.max(i, 1) - 1)
    end,
    set = function(i, v)
      -- reverse: FlyByWire's lever position is negative; X-Plane's reverse (prop_mode 3, set by the cockpit lever)
      -- takes the magnitude
      xp.set("sim/flightmodel/engine/ENGN_thro_use", math.min(1, math.abs(v)), math.max(i, 1) - 1)
    end,
  },
  -- The FCU (FlyByWire v2024.1 keeps its FCU in JavaScript: this cockpit's FCU is the FCU; fcu.js's targets)
  ["AUTOPILOT AIRSPEED HOLD VAR"]    = function() return (xp.exists("a380x/xp12/fcu/selected_speed") and xp.get("a380x/xp12/fcu/selected_speed") or xp.get("sim/cockpit2/autopilot/airspeed_dial_kts_mach")) * KT end,
  ["AUTOPILOT MACH HOLD VAR"]        = function() return xp.get("a380x/xp12/fcu/selected_mach") end,
  ["AUTOPILOT ALTITUDE LOCK VAR"]    = function() return (xp.exists("a380x/xp12/fcu/selected_altitude") and xp.get("a380x/xp12/fcu/selected_altitude") or xp.get("sim/cockpit2/autopilot/altitude_dial_ft")) * FT end,
  ["AUTOPILOT HEADING LOCK DIR"]     = function() return (xp.exists("a380x/xp12/fcu/selected_heading") and xp.get("a380x/xp12/fcu/selected_heading") or xp.get("sim/cockpit2/autopilot/heading_dial_deg_mag_pilot")) * DEG end,
  ["AUTOPILOT VERTICAL HOLD VAR"]    = function() return xp.get("a380x/xp12/fcu/selected_vertical_speed") * FPM end,
  ["AUTOPILOT SPEED SLOT INDEX"]     = function() return xp.get("a380x/xp12/fcu/speed_managed") ~= 0 and 2 or 1 end,
  ["AUTOPILOT MANAGED SPEED IN MACH"] = function() return xp.get("a380x/xp12/fcu/mach_mode") ~= 0 and 1 or 0 end,
  ["AUTOPILOT FLIGHT DIRECTOR ACTIVE"] = function() return xp.exists("a380x/xp12/fcu/fd_active") and xp.get("a380x/xp12/fcu/fd_active") or (xp.get("sim/cockpit2/autopilot/flight_director_mode") > 0 and 1 or 0) end,
  -- X-Plane's AP is not the AFS: FlyByWire's own state
  ["AUTOPILOT MASTER"]               = function() return fbw.get("A32NX_AUTOPILOT_ACTIVE") or 0 end,
  ["AUTOTHROTTLE ACTIVE"]            = function() return (fbw.get("A32NX_AUTOTHRUST_STATUS") or 0) > 1.5 and 1 or 0 end,
  -- Gear handle: the cockpit lever (FlyByWire's request drives it while FlyByWire owns the gear, A380XAvionics)
  ["GEAR HANDLE POSITION"]           = { dref = "sim/cockpit2/controls/gear_handle_down" },
  -- Speed brake handle: A380XAvionics writes X-Plane's handle (from FlyByWire's spoilers when they own them)
  ["SPOILERS HANDLE POSITION"]       = { dref = "sim/cockpit2/controls/speedbrake_ratio" },
}
