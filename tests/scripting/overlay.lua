-- SPDX-FileCopyrightText: 2026 [mibli@github]
-- SPDX-License-Identifier: GPL-3.0-or-later

-- Contract: the example polls a coherent snapshot, presents its display clock
-- without inventing a countdown, updates only changed text, and retains no OBS
-- resources between ticks. This is a standalone Lua double, not obslua itself.
local source = { id = "obs_mplflow_source", refs = 0 }
local track = { id = "text_ft2_source", refs = 0, text = "", updates = 0 }
local countdown = { id = "text_gdiplus", refs = 0, text = "", updates = 0 }
local sources = { Music = source, Track = track, Countdown = countdown }
local params = { valid = true, api_version = 1, runtime_failed = false, token = "123",
                 display_name = "Song", artist = "Artist", session_remaining_kind = "finite",
                 display_session_remaining_ms = 119000 }
local allocations = 0
local timer = nil
local function data()
    allocations = allocations + 1
    return {}
end
local function release()
    allocations = allocations - 1
end
obslua = {
    obs_get_source_by_name = function(name)
        local s = sources[name]
        if s then s.refs = s.refs + 1 end
        return s
    end,
    obs_source_release = function(s) s.refs = s.refs - 1 end,
    obs_source_get_id = function(s) return s.id end,
    obs_source_get_unversioned_id = function(s) return s.id end,
    obs_source_get_proc_handler = function(s) return s end,
    calldata_create = data,
    calldata_destroy = release,
    proc_handler_call = function(handler, name, cd)
        assert(handler == source and name == "mplflow_get_snapshot")
        for k, v in pairs(params) do cd[k] = v end
        return true
    end,
    calldata_bool = function(cd, key) return cd[key] end,
    calldata_int = function(cd, key) return cd[key] end,
    calldata_string = function(cd, key) return cd[key] end,
    obs_source_get_settings = function(s)
        local d = data()
        d.text = s.text
        return d
    end,
    obs_data_create = data,
    obs_data_release = release,
    obs_data_get_string = function(d, key) return d[key] or "" end,
    obs_data_set_string = function(d, key, value) d[key] = value end,
    obs_source_update = function(s, d)
        s.text = d.text
        s.updates = s.updates + 1
    end,
    timer_add = function(callback, ms)
        assert(ms == 250 and timer == nil)
        timer = callback
    end,
    timer_remove = function(callback)
        assert(timer == callback)
        timer = nil
    end
}

dofile(assert(arg[1], "Path to example required"))
script_load({playlist_name = "Music", track_name = "Track", countdown_name = "Countdown"})
local function tick()
    timer()
    assert(source.refs == 0 and track.refs == 0 and countdown.refs == 0 and allocations == 0)
end

tick()
assert(track.text == "Artist - Song" and countdown.text == "01:59")
tick()
assert(track.updates == 1 and countdown.updates == 1)
params.session_remaining_kind = "unknown"
params.display_session_remaining_ms = -1
tick()
assert(countdown.text == "--:--")
params.session_remaining_kind = "unbounded"
tick()
assert(countdown.text == "Unlimited")
params.session_remaining_kind = "finite"
params.display_session_remaining_ms = 0
params.token = ""
tick()
assert(track.text == "" and countdown.text == "00:00")
params.runtime_failed = true
tick()
assert(countdown.text == "--:--")
sources.Music = nil
tick()
assert(track.text == "" and countdown.text == "--:--")
script_unload()
assert(timer == nil)
print("PASS: overlay snapshot, clocks, missing source and reference balance")
