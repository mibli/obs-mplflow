// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

// Deliberately small test double of the public OBS 32.2.2 declarations used by
// obs_player.cpp. Never on the production target's include path. Not an ABI
// replacement or proof that the real libobs target compiles or works.
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <variant>

struct obs_source;
using obs_source_t = obs_source;
struct obs_data;
using obs_data_t = obs_data;
struct signal_handler;
using signal_handler_t = signal_handler;
struct proc_handler;
using proc_handler_t = proc_handler;
struct calldata {
    std::map<std::string, std::variant<void*, std::string, bool, long long>> values;
};
using calldata_t = calldata;
struct audio_output;
using audio_t = audio_output;
struct video_output;
using video_t = video_output;
constexpr size_t MAX_AV_PLANES = 8;
enum speaker_layout { SPEAKERS_UNKNOWN, SPEAKERS_MONO, SPEAKERS_STEREO };
enum audio_format { AUDIO_FORMAT_UNKNOWN, AUDIO_FORMAT_FLOAT_PLANAR };
enum gs_color_space { GS_CS_SRGB, GS_CS_709_EXTENDED };
struct obs_audio_info {
    uint32_t samples_per_sec;
    speaker_layout speakers;
};
struct audio_data {
    uint8_t* data[MAX_AV_PLANES];
    uint32_t frames;
    uint64_t timestamp;
};
struct obs_source_audio {
    const uint8_t* data[MAX_AV_PLANES];
    uint32_t frames;
    speaker_layout speakers;
    audio_format format;
    uint32_t samples_per_sec;
    uint64_t timestamp;
};

using signal_callback_t = void (*)(void*, calldata_t*);
using obs_source_audio_capture_t = void (*)(void*, obs_source_t*, const audio_data*, bool);
constexpr uint32_t OBS_SOURCE_CONTROLLABLE_MEDIA = 1U << 13;
constexpr int LOG_ERROR = 100;

enum obs_media_state {
    OBS_MEDIA_STATE_NONE,
    OBS_MEDIA_STATE_PLAYING,
    OBS_MEDIA_STATE_OPENING,
    OBS_MEDIA_STATE_BUFFERING,
    OBS_MEDIA_STATE_PAUSED,
    OBS_MEDIA_STATE_STOPPED,
    OBS_MEDIA_STATE_ENDED,
    OBS_MEDIA_STATE_ERROR,
};

bool obs_initialized();
video_t* obs_get_video();
audio_t* obs_get_audio();
void obs_add_tick_callback(void (*tick)(void*, float), void* param);
void obs_remove_tick_callback(void (*tick)(void*, float), void* param);
uint32_t obs_get_source_output_flags(const char* id);
obs_data_t* obs_data_create();
void obs_data_release(obs_data_t* data);
bool obs_data_get_bool(obs_data_t* data, const char* name);
void obs_data_set_bool(obs_data_t* data, const char* name, bool value);
void obs_data_set_int(obs_data_t* data, const char* name, long long value);
void obs_data_set_string(obs_data_t* data, const char* name, const char* value);
obs_source_t* obs_source_create_private(const char* id, const char* name, obs_data_t* settings);
void obs_source_release(obs_source_t* source);
bool obs_obj_invalid(void* obj);
signal_handler_t* obs_get_signal_handler();
bool signal_handler_add(signal_handler_t* handler, const char* declaration);
void signal_handler_signal(signal_handler_t* handler, const char* signal, calldata_t* params);
void calldata_set_ptr(calldata_t* params, const char* name, void* value);
void calldata_set_string(calldata_t* params, const char* name, const char* value);
void calldata_set_bool(calldata_t* params, const char* name, bool value);
void calldata_set_int(calldata_t* params, const char* name, long long value);
long long calldata_int(const calldata_t* params, const char* name);
using proc_handler_proc_t = void (*)(void*, calldata_t*);
proc_handler_t* obs_source_get_proc_handler(const obs_source_t* source);
void proc_handler_add(proc_handler_t* handler, const char* declaration,
                      proc_handler_proc_t callback, void* data);
bool proc_handler_call(proc_handler_t* handler, const char* name, calldata_t* params);
void calldata_free(calldata_t* params);
void* calldata_ptr(const calldata_t* params, const char* name);
const char* calldata_string(const calldata_t* params, const char* name);
bool calldata_bool(const calldata_t* params, const char* name);
signal_handler_t* obs_source_get_signal_handler(const obs_source_t* source);
void signal_handler_connect(signal_handler_t* handler, const char* signal,
                            signal_callback_t callback, void* data);
