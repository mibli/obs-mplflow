#include "fake_obs.hpp"

#include <algorithm>
#include <memory>
#include <mutex>
#include <utility>

struct obs_data {
    fake_obs::Settings values;
};
struct signal_handler {
    signal_callback_t callback = nullptr;
    void* data = nullptr;
};
struct obs_source {
    fake_obs::Source view;
    bool invalid = false;
    mutable signal_handler signals;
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
int errors = 0;
std::function<void()> duration_hook;
std::function<void()> release_hook;
audio_output audio_context;
video_output video_context;
} // namespace

namespace fake_obs {
void reset() {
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
void audio(std::size_t index, uint32_t frames) {
    auto& source = *sources.at(index);
    const audio_data data{frames};
    if (source.audio)
        source.audio(source.audio_data, &source, &data, false);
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
signal_handler_t* obs_source_get_signal_handler(const obs_source_t* source) {
    return &source->signals;
}
void signal_handler_connect(signal_handler_t* handler, const char* signal,
                            signal_callback_t callback, void* data) {
    if (std::string{signal} == "media_ended") {
        handler->callback = callback;
        handler->data = data;
    }
}
void signal_handler_disconnect(signal_handler_t* handler, const char*, signal_callback_t callback,
                               void* data) {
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
void obs_source_media_stop(obs_source_t* source) {
    ++source->view.stop_requests;
}
void obs_source_media_set_time(obs_source_t* source, int64_t position) {
    source->view.seeks.push_back(position);
}
void blog(int, const char*, ...) {
    ++errors;
}
