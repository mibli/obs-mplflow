// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/discovery/worker.hpp"
#include "adapters/obs/editor_registry.hpp"
#include "adapters/obs/obs_output.hpp"
#include "adapters/obs/obs_player.hpp"
#include "adapters/obs/scripting.hpp"
#include "adapters/obs/source_settings.hpp"
#include "application/playback/controller_runtime.hpp"

#include <obs-module.h>

#include <stdexcept>
#include <utility>

#ifdef PLAYLIST_OBS_QT_EDITOR
#include "adapters/obs/obs_frontend.hpp"
#endif

OBS_DECLARE_MODULE()

namespace playlist::obs {
using namespace playback;
using namespace std::chrono_literals;

namespace {
constexpr char source_id[] = "obs_mplflow_source";
constexpr auto end_policy =
#ifdef PLAYLIST_OBS_ACCEPT_UNVERIFIED_ENDS
    UnverifiedEndPolicy::accept;
#else
    UnverifiedEndPolicy::reject;
#endif

// Runtime and output remain exclusively owned by the source. Editor access is
// detachable and never retains an OBS source or player.
class Source final {
  public:
    Source(obs_data_t* data, obs_source_t* parent)
        : output_(std::make_shared<ObsOutput>(parent)), parent_(parent) {
        const auto config = read_configuration(data);
        auto controller = persistence::restore(
            config, std::make_unique<ObsPlayer>(10s, ObsPlayer::Clock::now, output_),
            discovery::make_default_worker(), end_policy);
        runtime_ =
            std::make_shared<ControllerRuntime>(std::move(controller), CompletionDelivery::queue);
        access_ = std::make_shared<RuntimeAccess>(runtime_);
        const auto* registry =
            static_cast<std::shared_ptr<EditorRegistry>*>(obs_source_get_type_data(parent));
        if (!registry || !*registry)
            throw std::runtime_error("MPLFlow source registry unavailable");
        registry_ = *registry;
        registry_->add(parent_, access_, read_completion_action(data));
        try {
            register_snapshot_procedure(parent_, *runtime_);
        } catch (...) {
            registry_->remove(parent_);
            throw;
        }
    }

    ~Source() {
        access_->detach();
        registry_->remove(parent_);
    }

    void post(Command command) {
        if (!runtime_->post(std::move(command)))
            throw std::runtime_error("Playlist runtime no longer accepts commands");
    }

    [[nodiscard]] PublishedState snapshot() const {
        return runtime_->snapshot();
    }

    void save(obs_data_t* data) const {
        // Host save may hold libobs source locks. Never wait here for the
        // controller, decoder, filesystem or GUI. Capture one publication.
        write_configuration(data, snapshot()->state);
        write_completion_action(data, registry_->completion_action(parent_));
    }

    void play_pause(bool pause) {
        if (pause)
            post(Pause{});
        else if (snapshot()->state.session == SessionState::active)
            post(Resume{});
        else
            post(Start{});
    }

    void restart() {
        // Native media restart starts a new session, unlike selecting a track.
        post(Stop{});
        post(Start{});
    }

    void seek(int64_t time) {
        const auto state = snapshot();
        if (state->state.token && state->state.player.seekable)
            post(Seek{Milliseconds{time}, state->state.token});
    }

    // Called only by OBS on the parent source video tick. Native media actions
    // have their own libobs signals, but Qt/automatic starts bypass those actions.
    // Publish observed playback once per attempt, not optimistic load requests.
    void tick() {
        // Drain the runtime FIFO, not the most recent snapshot: a fast restart
        // must not erase a historical completion before the next video tick.
        for (const auto& event : runtime_->take_completions()) {
            const bool current =
                !runtime_->failure() && current_completion(event, snapshot()->state);
            if (current) {
                registry_->publish_completion(parent_, event);
                obs_source_media_ended(parent_);
            }
            emit_completion(event, current);
        }
        const auto published = snapshot();
        const bool failed = bool(runtime_->failure());
        const auto& s = published->state;
        if (!failed && s.session == SessionState::active && s.token &&
            s.player.state == PlayerState::playing && started_token_ != s.token) {
            started_token_ = s.token;
            obs_source_media_started(parent_);
        }
        notifier_.publish(parent_, published, failed);
    }

