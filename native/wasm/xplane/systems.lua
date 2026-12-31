-- systems.lua (plugins/A380XWasm): the A380X's X-Plane cockpit and X-Plane itself <-> FlyByWire's WASM modules,
-- per system (docs/WASM_TAKEOVER_PLAN.md). Edit and restart the aircraft; no rebuild.
--
--   inputs(dt)   every frame before the modules: cockpit switches -> FlyByWire's L:vars and K: events
--   outputs(dt)  every frame after them: FlyByWire -> X-Plane, for the systems it owns (owns("..."))
--   events       X-Plane's reaction to a sim event a module fires (or the cockpit fires and no module masks)
--
-- API: xp.get/set/exists/command/begin/finish, sim.get/set (MSFS state X-Plane has no dataref for, base units),
-- fbw.get/set (L:vars), fbw.event(name, d0, d1, ...), owns(system), log(...). See crates/a380x-wasm/src/shared.rs.
-- A380XAvionics sends what it holds internally itself (thrust lever TLA, flap lever, speed brake lever, AUTO BRK,
-- tiller, gear lever, FCU modes, FMS guidance: a380x_wasm_link.h); this file covers the switches that are datarefs.
-- Sources: the cockpit map (A380X cockpit controls vs FlyByWire v2024.1.0's own cockpit behaviours and modules).

local GAL = 0.003785411784          -- m³
local FUEL_KG_M3 = 6.7 * 0.45359237 / GAL   -- MSFS jet fuel density (FlyByWire's FUEL WEIGHT PER GALLON)

-- ---------------------------------------------------------------- helpers
local present, recheck = {}, 0
local function has(d)
  local p = present[d]
  if p == nil then p = xp.exists(d); present[d] = p end
  return p
end
local function get(d, i) return has(d) and xp.get(d, i) or nil end
local function on(v) return (v and v ~= 0) and 1 or 0 end

-- write an L:var only when FlyByWire's value differs (the cockpit is the switch)
local function lvar(name, v)
  if v == nil then return end
  if fbw.get(name) ~= v then fbw.set(name, v) end
end

-- a K: event when the cockpit value changes (first frame included: FlyByWire takes the cockpit's state)
local last = {}
local function on_change(key, v, fire)
  if v == nil then return end
  if last[key] ~= v then last[key] = v; fire(v) end
end

-- ---------------------------------------------------------------- cockpit -> FlyByWire L:vars
local P = "a380x/xp12/ovhd/pb/"
local E = "a380x/xp12/elec/pb/"
-- temperature knobs: 0..1 in our cockpit, 0..300 (cabin 0..400, both ends PURS SEL) in FlyByWire's
local function knob(name, scale, last_value)
  local v = get("a380x/xp12/cockpit/" .. name)
  return v and math.max(0, math.min(last_value, v * scale))
end
local mirror = {
  -- ELEC
  { "A32NX_OVHD_ELEC_BAT_1_PB_IS_AUTO",   function() return get(E .. "bat1") end },
  { "A32NX_OVHD_ELEC_BAT_2_PB_IS_AUTO",   function() return get(E .. "bat2") end },
  { "A32NX_OVHD_ELEC_BAT_ESS_PB_IS_AUTO", function() return get(E .. "bat_ess") end },
  { "A32NX_OVHD_ELEC_BAT_APU_PB_IS_AUTO", function() return get(E .. "bat_apu") end },
  { "A32NX_OVHD_ELEC_BUS_TIE_PB_IS_AUTO", function() return get(E .. "bus_tie") end },
  { "A32NX_OVHD_ELEC_AC_ESS_FEED_PB_IS_NORMAL", function() return get(E .. "ac_ess_feed") end },
  { "A32NX_OVHD_ELEC_GALY_AND_CAB_PB_IS_AUTO", function()
      local g, p = get(E .. "galley"), get(E .. "pax_sys"); if g == nil then return nil end
      return on(g) * on(p or 1) end },
  { "A32NX_OVHD_ELEC_COMMERCIAL_PB_IS_ON", function()
      local a, b = get(E .. "comm1"), get(E .. "comm2"); if a == nil then return nil end
      return on(a) * on(b or 1) end },
  -- A380XAvionics has the RAT (docs/RAT.md). FlyByWire's, which never goes in again, gets the press while ours comes out
  -- in flight, so that its own network lives on too; nothing on the ground.
  { "A32NX_OVHD_EMER_ELEC_RAT_AND_EMER_GEN_IS_PRESSED", function()
      local s = get("a380x/xp12/elec/rat/state"); if s == nil then return get(E .. "rat_man_on") end
      return on(s == 1 and (get("sim/flightmodel/failures/onground_any") or 0) == 0) end },
  -- APU (START: FlyByWire clears it at AVAIL; only the press is sent, below)
  { "A32NX_OVHD_APU_MASTER_SW_PB_IS_ON", function() return get("a380x/xp12/apu/master_on") end },
  -- AIR
  { "A32NX_OVHD_PNEU_APU_BLEED_PB_IS_ON", function() return get("sim/cockpit2/bleedair/actuators/apu_bleed") end },
  { "A32NX_OVHD_COND_PACK_1_PB_IS_ON", function() return get("sim/cockpit2/bleedair/actuators/pack_left") end },
  { "A32NX_OVHD_COND_PACK_2_PB_IS_ON", function() return get("sim/cockpit2/bleedair/actuators/pack_right") end },
  { "A32NX_KNOB_OVHD_AIRCOND_XBLEED_Position", function() local v = get("a380x/xp12/cockpit/xbleed"); return v and math.floor(v + 0.5) end },
  { "A32NX_KNOB_OVHD_AIRCOND_PACKFLOW_Position", function()   -- integers only (0 MAN, 1 LO, 2 NORM, 3 HI)
      local v = get("a380x/xp12/cockpit/pack_flow"); if v == nil then return nil end
      return math.max(0, math.min(3, math.floor(v * 3 + 0.5))) end },
  { "A32NX_OVHD_COND_CKPT_SELECTOR_KNOB", function() return knob("cockpit_temp", 300, 300) end },
  { "A32NX_OVHD_COND_CABIN_SELECTOR_KNOB", function() return knob("fwd_cabin_temp", 400, 400) end },
  { "A32NX_OVHD_CARGO_AIR_FWD_SELECTOR_KNOB", function() return knob("fwd_cargo_temp", 300, 300) end },
  { "A32NX_OVHD_CARGO_AIR_BULK_SELECTOR_KNOB", function() return knob("bulk_temp", 350, 300) end },
  { "A32NX_OVHD_COND_HOT_AIR_1_PB_IS_ON", function() return get(P .. "hot_air1") end },
  { "A32NX_OVHD_COND_HOT_AIR_2_PB_IS_ON", function() return get(P .. "hot_air2") end },
  { "A32NX_OVHD_COND_RAM_AIR_PB_IS_ON", function() return get(P .. "ram_air") end },
  { "A32NX_OVHD_CARGO_AIR_ISOL_VALVES_FWD_PB_IS_ON", function() return get(P .. "cargo_fwd_isol") end },
  { "A32NX_OVHD_CARGO_AIR_ISOL_VALVES_BULK_PB_IS_ON", function() return get(P .. "cargo_bulk_isol") end },
  { "A32NX_OVHD_CARGO_AIR_HEATER_PB_IS_ON", function() return get(P .. "cargo_heater") end },
  { "A32NX_OVHD_VENT_CAB_FANS_PB_IS_ON", function() return get(P .. "cab_fans") end },
  { "A32NX_OVHD_VENT_AIR_EXTRACT_PB_IS_ON", function() return get(P .. "cab_air_extract") end },
  { "A32NX_OVHD_PRESS_MAN_ALTITUDE_PB_IS_AUTO", function() local v = get(P .. "press_man_alt"); return v and 1 - on(v) end },
  { "A32NX_OVHD_PRESS_MAN_VS_CTL_PB_IS_AUTO", function() local v = get(P .. "press_man_vs"); return v and 1 - on(v) end },
  -- what the TRGT knobs ask for in MAN (a380x_switch_effects.inc: they start at what the cabin has)
  { "A32NX_OVHD_PRESS_MAN_ALTITUDE_KNOB", function() return get("a380x/xp12/air/cabin_alt_target_ft") end },
  { "A32NX_OVHD_PRESS_MAN_VS_CTL_KNOB", function() return get("a380x/xp12/air/cabin_vs_target_fpm") end },
  { "A32NX_OVHD_PRESS_DITCHING_PB_IS_ON", function() return get(P .. "ditching") end },
  -- FIRE pushbuttons, 1 = released: bleed air, generator and hydraulic fire valve of the engine; the APU stops
  { "A32NX_FIRE_BUTTON_APU", function() local v = get("a380x/xp12/fire/apu_pb"); return v and (v > 0.5 and 1 or 0) end },
  -- ENG (cockpit-only in v2024.1, kept for the displays)
  { "A32NX_ENGMANSTARTALTN_TOGGLE", function() return get(P .. "man_start_altn") end },
  -- PRIM / SEC
  { "A32NX_PRIM_1_PUSHBUTTON_PRESSED", function() return get(P .. "prim1") end },
  { "A32NX_PRIM_2_PUSHBUTTON_PRESSED", function() return get(P .. "prim2") end },
  { "A32NX_PRIM_3_PUSHBUTTON_PRESSED", function() return get(P .. "prim3") end },
  { "A32NX_SEC_1_PUSHBUTTON_PRESSED", function() return get(P .. "sec1") end },
  { "A32NX_SEC_2_PUSHBUTTON_PRESSED", function() return get(P .. "sec2") end },
  { "A32NX_SEC_3_PUSHBUTTON_PRESSED", function() return get(P .. "sec3") end },
  -- lamps test
  { "A32NX_OVHD_INTLT_ANN", function() return get("a380x/xp12/ovhd/ann_lt") end },
}
for n = 1, 4 do
  mirror[#mirror + 1] = { "A32NX_OVHD_ELEC_EXT_PWR_" .. n .. "_PB_IS_ON", function() return get(E .. "ext" .. n) end }
  mirror[#mirror + 1] = { "A32NX_EXT_PWR_AVAIL:" .. n, function() return get("a380x/xp12/elec/ext/avail" .. n) end }
  mirror[#mirror + 1] = { "A32NX_OVHD_ELEC_IDG_" .. n .. "_PB_IS_RELEASED", function() local v = get(E .. "drive" .. n); return v and on(v) end }
  mirror[#mirror + 1] = { "A32NX_OVHD_PNEU_ENG_" .. n .. "_BLEED_PB_IS_AUTO", function() return get("sim/cockpit2/bleedair/actuators/engine_bleed_sov", n - 1) end }
  for _, ab in ipairs({ "A", "B" }) do
    mirror[#mirror + 1] = { "A32NX_OVHD_HYD_ENG_" .. n .. ab .. "_PUMP_PB_IS_AUTO", function() return get(P .. "hyd_eng" .. n .. ab:lower()) end }
  end
  mirror[#mirror + 1] = { "A32NX_OVHD_HYD_ENG_" .. n .. "AB_PUMP_DISC_PB_IS_AUTO", function() local v = get(P .. "hyd_eng" .. n .. "_disc"); return v and 1 - on(v) end }
  mirror[#mirror + 1] = { "A32NX_ENGMANSTART" .. n .. "_TOGGLE", function() return get(P .. "man_start" .. n) end }
  mirror[#mirror + 1] = { "A32NX_OVHD_FADEC_" .. n, function() return get(P .. "fadec" .. n) end }
  mirror[#mirror + 1] = { "A32NX_FIRE_BUTTON_ENG" .. n, function() local v = get("a380x/xp12/engine/fire_pushbutton", n - 1); return v and on(v) end }
end
for _, s in ipairs({ "g", "y" }) do
  for _, ab in ipairs({ "a", "b" }) do
    local tag = s:upper() .. ab:upper()
    mirror[#mirror + 1] = { "A32NX_OVHD_HYD_EPUMP" .. tag .. "_ON_PB_IS_AUTO", function() local v = get(P .. "hyd_" .. s .. "_elec_" .. ab .. "_on"); return v and 1 - on(v) end }
    mirror[#mirror + 1] = { "A32NX_OVHD_HYD_EPUMP" .. tag .. "_OFF_PB_IS_AUTO", function() return get(P .. "hyd_" .. s .. "_elec_" .. ab) end }
  end
end
for n = 1, 3 do
  mirror[#mirror + 1] = { "A32NX_OVHD_ADIRS_IR_" .. n .. "_MODE_SELECTOR_KNOB", function() local v = get("a380x/xp12/adirs/ir" .. n .. "_mode"); return v and math.floor(v + 0.5) end }
  -- IR / ADR pushbuttons: on unless latched OFF (the lamp dataref reads 0 unpowered, the latch is what counts)
  mirror[#mirror + 1] = { "A32NX_OVHD_ADIRS_IR_" .. n .. "_PB_IS_ON", function() local v = get("a380x/xp12/adirs/ir" .. n .. "_off"); return v and 1 - on(v) end }
  mirror[#mirror + 1] = { "A32NX_OVHD_ADIRS_ADR_" .. n .. "_PB_IS_ON", function() local v = get("a380x/xp12/adirs/adr" .. n .. "_off"); return v and 1 - on(v) end }
end

-- X BLEED: FlyByWire's valves only move in AUTO (v2024.1.0); CLOSE and OPEN hold them where they are. When the pilot
-- turns the selector there, one frame of AUTO with ENG 1 BLEED off opens them, with nothing to feed closes them.
local xbleed_was = 1
local function xbleed_inputs()
  local v = get("a380x/xp12/cockpit/xbleed"); if v == nil then return end
  v = math.floor(v + 0.5)
  if v ~= xbleed_was and v ~= 1 then
    lvar("A32NX_KNOB_OVHD_AIRCOND_XBLEED_Position", 1)
    for n = 1, 4 do lvar("A32NX_OVHD_PNEU_ENG_" .. n .. "_BLEED_PB_IS_AUTO", (v == 2 and n == 1) and 0 or 1) end
    if v == 0 then lvar("A32NX_OVHD_PNEU_APU_BLEED_PB_IS_ON", 0) end
  end
  xbleed_was = v
end

-- ---------------------------------------------------------------- the FCU (fcu.js's L:vars; A380XAvionics is the FCU)
local F = "a380x/xp12/fcu/"
local function fcu()
  if not has(F .. "selected_heading") then return end
  lvar("A32NX_AUTOPILOT_HEADING_SELECTED", xp.get(F .. "heading_managed") ~= 0 and -1 or xp.get(F .. "selected_heading"))
  lvar("A32NX_AUTOPILOT_VS_SELECTED", xp.get(F .. "selected_vertical_speed"))
  lvar("A32NX_AUTOPILOT_FPA_SELECTED", xp.get(F .. "selected_fpa"))
  lvar("A32NX_TRK_FPA_MODE_ACTIVE", on(xp.get(F .. "trk_fpa")))
  lvar("A32NX_PUSH_TRUE_REF", on(xp.get(F .. "true_heading")))
  lvar("A32NX_METRIC_ALT_TOGGLE", on(xp.get(F .. "metric_altitude")))
  lvar("XMLVAR_Autopilot_Altitude_Increment", xp.get(F .. "altitude_step_ft") >= 500 and 1000 or 100)
end

-- ---------------------------------------------------------------- fuel: pumps, valves (MSFS fuel system, fuel.rs)
-- feed pumps MAIN = X-Plane's engine fuel pump n (index 2n-1), STBY = feedn_stby (2n); transfer pumps by tank
local transfer_pumps = {
  { 9, "outer_tk_left" }, { 10, "mid_tk_left_fwd" }, { 11, "mid_tk_left_aft" }, { 12, "inr_tk_left_fwd" },
  { 13, "inr_tk_left_aft" }, { 14, "outer_tk_right" }, { 15, "mid_tk_right_fwd" }, { 16, "mid_tk_right_aft" },
  { 17, "inr_tk_right_fwd" }, { 18, "inr_tk_right_aft" }, { 19, "trim_tk_left" }, { 20, "trim_tk_right" },
}
local function pump(index, v) on_change("pump" .. index, on(v), function(s) fbw.event("FUELSYSTEM_PUMP_SET", index, s) end) end
local function fuel_inputs()
  for n = 1, 4 do
    local main = get("sim/cockpit2/engine/actuators/fuel_pump_on", n - 1)
    if main ~= nil then pump(2 * n - 1, main) end
    local stby = get(P .. "feed" .. n .. "_stby")
    if stby ~= nil then pump(2 * n, stby) elseif main ~= nil then pump(2 * n, main) end
    -- ENG MASTER and the FIRE pushbutton: the engine's LP valve (Valve.n)
    local m = get("sim/cockpit2/engine/actuators/mixture_ratio", n - 1)
    if m ~= nil then
      local fire = on(get("a380x/xp12/engine/fire_pushbutton", n - 1))
      on_change("lp" .. n, (m >= 0.5 and fire == 0) and 1 or 0, function(s) fbw.event(s == 1 and "FUELSYSTEM_VALVE_OPEN" or "FUELSYSTEM_VALVE_CLOSE", n) end)
    end
    -- X FEED n: Valve.45+n
    local x = get(P .. "xfeed" .. n)
    if x ~= nil then
      on_change("xfeed" .. n, on(x), function(s) fbw.event(s == 1 and "FUELSYSTEM_VALVE_OPEN" or "FUELSYSTEM_VALVE_CLOSE", 45 + n) end)
    end
  end
  for _, tp in ipairs(transfer_pumps) do
    local v = get(P .. tp[2])
    if v ~= nil then pump(tp[1], v) end
  end
end

-- X-Plane's tanks (ACF: 0 centre wing, 1..4 main 1..4, 5/6 left / right outer, 7 trim) <-> FlyByWire's 11 tanks.
-- Not owned: X-Plane's quantities are FlyByWire's. Owned: FlyByWire's fuel system (its FADEC burns, the pumps
-- move fuel) is X-Plane's; an outside change (fuel loaded from the flyPad or X-Plane's menu) is taken over.
local FEED23 = 7753.2 * GAL * FUEL_KG_M3   -- kg a feed tank 2/3 holds; the rest of X-Plane's main 2/3 is the inner tank
local function xp_tanks()
  local m = {}
  for k = 0, 7 do m[k] = math.max(0, xp.get("sim/flightmodel/weight/m_fuel", k)) end
  return m
end
-- A jump (fuel loaded) reads to FlyByWire's FADEC as a refuel from its flyPad (instant rate); otherwise it takes it
-- for "UI tampering" (> 661 lb/s) and puts its previous quantities back every frame. The same word starts the
-- refuelling of its systems, which fills up to FUEL_DESIRED: what was loaded, or the fuel of the start comes back.
local refuel_frames = 0
local function fbw_from_xp(m)
  local q = { m[5], m[1], 0.5 * m[0], math.max(0, m[2] - FEED23), math.min(m[2], FEED23),
              math.min(m[3], FEED23), math.max(0, m[3] - FEED23), 0.5 * m[0], m[4], m[6], m[7] }
  local jump, total = 0, 0
  for n = 1, 11 do
    local before = (sim.get("FUELSYSTEM TANK QUANTITY", n) or 0) * FUEL_KG_M3
    jump = math.max(jump, math.abs(q[n] - before))
    sim.set("FUELSYSTEM TANK QUANTITY", q[n] / FUEL_KG_M3, n)
    total = total + q[n]
  end
  fbw.set("A32NX_FUEL_DESIRED", total)
  if jump > 5 then refuel_frames = 3 end
end
local function refuel_flag()
  if refuel_frames > 0 then
    refuel_frames = refuel_frames - 1
    fbw.set("A32NX_EFB_REFUEL_RATE_SETTING", 2)
    fbw.set("A32NX_REFUEL_STARTED_BY_USR", 1)
  elseif fbw.get("A32NX_REFUEL_STARTED_BY_USR") == 1 then
    fbw.set("A32NX_REFUEL_STARTED_BY_USR", 0)
  end
end
local function xp_from_fbw()
  local q = {}
  for n = 1, 11 do q[n] = (sim.get("FUELSYSTEM TANK QUANTITY", n) or 0) * FUEL_KG_M3 end
  return { [0] = q[3] + q[8], q[2], q[4] + q[5], q[6] + q[7], q[9], q[1], q[10], q[11] }
end
-- What the pilot moves himself with the transfer pushbuttons in MAN, EMER OUTR TK XFR and JETTISON (kg/s a tank,
-- a380x_fuel_panel.h): FlyByWire's fuel system has no logic for them.
local function pilot_transfers(dt)
  for n = 1, 11 do
    local flow = get("a380x/xp12/fuel/transfer_kgs", n - 1)
    if flow and flow ~= 0 then
      sim.set("FUELSYSTEM TANK QUANTITY", math.max(0, (sim.get("FUELSYSTEM TANK QUANTITY", n) or 0) + flow * dt / FUEL_KG_M3), n)
    end
  end
end
-- FlyByWire's own split of X-Plane's tanks, for the FUEL page and the panel's logic
local function publish_tanks()
  if not has("a380x/xp12/fuel/fbw_tank_kg") then return end
  for n = 1, 11 do xp.set("a380x/xp12/fuel/fbw_tank_kg", (sim.get("FUELSYSTEM TANK QUANTITY", n) or 0) * FUEL_KG_M3, n - 1) end
end
local fuel_written = nil
local fuel_quiet = 60   -- s since the last change from outside: one line in Log.txt for one refuelling
local function fuel_outputs(dt)
  local m = xp_tanks()
  if not owns("fuel") then
    fbw_from_xp(m)
    fuel_written = nil
    return
  end
  if fuel_written then
    -- someone else changed X-Plane's fuel since our last write: more than X-Plane's own burn of one frame, and with
    -- all engines off any step of a slow refuelling (0.02 kg: the rounding of X-Plane's numbers)
    local outside, own = 0, 0.02
    for n = 0, 3 do if on(xp.get("sim/flightmodel2/engines/engine_is_burning_fuel", n)) == 1 then own = 50 end end
    for k = 0, 7 do outside = math.max(outside, math.abs(m[k] - fuel_written[k])) end
    fuel_quiet = fuel_quiet + dt
    if outside > own then
      fbw_from_xp(m)
      if fuel_quiet > 10 then log("fuel: X-Plane's tanks changed from outside: FlyByWire takes them") end
      fuel_quiet = 0
    end
  else
    fbw_from_xp(m)   -- take-over: X-Plane's fuel load
  end
  pilot_transfers(dt)
  publish_tanks()
  local w = xp_from_fbw()
  for k = 0, 7 do xp.set("sim/flightmodel/weight/m_fuel", w[k], k) end
  fuel_written = w
end

-- ---------------------------------------------------------------- engines
local throttles_held = false
local function engine_outputs()
  -- FlyByWire's throttle (simvars.lua GENERAL ENG THROTTLE LEVER POSITION) needs X-Plane's throttle override
  if owns("engines") then
    if xp.get("sim/operation/override/override_throttles") == 0 then xp.set("sim/operation/override/override_throttles", 1) end
    throttles_held = true
  elseif throttles_held then
    xp.set("sim/operation/override/override_throttles", 0)
    throttles_held = false
  end
end

-- ---------------------------------------------------------------- brakes
-- systems.wasm re-fires AXIS_LEFT/RIGHT_BRAKE_SET every tick with its brake force (pedals, autobrake, antiskid,
-- parking): X-Plane gets what the pilot's pedals don't already apply.
local brake_force = { 0, 0 }
local brakes_held = false
local function brake_inputs()
  -- the parking brake lever: systems.wasm keeps PARK_BRAKE_LEVER_POS itself (it rewrites the L:var every tick from
  -- its own state) and takes the lever only from its (masked) parking brake events
  local pb = get("sim/flightmodel/controls/parkbrake")
  if pb ~= nil then on_change("parkbrake", pb >= 0.5 and 1 or 0, function(v) fbw.event("PARKING_BRAKE_SET", v) end) end
  -- the pilot's pedals to FlyByWire (32k position: -16384 released .. 16384 full)
  local l, r = get("sim/cockpit2/controls/left_brake_ratio"), get("sim/cockpit2/controls/right_brake_ratio")
  if l ~= nil then on_change("pedal_l", math.floor(l * 100 + 0.5), function(v) fbw.event("AXIS_LEFT_BRAKE_SET", math.floor(v / 100 * 32768 - 16384)) end) end
  if r ~= nil then on_change("pedal_r", math.floor(r * 100 + 0.5), function(v) fbw.event("AXIS_RIGHT_BRAKE_SET", math.floor(v / 100 * 32768 - 16384)) end) end
end
-- Not while X-Plane's parking brake is set: the A380's .acf traps brake pressure for the parking brake
-- (acf _hyd_park_brake_trap 1), so FlyByWire's force (which includes its own parking brake) added then was trapped
-- and X-Plane's parking brake set itself again after release (user report 2026-12-01). X-Plane's parking brake
-- holds the aircraft itself.
local function brake_outputs()
  if owns("brakes") then
    local parked = (xp.get("sim/flightmodel/controls/parkbrake") or 0) >= 0.01
    local l = parked and 0 or math.max(0, brake_force[1] - (xp.get("sim/cockpit2/controls/left_brake_ratio") or 0))
    local r = parked and 0 or math.max(0, brake_force[2] - (xp.get("sim/cockpit2/controls/right_brake_ratio") or 0))
    xp.set("sim/flightmodel/controls/l_brake_add", l)
    xp.set("sim/flightmodel/controls/r_brake_add", r)
    brakes_held = true
  elseif brakes_held then
    xp.set("sim/flightmodel/controls/l_brake_add", 0)
    xp.set("sim/flightmodel/controls/r_brake_add", 0)
    brakes_held = false
  end
end
local function k32(d) return math.max(0, math.min(1, (d + 16384) / 32768)) end

-- ---------------------------------------------------------------- pitch trim (THS)
-- FlyByWire's THS deflection (systems.wasm writes ELEVATOR TRIM POSITION, degrees, + nose up: checked with the
-- flight test, docs/WASM_HOST.md) on X-Plane's stabiliser trim within the ACF's travel.
local function trim_outputs()
  if not owns("pitch_trim") then return end
  local rad = sim.get("ELEVATOR TRIM POSITION")
  if rad == nil then return end
  local deg = rad * 180 / math.pi
  local up, dn = xp.get("sim/aircraft/controls/acf_hstb_trim_up"), xp.get("sim/aircraft/controls/acf_hstb_trim_dn")
  local range = deg >= 0 and up or dn
  if not range or range < 0.5 then range = 12 end
  xp.set("sim/cockpit2/controls/elevator_trim", math.max(-1, math.min(1, deg / range)))
end

-- ---------------------------------------------------------------- APU
local function apu_inputs()
  local start = get("a380x/xp12/apu/start_on")
  if start ~= nil then
    on_change("apu_start", on(start), function(v) if v == 1 then fbw.set("A32NX_OVHD_APU_START_PB_IS_ON", 1) end end)
  end
end

-- ---------------------------------------------------------------- the air outside after a jump in height
-- FlyByWire's cabin needs its time. Put from the gate to 35,000 feet in one moment (a saved flight that is loaded, another place on
-- X-Plane's map), it lost its air through the outflow valves, which are open on the ground, and stood at 28,000 feet: a red warning
-- for ten minutes. So after such a jump the modules get the pressure that a cabin has at this height until their valves have closed,
-- and then it falls to the real one: fast at first, slower the nearer the cabin comes to what it bears (its safety valves open at
-- 9 psi), but it never stands still, because the cabin settles for the height it hears of.
-- Put from the air onto the ground, its pressure control went on cruising and pumped the cabin up on the runway (0.6 psi after four
-- minutes in Johannesburg, and rising): the ground counts for it only after a descent of half a minute, or of a whole one when it was
-- climbing. So it gets the last 500 feet of an approach. Heights and speeds on the displays come from elsewhere.
local JUMP, HOP, LATE = 3000, 300, 3                     -- Pa in one frame: 900 feet up, 80 feet down; s until pressure and wheels agree
local CLOSING, FALL, CREEP, BEARS = 12, 2500, 25, 8.8    -- s, Pa/s at most and at least, psi
local LAST, LANDING = 2000, 65                           -- Pa, s
local outside, given, closing, hanging
local aloft = LATE                                       -- s since it was in the air
local function cabin_at(pa) local p = pa / 100; return 100 * (658.85 + 0.5463 * p - 0.0002 * p * p) end   -- FlyByWire's own, for a flight that begins in the air (cabin_air.rs)
local function air_outside(dt)
  local pa, ground = get("sim/weather/aircraft/barometer_current_pas"), on(get("sim/flightmodel/failures/onground_any")) == 1
  if not pa or not (pa > 5000) then return end
  local rise = pa - (outside or pa)
  outside = pa
  if rise < -JUMP and cabin_at(pa) > pa then given, closing, hanging = cabin_at(pa), CLOSING, nil
  elseif rise > HOP and aloft < LATE then hanging = LATE end
  if hanging then
    hanging = hanging - dt
    if ground then given, closing, hanging = pa - LAST, nil, nil elseif hanging <= 0 then hanging = nil end
  end
  if given and closing then
    local psi = fbw.get("A32NX_PRESS_MAN_CABIN_DELTA_PRESSURE")
    if not psi or psi ~= psi then psi = 0 end
    if closing > 0 then closing = closing - dt
    else given = given - dt * math.max(CREEP, math.min(FALL, 1500 * (BEARS - psi))) end   -- the reading comes 2 s late: no faster
    if given <= pa or ground and closing < CLOSING - LATE then given = nil end
  elseif given then
    given = given + dt * LAST / LANDING
    if given >= pa or not ground then given = nil end
  end
  aloft = ground and aloft + dt or 0
  sim.set("A380X AIR OUTSIDE", given or pa)      -- simvars.lua, AMBIENT PRESSURE
end

-- ---------------------------------------------------------------- the frame
local function inputs(dt)
  recheck = recheck + dt
  if recheck > 5 then   -- datarefs of plugins that loaded after us
    recheck = 0
    for d, p in pairs(present) do if not p then present[d] = nil end end
  end
  for _, m in ipairs(mirror) do lvar(m[1], m[2]()) end
  xbleed_inputs()
  fcu()
  fuel_inputs()
  brake_inputs()
  apu_inputs()
  air_outside(dt)
  refuel_flag()
  -- ENG START selector also as the L:var the cockpit knob writes (displays)
  local sel = get("a380x/xp12/eng_start/selector")
  if sel ~= nil then lvar("XMLVAR_ENG_MODE_SEL", math.floor(sel + 0.5)) end
end

local function outputs(dt)
  engine_outputs()
  brake_outputs()
  fuel_outputs(dt)
  trim_outputs()
end

return {
  inputs = inputs,
  outputs = outputs,
  events = {
    -- brakes: the BCU's force (the cockpit's own AXIS_*_BRAKE_SET is masked by systems.wasm, so only its re-fire
    -- comes here)
    AXIS_LEFT_BRAKE_SET  = { owner = "brakes", fn = function(d) brake_force[1] = k32(d) end },
    AXIS_RIGHT_BRAKE_SET = { owner = "brakes", fn = function(d) brake_force[2] = k32(d) end },
    -- steering: A380XAvionics steers from L:A32NX_NOSE_WHEEL_POSITION (a380x_fctl.inc); MSFS's own steering
    -- events have nothing to do in X-Plane
    STEERING_SET = function() end,
    NOSE_WHEEL_STEERING_LIMIT_SET = function() end,
    -- the APU: X-Plane's APU (sound, bleed) follows FlyByWire's APU while it owns the electrics
    APU_STARTER = { owner = "electrics", fn = function() xp.set("sim/cockpit2/electrical/APU_starter_switch", 2) end },
    APU_OFF_SWITCH = { owner = "electrics", fn = function() xp.set("sim/cockpit2/electrical/APU_starter_switch", 0) end },
  },
}
