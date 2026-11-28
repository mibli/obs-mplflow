#pragma once

// Deliberately small test double of the public OBS 32.2.2 declarations used by
// obs_player.cpp. Never on the production target's include path. Not an ABI
// replacement or proof that the real libobs target compiles or works.
#include <cstdint>

struct obs_source;
using obs_source_t = obs_source;
struct obs_data;
using obs_data_t = obs_data;
struct signal_handler;
using signal_handler_t = signal_handler;
struct calldata;
using calldata_t = calldata;
struct audio_output;
using audio_t = audio_output;
struct video_output;
using video_t = video_output;
struct audio_data {
    uint32_t frames;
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
void obs_data_set_bool(obs_data_t* data, const char* name, bool value);
void obs_data_set_int(obs_data_t* data, const char* name, long long value);
void obs_data_set_string(obs_data_t* data, const char* name, const char* value);
obs_source_t* obs_source_create_private(const char* id, const char* name, obs_data_t* settings);
void obs_source_release(obs_source_t* source);
bool obs_obj_invalid(void* obj);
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
void obs_source_media_set_time(obs_source_t* source, int64_t position);
void blog(int level, const char* format, ...);
