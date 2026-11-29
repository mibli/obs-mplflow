-- SPDX-FileCopyrightText: 2026 [mibli@github]
-- SPDX-License-Identifier: GPL-3.0-or-later

-- Example: display the current track and remaining session time in two
-- ordinary OBS text sources. No independent clock or scene automation.
local obs = obslua
local playlist_name = ""
local track_name = ""
local countdown_name = ""

local function read_snapshot()
    if playlist_name == "" then
        return nil
    end
    local source = obs.obs_get_source_by_name(playlist_name)
    if source == nil then
        return nil
    end
    local result = nil
    if obs.obs_source_get_id(source) == "obs_mplflow_source" then
        local cd = obs.calldata_create()
        local handler = obs.obs_source_get_proc_handler(source)
        if obs.proc_handler_call(handler, "mplflow_get_snapshot", cd)
            and obs.calldata_bool(cd, "valid")
            and obs.calldata_int(cd, "api_version") == 1
            and not obs.calldata_bool(cd, "runtime_failed") then
            -- Copy values before freeing calldata. No source/handler reference
            -- is retained across timer calls or scene collection changes.
            result = {
                token = obs.calldata_string(cd, "token"),
                display_name = obs.calldata_string(cd, "display_name"),
                artist = obs.calldata_string(cd, "artist"),
                remaining_kind = obs.calldata_string(cd, "session_remaining_kind"),
                remaining_ms = obs.calldata_int(cd, "display_session_remaining_ms")
            }
        end
        obs.calldata_destroy(cd)
    end
    obs.obs_source_release(source)
    return result
end

local function set_text(name, text)
    if name == "" then
        return
    end
    local source = obs.obs_get_source_by_name(name)
    if source == nil then
        return
    end
    local id = obs.obs_source_get_unversioned_id(source)
    if id == "text_ft2_source" or id == "text_gdiplus" then
        local previous = obs.obs_source_get_settings(source)
        local changed = obs.obs_data_get_string(previous, "text") ~= text
        obs.obs_data_release(previous)
        if changed then
            local settings = obs.obs_data_create()
            obs.obs_data_set_string(settings, "text", text)
            obs.obs_source_update(source, settings)
            obs.obs_data_release(settings)
        end
    end
    obs.obs_source_release(source)
end

local function format_remaining(kind, ms)
    if kind == "unbounded" then
        return "Unlimited"
    end
    if kind ~= "finite" or ms < 0 then
        return "--:--"
    end
    local seconds = math.floor(ms / 1000)
    local hours = math.floor(seconds / 3600)
    local minutes = math.floor(seconds / 60) % 60
    if hours > 0 then
        return string.format("%d:%02d:%02d", hours, minutes, seconds % 60)
    end
    return string.format("%02d:%02d", minutes, seconds % 60)
end

local function update_overlay()
    local state = read_snapshot()
    local track = ""
    local countdown = "--:--"
    if state ~= nil then
        if state.token ~= "" then
            track = state.display_name
            if state.artist ~= "" then
                track = state.artist .. " - " .. track
            end
        end
        countdown = format_remaining(state.remaining_kind, state.remaining_ms)
    end
    set_text(track_name, track)
    set_text(countdown_name, countdown)
end

function script_description()
    return "MPLFlow: display Now Playing and the estimated remaining session time. "
        .. "Enter the names of one MPLFlow source and two ordinary OBS text sources. "
        .. "Leave an output name empty to disable that overlay."
end

function script_properties()
    local props = obs.obs_properties_create()
    obs.obs_properties_add_text(props, "playlist_name", "MPLFlow source name", obs.OBS_TEXT_DEFAULT)
    obs.obs_properties_add_text(props, "track_name", "Now Playing text source", obs.OBS_TEXT_DEFAULT)
    obs.obs_properties_add_text(props, "countdown_name", "Countdown text source", obs.OBS_TEXT_DEFAULT)
    return props
end

function script_update(settings)
    playlist_name = obs.obs_data_get_string(settings, "playlist_name")
    track_name = obs.obs_data_get_string(settings, "track_name")
    countdown_name = obs.obs_data_get_string(settings, "countdown_name")
end

function script_load(settings)
    script_update(settings)
    obs.timer_add(update_overlay, 250)
end

function script_unload()
    obs.timer_remove(update_overlay)
end