    [[nodiscard]] obs_media_state state() const {
        if (runtime_->failure())
            return OBS_MEDIA_STATE_ERROR;
        const auto published = snapshot();
        const auto& s = published->state;
        switch (s.session) {
        case SessionState::idle:
            // OBS 32.2.2 shows a restart icon for NONE but does not handle its
            // play/pause click. Idle is restartable at the host boundary.
        case SessionState::stopped:
            return OBS_MEDIA_STATE_STOPPED;
        case SessionState::completed:
            return OBS_MEDIA_STATE_ENDED;
        case SessionState::failed:
            return OBS_MEDIA_STATE_ERROR;
        case SessionState::active:
            if (s.player.state == PlayerState::paused)
                return OBS_MEDIA_STATE_PAUSED;
            if (s.player.state == PlayerState::playing)
                return OBS_MEDIA_STATE_PLAYING;
            return OBS_MEDIA_STATE_OPENING;
        }
        return OBS_MEDIA_STATE_ERROR;
    }

    const std::shared_ptr<ObsOutput> output_;

  private:
    void emit_completion(const SessionCompleted& event, bool current) const {
        // Decimal strings preserve all uint64/size_t values across libobs and Lua.
        const auto token = std::to_string(event.final_token);
        const auto completed = std::to_string(event.completed_items);
        const auto unverified = std::to_string(event.unverified_completed_items);
        calldata_t params{};
        calldata_set_ptr(&params, "source", parent_);
        calldata_set_string(&params, "final_token", token.c_str());
        calldata_set_string(&params, "reason",
                            event.reason == CompletionReason::item_limit ? "item_limit"
                                                                         : "traversal_exhausted");
        calldata_set_string(&params, "completed_items", completed.c_str());
        calldata_set_string(&params, "unverified_completed_items", unverified.c_str());
        calldata_set_bool(&params, "source_active", event.source_active);
        calldata_set_bool(&params, "streaming_established", event.streaming_established);
        calldata_set_bool(&params, "current", current);
        // Synchronous host callbacks on the video thread, no application locks held.
        signal_handler_signal(obs_get_signal_handler(), completion_signal, &params);
        calldata_free(&params);
    }

