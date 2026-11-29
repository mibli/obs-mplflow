// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fake_obs.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <utility>

struct obs_data {
    fake_obs::Settings values;
};
struct obs_property {
    std::string name;
    std::string description;
    obs_text_type type;
    bool wrap = false;
    obs_property* next = nullptr;
};
struct obs_properties {
    std::vector<std::unique_ptr<obs_property>> entries;
};
struct signal_handler {
    signal_callback_t callback = nullptr;
    void* data = nullptr;
};
struct proc_handler {
    std::map<std::string, std::pair<proc_handler_proc_t, void*>> procedures;
};
struct obs_source {
    fake_obs::Source view;
    bool invalid = false;
    mutable signal_handler signals;
    mutable proc_handler procedures;
    obs_source_audio_capture_t audio = nullptr;
    void* audio_data = nullptr;
};
struct audio_output {};
struct video_output {};

namespace {
using Tick = std::pair<void (*)(void*, float), void*>;
std::vector<Tick> ticks;
std::mutex tick_mutex;
std::vector<std::unique_ptr<obs_source>> sources;
bool available = true;
bool invalid_creation = false;
bool initialized = true;
int settings_count = 0;
std::atomic<int> errors = 0;
std::mutex output_mutex;
std::condition_variable output_ready;
obs_source_info registered{};
std::function<void()> duration_hook;
std::function<void()> release_hook;
audio_output audio_context;
video_output video_context;
signal_handler global_signals;
std::map<std::string, signal_handler> global_callbacks;
std::map<std::string, std::string> global_declarations;

std::string declaration_name(const char* declaration) {
    const std::string text = declaration;
    const auto start = text.find(' ');
    const auto end = text.find('(');
    return text.substr(start + 1, end - start - 1);
}
} // namespace

namespace fake_obs {
const obs_source_info& registered_source() {
    return registered;
}
bool wait_for_audio(size_t index, size_t count) {
    std::unique_lock lock(output_mutex);
    return output_ready.wait_for(lock, std::chrono::seconds(2),
                                 [&] { return source(index).output_audio.size() >= count; });
}
void reset() {
    if (registered.free_type_data)
        registered.free_type_data(registered.type_data);
    registered = {};
    global_signals = {};
    global_declarations.clear();
    global_callbacks.clear();
    ticks.clear();
    sources.clear();
    available = true;
    invalid_creation = false;
    initialized = true;
    settings_count = 0;
    errors = 0;
    duration_hook = {};
    release_hook = {};
}
void tick() {
    std::lock_guard lock(tick_mutex);
    for (const auto& [callback, data] : ticks)
        callback(data, 0.016f);
}
void audio(std::size_t index, uint32_t frames, bool muted, uint64_t timestamp) {
    auto& source = *sources.at(index);
    std::vector<float> samples(frames, 0.25f);
    audio_data data{};
    data.data[0] = reinterpret_cast<uint8_t*>(samples.data());
    data.data[1] = data.data[0];
    data.frames = frames;
    data.timestamp = timestamp;
    if (source.audio)
        source.audio(source.audio_data, &source, &data, muted);
}
obs_source_t* handle(std::size_t index) {
    return sources.at(index).get();
}
void ended(std::size_t index) {
    const auto& signals = sources.at(index)->signals;
    if (signals.callback)
        signals.callback(signals.data, nullptr);
}
Source& source(std::size_t index) {
    return sources.at(index)->view;
}
std::size_t source_count() {
    return sources.size();
}
std::size_t callback_count() {
    std::lock_guard lock(tick_mutex);
    return ticks.size();
}
int live_settings() {
    return settings_count;
}
int logged_errors() {
    return errors;
}
void set_module_available(bool value) {
    available = value;
}
void set_invalid_creation(bool value) {
    invalid_creation = value;
}
void set_initialized(bool value) {
    initialized = value;
}
void before_duration(std::function<void()> action) {
    duration_hook = std::move(action);
}
void before_release(std::function<void()> action) {
    release_hook = std::move(action);
}
} // namespace fake_obs

