-- SPDX-FileCopyrightText: 2026 [mibli@github]
-- SPDX-License-Identifier: GPL-3.0-or-later

-- Contract: the example polls a coherent snapshot, presents its display clock
-- without inventing a countdown, updates only changed text, and retains no OBS
-- resources between ticks. Dropdowns display names but persist UUIDs; renames
-- preserve selection and missing/removed/wrong-type sources are never rebound
-- by name. This is a standalone Lua double, not obslua itself.
--
-- Plan:
-- 1. Load settings, enumerate and filter sources, and verify UUID list values.
-- 2. Verify coherent text updates, clocks, and reference balance.
-- 3. Rename sources, refresh choices, and confirm the same bindings work.
-- 4. Exercise deletion, replacement, type mismatch and disabled selections.
-- 5. Restore the original identities, reload settings, and unload cleanly.
local source = { uuid = "music-id", name = "Music", id = "obs_mplflow_source", refs = 0 }
local track = { uuid = "track-id", name = "Track", id = "text_ft2_source", refs = 0, text = "", updates = 0 }
local countdown = { uuid = "countdown-id", name = "Countdown", id = "text_gdiplus_v2",
                    unversioned_id = "text_gdiplus", refs = 0, text = "", updates = 0 }
local unrelated = { uuid = "video-id", name = "Video", id = "ffmpeg_source", refs = 0 }
local other_playlist = { uuid = "other-music-id", name = "Another playlist", id = "obs_mplflow_source", refs = 0 }
local removed = { uuid = "removed-id", name = "Removed text", id = "text_ft2_source", refs = 0, removed = true }
local replacement = { uuid = "replacement-id", name = "Music renamed", id = "obs_mplflow_source", refs = 0 }
local text_replacement = { uuid = "replacement-text-id", name = "Track renamed", id = "text_ft2_source",
                           refs = 0, text = "untouched", updates = 0 }
local all_sources = { source, track, countdown, unrelated, other_playlist, removed, replacement, text_replacement }
local sources = {}
for i = 1, 6 do sources[all_sources[i].uuid] = all_sources[i] end
local params = { valid = true, api_version = 1, runtime_failed = false, token = "123",
                 display_name = "Song", artist = "Artist", session_remaining_kind = "finite",
                 display_session_remaining_ms = 119000 }
local allocations, enumerations, released_lists, lookups = 0, 0, 0, 0
local timer = nil
local function data()
    allocations = allocations + 1
    return {}
end
local function release()
    assert(allocations > 0)
    allocations = allocations - 1
end
local function addref(s)
    s.refs = s.refs + 1
    return s
end
local function release_source(s)
    assert(s.refs > 0)
    s.refs = s.refs - 1
end
local function check_balance()
    for _, s in ipairs(all_sources) do
        assert(s.refs == 0, "Leaked source reference: " .. s.uuid)
    end
    assert(allocations == 0 and enumerations == released_lists)
