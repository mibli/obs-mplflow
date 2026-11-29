// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/obs/scripting.hpp"

#include <stdexcept>
#include <string_view>
#include <tuple>

namespace playlist::obs {
using namespace playback;

namespace {
// Scalar calldata is available to native and Lua callers without a JSON parser.
// IDs and revisions are strings to retain all 64 bits in Lua's numeric model.
constexpr char snapshot_fields[] =
    "int api_version, bool valid, string revision, string item_id, string token, "
    "string session_state, string player_state, bool runtime_failed, bool source_active, "
    "bool streaming_established, bool waiting_for_stream, bool waiting_for_discovery, "
    "bool seekable, string completed_items, string unverified_completed_items, "
    "string display_name, string title, string artist, string license, string copyright, "
    "int metadata_duration_ms, int elapsed_ms, int duration_ms, "
    "string track_remaining_kind, int track_remaining_ms, "
    "string session_remaining_kind, int session_remaining_ms, "
    "int display_elapsed_ms, int display_track_remaining_ms, int display_session_remaining_ms";

const char* session_name(SessionState state) {
    switch (state) {
    case SessionState::idle:
        return "idle";
    case SessionState::active:
        return "active";
    case SessionState::stopped:
        return "stopped";
    case SessionState::completed:
        return "completed";
    case SessionState::failed:
        return "failed";
    }
    return "unknown";
}
const char* player_name(PlayerState state) {
    switch (state) {
    case PlayerState::idle:
        return "idle";
    case PlayerState::loading:
        return "loading";
    case PlayerState::playing:
        return "playing";
    case PlayerState::paused:
        return "paused";
    case PlayerState::stopped:
        return "stopped";
    case PlayerState::ended:
        return "ended";
    case PlayerState::failed:
        return "failed";
    case PlayerState::ended_unverified:
        return "ended_unverified";
    }
    return "unknown";
}
const char* estimate_name(EstimateKind kind) {
    switch (kind) {
    case EstimateKind::unavailable:
        return "unavailable";
    case EstimateKind::finite:
        return "finite";
    case EstimateKind::unknown:
        return "unknown";
    case EstimateKind::unbounded:
        return "unbounded";
    }
    return "unknown";
}
long long milliseconds(std::optional<Milliseconds> value) {
    return value && *value >= Milliseconds::zero() ? value->count() : -1;
}
const MediaItem* selected(const ControllerSnapshot& state) {
    if (!state.current)
        return nullptr;
    const auto index = state.playlist->index_of(*state.current);
    return index ? state.playlist->at(*index) : nullptr;
}
void string_value(calldata_t* data, const char* field, const std::string& value) {
    calldata_set_string(data, field, value.c_str());
}
template <class T> void decimal(calldata_t* data, const char* field, std::optional<T> value) {
    string_value(data, field, value ? std::to_string(*value) : std::string{});
}
void write_snapshot(calldata_t* data, const PublishedSnapshot& snapshot, bool runtime_failed) {
    const auto& s = snapshot.state;
    const auto* item = selected(s);
    const Metadata empty;
    const auto& metadata = item ? item->metadata : empty;
    calldata_set_int(data, "api_version", 1);
    string_value(data, "revision", std::to_string(snapshot.revision));
    decimal(data, "item_id", s.current);
    decimal(data, "token", s.token);
    calldata_set_string(data, "session_state", session_name(s.session));
    calldata_set_string(data, "player_state", player_name(s.player.state));
    calldata_set_bool(data, "runtime_failed", runtime_failed);
    calldata_set_bool(data, "source_active", s.source_active);
    calldata_set_bool(data, "streaming_established", s.streaming_established);
    calldata_set_bool(data, "waiting_for_stream", s.waiting_for_stream);
    calldata_set_bool(data, "waiting_for_discovery", s.waiting_for_discovery);
    calldata_set_bool(data, "seekable", s.token && s.player.seekable && !runtime_failed);
    string_value(data, "completed_items", std::to_string(s.completed_items));
    string_value(data, "unverified_completed_items", std::to_string(s.unverified_completed_items));
    string_value(data, "display_name", item ? item->display_name() : std::string{});
    string_value(data, "title", metadata.title);
    string_value(data, "artist", metadata.artist);
    string_value(data, "license", metadata.license);
    string_value(data, "copyright", metadata.copyright);
    calldata_set_int(data, "metadata_duration_ms", milliseconds(metadata.duration));
    calldata_set_int(data, "elapsed_ms", milliseconds(s.timing.elapsed));
    calldata_set_int(data, "duration_ms", milliseconds(s.timing.duration));
    calldata_set_string(data, "track_remaining_kind", estimate_name(s.timing.track_remaining.kind));
    calldata_set_int(data, "track_remaining_ms", milliseconds(s.timing.track_remaining.value));
    calldata_set_string(data, "session_remaining_kind",
                        estimate_name(s.timing.session_remaining.kind));
    calldata_set_int(data, "session_remaining_ms", milliseconds(s.timing.session_remaining.value));
    calldata_set_int(data, "display_elapsed_ms", milliseconds(s.timing.display.elapsed));
    calldata_set_int(data, "display_track_remaining_ms",
                     milliseconds(s.timing.display.track_remaining.value));
    calldata_set_int(data, "display_session_remaining_ms",
                     milliseconds(s.timing.display.session_remaining.value));
    // Set last so failure during construction cannot be mistaken for success.
    calldata_set_bool(data, "valid", true);
}

void get_snapshot(void* data, calldata_t* params) noexcept {
    if (!params)
        return;
    calldata_set_bool(params, "valid", false);
    try {
        auto& runtime = *static_cast<ControllerRuntime*>(data);
        const auto snapshot = runtime.snapshot();
        write_snapshot(params, *snapshot, bool(runtime.failure()));
    } catch (const std::exception& e) {
        blog(LOG_ERROR, "[obs-mplflow] Snapshot procedure: %s", e.what());
    } catch (...) {
        blog(LOG_ERROR, "[obs-mplflow] Snapshot procedure: unexpected exception");
    }
}

auto playback_fields(const ControllerSnapshot& s) {
    return std::tie(s.session, s.player.state, s.source_active, s.streaming_established,
                    s.waiting_for_stream, s.waiting_for_discovery, s.player.seekable,
                    s.completed_items, s.unverified_completed_items);
}
auto metadata_fields(const ControllerSnapshot& s) {
    const auto* item = selected(s);
    const Metadata empty;
    const auto& m = item ? item->metadata : empty;
    return std::make_tuple(item ? item->display_name() : std::string{}, m.title, m.artist,
                           m.license, m.copyright, m.duration);
}
auto timing_fields(const ControllerSnapshot& s) {
    const auto& t = s.timing;
    return std::tie(t.duration, t.display.elapsed, t.display.track_remaining.kind,
                    t.display.track_remaining.value, t.display.session_remaining.kind,
                    t.display.session_remaining.value);
}

// The C callback declaration's out qualifiers describe the query results.
// libobs does not enforce that callbacks actually populate those fields.
std::string procedure_declaration() {
    std::string declaration = std::string("void ") + snapshot_procedure + "(";
    std::string_view fields = snapshot_fields;
    for (;;) {
        const auto delimiter = fields.find(", ");
        declaration += "out ";
        declaration += fields.substr(0, delimiter);
        if (delimiter == std::string_view::npos)
            break;
        declaration += ", ";
        fields.remove_prefix(delimiter + 2);
    }
    return declaration + ")";
}
} // namespace

void register_snapshot_procedure(obs_source_t* source, ControllerRuntime& runtime) {
    auto* handler = obs_source_get_proc_handler(source);
    if (!handler)
        throw std::runtime_error("MPLFlow source procedure handler unavailable");
    const auto declaration = procedure_declaration();
    proc_handler_add(handler, declaration.c_str(), get_snapshot, &runtime);
}

bool register_snapshot_signal() {
    const auto declaration = std::string("void ") + snapshot_signal +
                             "(ptr source, bool playback_changed, bool track_changed, "
                             "bool metadata_changed, bool timing_changed, " +
                             snapshot_fields + ")";
    return signal_handler_add(obs_get_signal_handler(), declaration.c_str());
}

void SnapshotNotifier::publish(obs_source_t* source, const PublishedState& snapshot,
                               bool runtime_failed) {
    if (previous_ == snapshot && previous_failed_ == runtime_failed)
        return;
    const auto& s = snapshot->state;
    const auto* old = previous_ ? &previous_->state : nullptr;
    const bool playback =
        !old || previous_failed_ != runtime_failed || playback_fields(*old) != playback_fields(s);
    const bool track = !old || old->current != s.current || old->token != s.token;
    const bool metadata =
        !old || track ||
        (old->playlist != s.playlist && metadata_fields(*old) != metadata_fields(s));
    const bool timing = !old || track || timing_fields(*old) != timing_fields(s);
    if (playback || track || metadata || timing) {
        struct Calldata {
            calldata_t value{};
            ~Calldata() {
                calldata_free(&value);
            }
        } params;
        write_snapshot(&params.value, *snapshot, runtime_failed);
        calldata_set_ptr(&params.value, "source", source);
        calldata_set_bool(&params.value, "playback_changed", playback);
        calldata_set_bool(&params.value, "track_changed", track);
        calldata_set_bool(&params.value, "metadata_changed", metadata);
        calldata_set_bool(&params.value, "timing_changed", timing);
        // Synchronous host callbacks, no application lock held. They receive the
        // same snapshot as the change flags, even if a newer publication exists.
        signal_handler_signal(obs_get_signal_handler(), snapshot_signal, &params.value);
    }
    previous_ = snapshot;
    previous_failed_ = runtime_failed;
}

} // namespace playlist::obs