bool obs_initialized() {
    return initialized;
}
video_t* obs_get_video() {
    return &video_context;
}
audio_t* obs_get_audio() {
    return &audio_context;
}
void obs_add_tick_callback(void (*tick)(void*, float), void* param) {
    std::lock_guard lock(tick_mutex);
    ticks.emplace_back(tick, param);
}
void obs_remove_tick_callback(void (*tick)(void*, float), void* param) {
    std::lock_guard lock(tick_mutex);
    std::erase(ticks, Tick{tick, param});
}
uint32_t obs_get_source_output_flags(const char* id) {
    return available && std::string{id} == "ffmpeg_source" ? OBS_SOURCE_CONTROLLABLE_MEDIA : 0;
}
obs_data_t* obs_data_create() {
    ++settings_count;
    return new obs_data;
}
void obs_data_release(obs_data_t* data) {
    --settings_count;
    delete data;
}
bool obs_data_get_bool(obs_data_t* data, const char* name) {
    const auto it = data->values.find(name);
    if (it != data->values.end())
        if (const auto* value = std::get_if<bool>(&it->second))
            return *value;
    return false;
}
void obs_data_set_bool(obs_data_t* data, const char* name, bool value) {
    data->values[name] = value;
}
void obs_data_set_int(obs_data_t* data, const char* name, long long value) {
    data->values[name] = value;
}
void obs_data_set_string(obs_data_t* data, const char* name, const char* value) {
    data->values[name] = std::string{value};
}
obs_source_t* obs_source_create_private(const char*, const char*, obs_data_t* settings) {
    auto source = std::make_unique<obs_source>();
    source->invalid = invalid_creation;
    source->view.initial = settings->values;
    source->view.settings = settings->values;
    auto* result = source.get();
    sources.push_back(std::move(source));
    return result;
}
void obs_source_release(obs_source_t* source) {
    source->view.disconnected_before_release = !source->signals.callback && !source->audio;
    ++source->view.releases;
    if (release_hook) {
        auto hook = std::exchange(release_hook, {});
        hook();
    }
}
bool obs_obj_invalid(void* obj) {
    return static_cast<obs_source*>(obj)->invalid;
}
signal_handler_t* obs_get_signal_handler() {
    return &global_signals;
}
bool signal_handler_add(signal_handler_t* handler, const char* declaration) {
    if (handler != &global_signals)
        return false;
    return global_declarations.emplace(declaration_name(declaration), declaration).second;
}
void signal_handler_signal(signal_handler_t* handler, const char* signal, calldata_t* params) {
    if (handler == &global_signals) {
        const auto found = global_callbacks.find(signal);
        if (found != global_callbacks.end() && found->second.callback)
            found->second.callback(found->second.data, params);
    }
}
proc_handler_t* obs_source_get_proc_handler(const obs_source_t* source) {
    return &source->procedures;
}
void proc_handler_add(proc_handler_t* handler, const char* declaration,
                      proc_handler_proc_t callback, void* data) {
    handler->procedures.emplace(declaration_name(declaration), std::make_pair(callback, data));
}
bool proc_handler_call(proc_handler_t* handler, const char* name, calldata_t* params) {
    const auto found = handler->procedures.find(name);
    if (found == handler->procedures.end())
        return false;
    found->second.first(found->second.second, params);
    return true;
}
void calldata_set_ptr(calldata_t* params, const char* name, void* value) {
    params->values[name] = value;
}
void calldata_set_string(calldata_t* params, const char* name, const char* value) {
    params->values[name] = std::string(value);
}
void calldata_set_bool(calldata_t* params, const char* name, bool value) {
    params->values[name] = value;
}
void calldata_set_int(calldata_t* params, const char* name, long long value) {
    params->values[name] = value;
}
long long calldata_int(const calldata_t* params, const char* name) {
    return std::get<long long>(params->values.at(name));
}
void calldata_free(calldata_t* params) {
    params->values.clear();
}
void* calldata_ptr(const calldata_t* params, const char* name) {
    return std::get<void*>(params->values.at(name));
}
const char* calldata_string(const calldata_t* params, const char* name) {
    return std::get<std::string>(params->values.at(name)).c_str();
}
bool calldata_bool(const calldata_t* params, const char* name) {
    return std::get<bool>(params->values.at(name));
}
signal_handler_t* obs_source_get_signal_handler(const obs_source_t* source) {
    return &source->signals;
}
void signal_handler_connect(signal_handler_t* handler, const char* signal,
                            signal_callback_t callback, void* data) {
    if (handler == &global_signals) {
        if (global_declarations.contains(signal))
            global_callbacks[signal] = {callback, data};
    } else if (std::string{signal} == "media_ended") {
        handler->callback = callback;
        handler->data = data;
    }
}
void signal_handler_disconnect(signal_handler_t* handler, const char* signal,
                               signal_callback_t callback, void* data) {
    if (handler == &global_signals) {
        const auto found = global_callbacks.find(signal);
        if (found == global_callbacks.end())
            return;
        handler = &found->second;
    }
    if (handler->callback == callback && handler->data == data) {
        handler->callback = nullptr;
        handler->data = nullptr;
    }
}
void obs_source_add_audio_capture_callback(obs_source_t* source,
                                           obs_source_audio_capture_t callback, void* param) {
    source->audio = callback;
    source->audio_data = param;
}
void obs_source_remove_audio_capture_callback(obs_source_t* source,
                                              obs_source_audio_capture_t callback, void* param) {
    if (source->audio == callback && source->audio_data == param) {
        source->audio = nullptr;
        source->audio_data = nullptr;
    }
}
void obs_source_update(obs_source_t* source, obs_data_t* settings) {
    source->view.subscribed_before_update = source->signals.callback && source->audio;
    for (const auto& [key, value] : settings->values)
        source->view.settings.insert_or_assign(key, value);
}
obs_media_state obs_source_media_get_state(obs_source_t* source) {
    return source->view.state;
}
uint32_t obs_source_get_width(obs_source_t* source) {
    return source->view.width;
}
int64_t obs_source_media_get_time(obs_source_t* source) {
    return source->view.position;
}
int64_t obs_source_media_get_duration(obs_source_t* source) {
    if (duration_hook) {
        auto hook = std::exchange(duration_hook, {});
        hook();
    }
    return source->view.duration;
}
void obs_source_media_play_pause(obs_source_t* source, bool pause) {
    source->view.pause_requests.push_back(pause);
}
void obs_source_media_started(obs_source_t* source) {
    ++source->view.media_started_signals;
}
void obs_source_media_ended(obs_source_t* source) {
    ++source->view.media_ended_signals;
}
void obs_source_media_stop(obs_source_t* source) {
    ++source->view.stop_requests;
}
void obs_source_media_set_time(obs_source_t* source, int64_t position) {
    source->view.seeks.push_back(position);
}
void blog(int, const char*, ...) {
    ++errors;
}

