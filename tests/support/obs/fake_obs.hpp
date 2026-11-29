// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "obs.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace fake_obs {

using Settings = std::map<std::string, std::variant<bool, long long, std::string>>;

// A source retained for inspection after release, representing libobs deferred
// destruction. Its old decoder may still signal, but no callback may remain.
struct Source {
    Settings initial;
    Settings settings;
    obs_media_state state = OBS_MEDIA_STATE_NONE;
    int64_t position = 0;
    int64_t duration = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    gs_color_space color_space = GS_CS_SRGB;
    uint32_t mixers = 0xff;
    int active_refs = 0;
    int renders = 0;
    std::vector<obs_source_audio> output_audio;
    std::vector<float> first_samples;
    std::vector<bool> pause_requests;
    std::vector<int64_t> seeks;
    int stop_requests = 0;
    int media_started_signals = 0;
    int media_ended_signals = 0;
    int releases = 0;
    bool subscribed_before_update = false;
    bool disconnected_before_release = false;
};

void reset();
const obs_source_info& registered_source();
bool wait_for_audio(size_t index, size_t count);
void tick();
void audio(std::size_t source, uint32_t frames = 100, bool muted = false, uint64_t timestamp = 42);
obs_source_t* handle(std::size_t source);
void ended(std::size_t source);
Source& source(std::size_t index);
std::size_t source_count();
std::size_t callback_count();
int live_settings();
int logged_errors();
void set_module_available(bool available);
void set_invalid_creation(bool invalid);
void set_initialized(bool initialized);
void before_duration(std::function<void()> action);
void before_release(std::function<void()> action);

} // namespace fake_obs