end
obslua = {
    obs_get_source_by_uuid = function(uuid)
        lookups = lookups + 1
        assert(uuid ~= "", "Disabled selection must not look up a source")
        local s = sources[uuid]
        if s then return addref(s) end
        return nil
    end,
    -- Name lookup intentionally absent: it is not an allowed fallback.
    obs_enum_sources = function()
        enumerations = enumerations + 1
        local list = {}
        for _, s in pairs(sources) do list[#list + 1] = addref(s) end
        return list
    end,
    source_list_release = function(list)
        released_lists = released_lists + 1
        for _, s in ipairs(list) do release_source(s) end
    end,
    obs_source_release = release_source,
    obs_source_get_id = function(s) return s.id end,
    obs_source_get_unversioned_id = function(s) return s.unversioned_id or s.id end,
    obs_source_get_uuid = function(s) return s.uuid end,
    obs_source_get_name = function(s) return s.name end,
    obs_source_removed = function(s) return s.removed == true end,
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
        assert(s == track or s == countdown, "Unexpected output source")
        s.text = d.text
        s.updates = s.updates + 1
    end,
    OBS_COMBO_TYPE_LIST = 1,
    OBS_COMBO_FORMAT_STRING = 2,
    obs_properties_create = function() return {} end,
    obs_properties_add_list = function(props, key, label, combo_type, format)
        assert(combo_type == 1 and format == 2)
        local p = { label = label, values = {} }
        props[key] = p
        return p
    end,
    obs_properties_add_button = function(props, key, label, callback)
        props[key] = { label = label, callback = callback }
    end,
    obs_properties_get = function(props, key) return assert(props[key]) end,
    obs_property_list_clear = function(p) p.values = {} end,
    obs_property_list_add_string = function(p, label, value)
        p.values[#p.values + 1] = { label = label, value = value }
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
local settings = {playlist_uuid = source.uuid, track_uuid = track.uuid, countdown_uuid = countdown.uuid}
script_load(settings)
local function tick()
    local before = enumerations
    timer()
    assert(enumerations == before, "Enumeration belongs to properties, not the timer")
    check_balance()
end
local function expect_choices(prop, expected)
    assert(#prop.values == #expected)
    for i, choice in ipairs(expected) do
        assert(prop.values[i].label == choice[1] and prop.values[i].value == choice[2])
    end
end
local function refresh(props)
    assert(props.refresh_sources.callback(props, props.refresh_sources))
    check_balance()
end

-- 1. Sorted, type-filtered lists expose names as labels and UUIDs as values.
local props = script_properties()
assert(enumerations == 1)
expect_choices(props.playlist_uuid, {{"None", ""}, {other_playlist.name, other_playlist.uuid}, {source.name, source.uuid}})
local expected_texts = {{"None", ""}, {countdown.name, countdown.uuid}, {track.name, track.uuid}}
expect_choices(props.track_uuid, expected_texts)
expect_choices(props.countdown_uuid, expected_texts)
check_balance()

-- 2. Existing overlay contract: no independent clock, no redundant writes.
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
params.runtime_failed = false
params.token = "124"
params.display_session_remaining_ms = 60000

-- 3. All three source names may change without reselecting or reloading.
source.name, track.name, countdown.name = "Music renamed", "Track renamed", "Countdown renamed"
refresh(props)
expect_choices(props.playlist_uuid, {{"None", ""}, {other_playlist.name, other_playlist.uuid}, {source.name, source.uuid}})
expect_choices(props.track_uuid, {{"None", ""}, {countdown.name, countdown.uuid}, {track.name, track.uuid}})
expect_choices(props.countdown_uuid, {{"None", ""}, {countdown.name, countdown.uuid}, {track.name, track.uuid}})
tick()
assert(track.text == "Artist - Song" and countdown.text == "01:00")

-- 4. Missing UUIDs stay unavailable even if a same-named replacement exists.
source.removed = true
tick()
assert(track.text == "" and countdown.text == "--:--")
sources[source.uuid] = nil
sources[replacement.uuid] = replacement
refresh(props)
expect_choices(props.playlist_uuid, {{"None", ""}, {other_playlist.name, other_playlist.uuid},
    {replacement.name, replacement.uuid}, {"Unavailable source (" .. source.uuid .. ")", source.uuid}})
tick()
assert(track.text == "" and countdown.text == "--:--")
source.removed = false
sources[source.uuid] = source
sources[replacement.uuid] = nil
sources[track.uuid] = nil
sources[text_replacement.uuid] = text_replacement
refresh(props)
expect_choices(props.track_uuid, {{"None", ""}, {countdown.name, countdown.uuid},
    {text_replacement.name, text_replacement.uuid}, {"Unavailable source (" .. track.uuid .. ")", track.uuid}})
tick()
assert(text_replacement.text == "untouched" and text_replacement.updates == 0 and countdown.text == "01:00")
script_update({playlist_uuid = unrelated.uuid, track_uuid = source.uuid, countdown_uuid = countdown.uuid})
tick()
assert(countdown.text == "--:--")
script_update({playlist_uuid = source.uuid, track_uuid = removed.uuid, countdown_uuid = ""})
tick()
assert(countdown.text == "--:--")
script_update({playlist_uuid = "", track_uuid = "", countdown_uuid = ""})
local before = lookups
tick()
assert(lookups == before)

-- 5. Reopening/reloading uses the saved UUIDs, not retained source references.
sources[track.uuid] = track
sources[text_replacement.uuid] = nil
script_unload()
assert(timer == nil)
script_load(settings)
props = script_properties()
expect_choices(props.track_uuid, {{"None", ""}, {countdown.name, countdown.uuid}, {track.name, track.uuid}})
tick()
assert(track.text == "Artist - Song" and countdown.text == "01:00")
script_unload()
assert(timer == nil)
check_balance()
print("PASS: UUID dropdowns, renames, missing/removed/type mismatch, clocks and reference balance")