void signal_handler_disconnect(signal_handler_t* handler, const char* signal,
                               signal_callback_t callback, void* data);
void obs_source_add_audio_capture_callback(obs_source_t* source,
                                           obs_source_audio_capture_t callback, void* param);
void obs_source_remove_audio_capture_callback(obs_source_t* source,
                                              obs_source_audio_capture_t callback, void* param);
void obs_source_update(obs_source_t* source, obs_data_t* settings);
obs_media_state obs_source_media_get_state(obs_source_t* source);
uint32_t obs_source_get_width(obs_source_t* source);
int64_t obs_source_media_get_time(obs_source_t* source);
int64_t obs_source_media_get_duration(obs_source_t* source);
void obs_source_media_play_pause(obs_source_t* source, bool pause);
void obs_source_media_stop(obs_source_t* source);
void obs_source_media_started(obs_source_t* source);
void obs_source_media_ended(obs_source_t* source);
void obs_source_media_set_time(obs_source_t* source, int64_t position);
void blog(int level, const char* format, ...);

bool obs_get_audio_info(obs_audio_info* info);
inline size_t get_audio_channels(speaker_layout layout) {
    return static_cast<size_t>(layout);
}
void obs_source_set_audio_mixers(obs_source_t* source, uint32_t mixers);
void obs_source_inc_active(obs_source_t* source);
void obs_source_dec_active(obs_source_t* source);
uint32_t obs_source_get_height(obs_source_t* source);
void obs_source_video_render(obs_source_t* source);
gs_color_space obs_source_get_color_space(obs_source_t* source, size_t count,
                                          const gs_color_space* preferred);
void obs_source_output_audio(obs_source_t* source, const obs_source_audio* audio);

struct obs_properties;
using obs_properties_t = obs_properties;
struct obs_property;
using obs_property_t = obs_property;
enum obs_text_type { OBS_TEXT_DEFAULT, OBS_TEXT_PASSWORD, OBS_TEXT_MULTILINE, OBS_TEXT_INFO };
obs_properties_t* obs_properties_create();
void obs_properties_destroy(obs_properties_t*);
obs_property_t* obs_properties_add_text(obs_properties_t*, const char*, const char*, obs_text_type);
void obs_property_text_set_info_word_wrap(obs_property_t*, bool);
obs_property_t* obs_properties_first(obs_properties_t*);
bool obs_property_next(obs_property_t**);
const char* obs_property_name(obs_property_t*);
const char* obs_property_description(obs_property_t*);
obs_text_type obs_property_text_type(obs_property_t*);
bool obs_property_text_info_word_wrap(obs_property_t*);
struct gs_effect;
using gs_effect_t = gs_effect;
const char* obs_data_get_string(obs_data_t*, const char*);
void obs_data_set_default_string(obs_data_t*, const char*, const char*);
void* obs_source_get_type_data(obs_source_t*);
constexpr uint32_t OBS_SOURCE_VIDEO = 1, OBS_SOURCE_AUDIO = 2, OBS_SOURCE_CUSTOM_DRAW = 8;
constexpr int OBS_SOURCE_TYPE_INPUT = 0, OBS_ICON_TYPE_MEDIA = 1;
struct obs_source_info {
    const char* id;
    int type;
    uint32_t output_flags;
    const char* (*get_name)(void*);
    void* (*create)(obs_data_t*, obs_source_t*);
    void (*destroy)(void*);
    void (*update)(void*, obs_data_t*);
    void (*save)(void*, obs_data_t*);
    void (*activate)(void*);
    void (*deactivate)(void*);
    void (*video_tick)(void*, float);
    void (*video_render)(void*, gs_effect_t*);
    uint32_t (*get_width)(void*);
    uint32_t (*get_height)(void*);
    gs_color_space (*video_get_color_space)(void*, size_t, const gs_color_space*);
    void (*media_play_pause)(void*, bool);
    void (*media_restart)(void*);
    void (*media_stop)(void*);
    void (*media_next)(void*);
    void (*media_previous)(void*);
    int64_t (*media_get_duration)(void*);
    int64_t (*media_get_time)(void*);
    void (*media_set_time)(void*, int64_t);
    obs_media_state (*media_get_state)(void*);
    void (*get_defaults)(obs_data_t*);
    obs_properties_t* (*get_properties)(void*);
    int icon_type;
    void* type_data;
    void (*free_type_data)(void*);
};
void obs_register_source(const obs_source_info*);