    std::shared_ptr<ControllerRuntime> runtime_;
    obs_source_t* parent_;
    std::shared_ptr<EditorRegistry> registry_;
    std::shared_ptr<RuntimeAccess> access_;
    SnapshotNotifier notifier_;
    std::optional<PlaybackToken> started_token_; // Parent video thread only.
};

template <class F> void guarded(void* data, F&& f) noexcept {
    if (!data)
        return;
    try {
        f(*static_cast<Source*>(data));
    } catch (const std::exception& e) {
        blog(LOG_ERROR, "[obs-mplflow] Source: %s", e.what());
    } catch (...) {
        blog(LOG_ERROR, "[obs-mplflow] Source: unexpected exception");
    }
}

template <class T, class F> T query(void* data, T fallback, F&& f) noexcept {
    guarded(data, [&](Source& source) { fallback = f(source); });
    return fallback;
}

const char* name(void*) noexcept {
    return "MPLFlow Media Playlist";
}
void* create(obs_data_t* data, obs_source_t* parent) noexcept {
    try {
        return new Source(data, parent);
    } catch (const std::exception& e) {
        blog(LOG_ERROR, "[obs-mplflow] Source creation: %s", e.what());
    } catch (...) {
        blog(LOG_ERROR, "[obs-mplflow] Source creation: unexpected exception");
    }
    return nullptr;
}
void destroy(void* data) noexcept {
    delete static_cast<Source*>(data);
}
void save(void* data, obs_data_t* settings) noexcept {
    guarded(data, [&](Source& source) { source.save(settings); });
}
void activate(void* data) noexcept {
    guarded(data, [](Source& source) { source.post(SetSourceActive{true}); });
}
void deactivate(void* data) noexcept {
    guarded(data, [](Source& source) { source.post(SetSourceActive{false}); });
}
void tick(void* data, float) noexcept {
    guarded(data, [](Source& source) { source.tick(); });
}
void render(void* data, gs_effect_t*) noexcept {
    guarded(data, [](Source& source) { source.output_->render(); });
}
uint32_t width(void* data) noexcept {
    return query(data, uint32_t{0}, [](Source& source) { return source.output_->width(); });
}
uint32_t height(void* data) noexcept {
    return query(data, uint32_t{0}, [](Source& source) { return source.output_->height(); });
}
gs_color_space color_space(void* data, size_t count, const gs_color_space* preferred) noexcept {
    return query(data, GS_CS_SRGB,
                 [&](Source& source) { return source.output_->color_space(count, preferred); });
}
void play_pause(void* data, bool pause) noexcept {
    guarded(data, [&](Source& source) { source.play_pause(pause); });
}
void restart(void* data) noexcept {
    guarded(data, [](Source& source) { source.restart(); });
}
void stop(void* data) noexcept {
    guarded(data, [](Source& source) { source.post(Stop{}); });
}
void next(void* data) noexcept {
    guarded(data, [](Source& source) { source.post(Next{}); });
}
void previous(void* data) noexcept {
    guarded(data, [](Source& source) { source.post(Previous{}); });
}
int64_t duration(void* data) noexcept {
    return query(data, int64_t{0}, [](Source& source) {
        return source.snapshot()->state.player.duration.value_or(0ms).count();
    });
}
int64_t time(void* data) noexcept {
    return query(data, int64_t{0}, [](Source& source) {
        return source.snapshot()->state.player.position.value_or(0ms).count();
    });
}
void set_time(void* data, int64_t time) noexcept {
    guarded(data, [&](Source& source) { source.seek(time); });
}
obs_media_state state(void* data) noexcept {
    return query(data, OBS_MEDIA_STATE_ERROR, [](Source& source) { return source.state(); });
}
// A descriptor query may have no live source. No configuration is edited here.
obs_properties_t* properties(void*) noexcept {
    auto* props = obs_properties_create();
    if (!props)
        return nullptr;
    if (auto* message = obs_properties_add_text(
            props, "playlist_manager_info",
            "To configure this source, close this dialog and open Tools > MPLFlow: Edit playlist, "
            "then select the source name. If the menu is unavailable, install a build "
            "with Qt editor support.",
            OBS_TEXT_INFO))
        obs_property_text_set_info_word_wrap(message, true);
    return props;
}
void defaults(obs_data_t* data) noexcept {
    obs_data_set_default_string(data, configuration_key, "");
}
} // namespace

void register_source(const std::shared_ptr<EditorRegistry>& registry) {
    obs_source_info info{};
    info.id = source_id;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_CUSTOM_DRAW |
                        OBS_SOURCE_CONTROLLABLE_MEDIA;
    info.get_name = name;
    info.create = create;
    info.destroy = destroy;
    info.save = save;
    info.activate = activate;
    info.deactivate = deactivate;
    info.video_tick = tick;
    info.video_render = render;
    info.get_width = width;
    info.get_height = height;
    info.video_get_color_space = color_space;
    info.media_play_pause = play_pause;
    info.media_restart = restart;
    info.media_stop = stop;
    info.media_next = next;
    info.media_previous = previous;
    info.media_get_duration = duration;
    info.media_get_time = time;
    info.media_set_time = set_time;
    info.media_get_state = state;
    info.get_defaults = defaults;
    info.get_properties = properties;
    info.icon_type = OBS_ICON_TYPE_MEDIA;
    info.type_data = new std::shared_ptr<EditorRegistry>(registry);
    info.free_type_data = [](void* data) {
        delete static_cast<std::shared_ptr<EditorRegistry>*>(data);
    };
    obs_register_source(&info);
}
} // namespace playlist::obs

const char* obs_module_name() {
    return "MPLFlow";
}

const char* obs_module_description() {
    return "Media playlists and completion-driven scene automation for OBS Studio";
}

bool obs_module_load() {
    try {
        if (!signal_handler_add(obs_get_signal_handler(), playlist::obs::completion_signal_decl))
            throw std::runtime_error("MPLFlow completion signal registration failed");
        if (!playlist::obs::register_snapshot_signal())
            throw std::runtime_error("MPLFlow snapshot signal registration failed");
        auto registry = std::make_shared<playlist::obs::EditorRegistry>();
        playlist::obs::register_source(registry);
#ifdef PLAYLIST_OBS_QT_EDITOR
        // Registration remains usable even if no GUI frontend is available.
        playlist::obs::install_frontend(std::move(registry));
#endif
        return true;
    } catch (const std::exception& e) {
        blog(LOG_ERROR, "[obs-mplflow] Module load: %s", e.what());
        return false;
    } catch (...) {
        return false;
    }
}

#ifdef PLAYLIST_OBS_QT_EDITOR
void obs_module_unload() {
    playlist::obs::uninstall_frontend();
}
#endif
