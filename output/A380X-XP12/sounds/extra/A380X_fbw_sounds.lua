-- A380X-XP12 only: helper for the FlyByWire sound pack (plugins/A380XAvionics/sounds/fbw). Delete this file to undo.
--  1. Copies the state of the wipers, side windows, cabin calls, seats, tables, EVAC horn and two GPWS buttons into spare switch slots
--     (sim/cockpit2/switches/generic_lights_switch 100..113). The sound player looks its data up before the plugin
--     has created these, so it cannot read them directly.
--  2. Turns the two glareshield loudspeaker knobs down to 0, which mutes the beeps the plugin makes itself
--     (master caution, ATC, autoland). The pack plays FlyByWire's caution chime and ATC ring instead.
--     It uses the knob commands. NEVER write to the volume datarefs: the plugin registered them without the
--     pointer its own write function needs, so any write crashes X-Plane.
if PLANE_ICAO ~= "A388" or not string.find(AIRCRAFT_PATH or "", "A380X-XP12", 1, true) then return end

local P = "a380x/xp12/"
local SLOT_REF = "sim/cockpit2/switches/generic_lights_switch"
local VOLUMES = { P .. "glareshield/volume_left", P .. "glareshield/volume_right" }
-- slot = { how to combine, scale to 0..1, names }
local SLOTS = {
    [100] = { "max", 1,   { "cockpit/captain_sliding_window" } },
    [101] = { "max", 1,   { "cockpit/first_officer_sliding_window" } },
    [102] = { "max", 0.5, { "wipers/captain_selector" } },
    [103] = { "max", 0.5, { "wipers/first_officer_selector" } },
    [104] = { "max", 1,   { "cockpit/calls_mech_pressed" } },
    [105] = { "max", 1,   { "ovhd/pb/calls_emer" } },
    [106] = { "max", 1,   { "cockpit/calls_all_pressed", "cockpit/calls_main_deck_pressed",
                            "cockpit/calls_upper_deck_pressed", "cockpit/calls_purs_pressed",
                            "cockpit/calls_rest_main_pressed", "cockpit/calls_rest_fwd_pressed" } },
    [107] = { "sum", 0.5, { "cockpit/captain_seat_fwd_aft", "cockpit/first_officer_seat_fwd_aft" } },
    [108] = { "sum", 0.5, { "cockpit/captain_seat_height", "cockpit/first_officer_seat_height" } },
    [109] = { "max", 1,   { "surv/gpws_sys_off" } },
    [110] = { "max", 1,   { "surv/flap_mode_off" } },
    [111] = { "max", 1,   { "cockpit/captain_table" } },
    [112] = { "max", 1,   { "cockpit/first_officer_table" } },
    [113] = { "horn", 1,  { "ovhd/pb/evac_command", "cockpit/evac_horn_off_pressed" } },  -- EVAC on, until HORN SHUT OFF
}
local IS_INT = { ["ovhd/pb/calls_emer"] = true, ["ovhd/pb/evac_command"] = true }   -- whole number; all the others are read as decimals

local refs, volume_refs, last, tries = {}, {}, {}, { 0, 0 }
local slot_ref, complete = nil, false
local evac_was_on, horn_on = true, false   -- true: an EVAC already on at load does not sound

local function find_all()
    if complete then return end
    complete = true
    slot_ref = slot_ref or XPLMFindDataRef(SLOT_REF)
    if not slot_ref then complete = false end
    for _, row in pairs(SLOTS) do
        for _, name in ipairs(row[3]) do
            refs[name] = refs[name] or XPLMFindDataRef(P .. name)
            if not refs[name] then complete = false end
        end
    end
    for i, name in ipairs(VOLUMES) do
        volume_refs[i] = volume_refs[i] or XPLMFindDataRef(name)
        if not volume_refs[i] then complete = false end
    end
end

function a380x_fbw_sounds_frame()
    if not slot_ref then return end
    local evac, horn_off = refs["ovhd/pb/evac_command"], refs["cockpit/evac_horn_off_pressed"]
    if evac and horn_off then
        local on = XPLMGetDatai(evac) ~= 0
        if on and not evac_was_on then horn_on = true end
        if not on or XPLMGetDataf(horn_off) >= 0.5 then horn_on = false end
        evac_was_on = on
    end
    for slot, row in pairs(SLOTS) do
        local value = 0
        for _, name in ipairs(row[3]) do
            local ref = refs[name]
            if ref then
                local v = IS_INT[name] and XPLMGetDatai(ref) or XPLMGetDataf(ref)
                if row[1] == "sum" then value = value + v elseif v > value then value = v end
            end
        end
        if row[1] == "horn" then value = horn_on and 1 or 0 end
        value = math.max(0, math.min(1, value * row[2]))
        if value ~= last[slot] then
            XPLMSetDatavf(slot_ref, { [slot] = value }, slot, 1)
            last[slot] = value
        end
    end
end

function a380x_fbw_sounds_often()
    find_all()
    for i = 1, #VOLUMES do
        local volume = volume_refs[i] and XPLMGetDatai(volume_refs[i]) or 0
        if volume <= 0 then
            tries[i] = 0
        elseif tries[i] < 10 then
            tries[i] = tries[i] + 1
            for _ = 1, math.min(20, math.ceil(volume / 5)) do command_once(VOLUMES[i] .. "_down") end
        end
    end
end

do_often("a380x_fbw_sounds_often()")
do_every_frame("a380x_fbw_sounds_frame()")
