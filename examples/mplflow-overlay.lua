-- SPDX-FileCopyrightText: 2026 [mibli@github]
-- SPDX-License-Identifier: GPL-3.0-or-later

-- Example: display the current track and remaining session time in two
-- ordinary OBS text sources. No independent clock or scene automation.
local obs = obslua
local playlist_uuid = ""
local track_uuid = ""
local countdown_uuid = ""

-- Convenience helpers for OBS source selection. Names are presentation only;
-- settings contain UUIDs, and callers release every acquired source reference.
local function convenience_is_playlist(source)
    return obs.obs_source_get_id(source) == "obs_mplflow_source"
end

local function convenience_is_text(source)
    local id = obs.obs_source_get_unversioned_id(source)
    return id == "text_ft2_source" or id == "text_gdiplus"
end

local function convenience_get_source(uuid, accepts)
    if uuid == "" then
        return nil
    end
    local source = obs.obs_get_source_by_uuid(uuid)
    if source ~= nil and (obs.obs_source_removed(source) or not accepts(source)) then
        obs.obs_source_release(source)
        return nil
    end
    return source
end

local function convenience_collect_choices()
    local playlists, texts = {}, {}
    local sources = obs.obs_enum_sources()
    if sources ~= nil then
        for _, source in ipairs(sources) do
            if not obs.obs_source_removed(source) then
                local choices = convenience_is_playlist(source) and playlists
                    or convenience_is_text(source) and texts or nil
                if choices ~= nil then
                    local uuid = obs.obs_source_get_uuid(source)
                    if uuid ~= nil and uuid ~= "" then
                        choices[#choices + 1] = { name = obs.obs_source_get_name(source), uuid = uuid }
                    end
                end
            end
        end
        obs.source_list_release(sources)
    end
    local function by_name(a, b)
        if a.name == b.name then
            return a.uuid < b.uuid
        end
        return a.name < b.name
    end
    table.sort(playlists, by_name)
    table.sort(texts, by_name)
    return playlists, texts
end

local function convenience_fill_dropdown(property, choices, selected)
    obs.obs_property_list_clear(property)
    obs.obs_property_list_add_string(property, "None", "")
    local found = selected == ""
    for _, choice in ipairs(choices) do
        obs.obs_property_list_add_string(property, choice.name, choice.uuid)
        found = found or choice.uuid == selected
    end
    -- Preserve an unavailable selection rather than implicitly selecting a
    -- different source when a scene collection changes or a source is deleted.
    if not found then
        obs.obs_property_list_add_string(property, "Unavailable source (" .. selected .. ")", selected)
    end
end

local function convenience_refresh_dropdowns(props)
    local playlists, texts = convenience_collect_choices()
    convenience_fill_dropdown(obs.obs_properties_get(props, "playlist_uuid"), playlists, playlist_uuid)
    convenience_fill_dropdown(obs.obs_properties_get(props, "track_uuid"), texts, track_uuid)
    convenience_fill_dropdown(obs.obs_properties_get(props, "countdown_uuid"), texts, countdown_uuid)
    return true
end

local function read_snapshot()
    local source = convenience_get_source(playlist_uuid, convenience_is_playlist)
    if source == nil then
        return nil
    end
    local result = nil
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
    obs.obs_source_release(source)
    return result
end

local function set_text(uuid, text)
    local source = convenience_get_source(uuid, convenience_is_text)
    if source == nil then
        return
    end
    local previous = obs.obs_source_get_settings(source)
    local changed = obs.obs_data_get_string(previous, "text") ~= text
    obs.obs_data_release(previous)
    if changed then
        local settings = obs.obs_data_create()
        obs.obs_data_set_string(settings, "text", text)
        obs.obs_source_update(source, settings)
        obs.obs_data_release(settings)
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
    set_text(track_uuid, track)
    set_text(countdown_uuid, countdown)
end

function script_description()
    return "MPLFlow: display Now Playing and the estimated remaining session time. "
        .. "Select one MPLFlow source and two distinct OBS text sources. "
        .. "Choose None to disable an output; refresh the lists after adding or renaming sources."
end

function script_properties()
    local props = obs.obs_properties_create()
    obs.obs_properties_add_list(props, "playlist_uuid", "MPLFlow source",
        obs.OBS_COMBO_TYPE_LIST, obs.OBS_COMBO_FORMAT_STRING)
    obs.obs_properties_add_list(props, "track_uuid", "Now Playing text source",
        obs.OBS_COMBO_TYPE_LIST, obs.OBS_COMBO_FORMAT_STRING)
    obs.obs_properties_add_list(props, "countdown_uuid", "Countdown text source",
        obs.OBS_COMBO_TYPE_LIST, obs.OBS_COMBO_FORMAT_STRING)
    obs.obs_properties_add_button(props, "refresh_sources", "Refresh source lists", convenience_refresh_dropdowns)
    convenience_refresh_dropdowns(props)
    return props
end

function script_update(settings)
    playlist_uuid = obs.obs_data_get_string(settings, "playlist_uuid")
    track_uuid = obs.obs_data_get_string(settings, "track_uuid")
    countdown_uuid = obs.obs_data_get_string(settings, "countdown_uuid")
end

function script_load(settings)
    script_update(settings)
    obs.timer_add(update_overlay, 250)
end

function script_unload()
    obs.timer_remove(update_overlay)
end