bool obs_get_audio_info(obs_audio_info* info) {
    *info = {48000, SPEAKERS_STEREO};
    return initialized;
}
void obs_source_set_audio_mixers(obs_source_t* source, uint32_t mixers) {
    source->view.mixers = mixers;
}
void obs_source_inc_active(obs_source_t* source) {
    ++source->view.active_refs;
}
void obs_source_dec_active(obs_source_t* source) {
    --source->view.active_refs;
}
uint32_t obs_source_get_height(obs_source_t* source) {
    return source->view.height;
}
void obs_source_video_render(obs_source_t* source) {
    ++source->view.renders;
}
gs_color_space obs_source_get_color_space(obs_source_t* source, size_t, const gs_color_space*) {
    return source->view.color_space;
}
void obs_source_output_audio(obs_source_t* source, const obs_source_audio* audio) {
    std::lock_guard lock(output_mutex);
    source->view.output_audio.push_back(*audio);
    source->view.first_samples.push_back(*reinterpret_cast<const float*>(audio->data[0]));
    // Capture planes are borrowed: do not retain them beyond this call.
    for (auto& plane : source->view.output_audio.back().data)
        plane = nullptr;
    output_ready.notify_all();
}

const char* obs_data_get_string(obs_data_t* data, const char* key) {
    const auto it = data->values.find(key);
    if (it != data->values.end())
        if (const auto* value = std::get_if<std::string>(&it->second))
            return value->c_str();
    return "";
}
void obs_data_set_default_string(obs_data_t* data, const char* key, const char* value) {
    data->values.try_emplace(key, std::string(value));
}
void* obs_source_get_type_data(obs_source_t*) {
    return registered.type_data;
}
void obs_register_source(const obs_source_info* info) {
    if (registered.free_type_data)
        registered.free_type_data(registered.type_data);
    registered = *info;
}

obs_properties_t* obs_properties_create() {
    return new obs_properties;
}
void obs_properties_destroy(obs_properties_t* props) {
    delete props;
}
obs_property_t* obs_properties_add_text(obs_properties_t* props, const char* name,
                                        const char* description, obs_text_type type) {
    auto entry = std::make_unique<obs_property>(obs_property{name, description, type});
    auto* result = entry.get();
    if (!props->entries.empty())
        props->entries.back()->next = result;
    props->entries.push_back(std::move(entry));
    return result;
}
void obs_property_text_set_info_word_wrap(obs_property_t* prop, bool wrap) {
    prop->wrap = wrap;
}
obs_property_t* obs_properties_first(obs_properties_t* props) {
    return props->entries.empty() ? nullptr : props->entries.front().get();
}
bool obs_property_next(obs_property_t** prop) {
    *prop = (*prop)->next;
    return *prop != nullptr;
}
const char* obs_property_name(obs_property_t* prop) {
    return prop->name.c_str();
}
const char* obs_property_description(obs_property_t* prop) {
    return prop->description.c_str();
}
obs_text_type obs_property_text_type(obs_property_t* prop) {
    return prop->type;
}
bool obs_property_text_info_word_wrap(obs_property_t* prop) {
    return prop->wrap;
}
