#include "adapters/discovery/worker.hpp"
#include "adapters/obs/native_settings.hpp"
#include "adapters/obs/obs_output.hpp"
#include "adapters/obs/obs_player.hpp"
#include "adapters/persistence/json_codec.hpp"
#include "application/playback/controller_runtime.hpp"

#include <obs-module.h>

#include <limits>
#include <stdexcept>
#include <utility>

OBS_DECLARE_MODULE()

namespace playlist::obs {
using namespace playback;
using namespace std::chrono_literals;

namespace {
constexpr char source_id[] = "experimental_playlist_source";
constexpr char files_key[] = "files";
constexpr char state_key[] = "playlist_state";
constexpr char shuffle_key[] = "shuffle";
constexpr char loop_key[] = "loop";
constexpr char limit_key[] = "item_limit";
constexpr auto end_policy =
#ifdef PLAYLIST_OBS_ACCEPT_UNVERIFIED_ENDS
    UnverifiedEndPolicy::accept;
#else
    UnverifiedEndPolicy::reject;
#endif

struct Settings {
    std::vector<std::filesystem::path> files;
    PlaybackPolicy policy;
};

Settings read_settings(obs_data_t* data) {
    Settings settings;
    using ArrayRef = std::unique_ptr<obs_data_array_t, decltype(&obs_data_array_release)>;
    using DataRef = std::unique_ptr<obs_data_t, decltype(&obs_data_release)>;
    const ArrayRef files{obs_data_get_array(data, files_key), obs_data_array_release};
    if (files) {
        for (size_t i = 0; i < obs_data_array_count(files.get()); ++i) {
            const DataRef item{obs_data_array_item(files.get(), i), obs_data_release};
            if (!item)
                throw std::invalid_argument("Invalid OBS file list item");
            const std::string path = obs_data_get_string(item.get(), "value");
            auto native = std::filesystem::path(std::u8string(path.begin(), path.end()));
            if (!native.is_absolute())
                throw std::invalid_argument("OBS file list requires absolute paths");
            settings.files.push_back(std::move(native));
        }
    }
    const auto limit = obs_data_get_int(data, limit_key);
    if (limit < 0 || static_cast<unsigned long long>(limit) > std::numeric_limits<size_t>::max())
        throw std::invalid_argument("Invalid OBS completion limit");
    settings.policy = {obs_data_get_bool(data, shuffle_key), obs_data_get_bool(data, loop_key),
                       limit ? std::optional<size_t>{static_cast<size_t>(limit)} : std::nullopt};
    return settings;
}

std::vector<Command> plan(const ControllerSnapshot& state, const Settings& settings) {
    auto commands = plan_local_files(*state.playlist, settings.files);
    if (state.policy.shuffle != settings.policy.shuffle ||
        state.policy.loop != settings.policy.loop ||
        state.policy.item_limit != settings.policy.item_limit)
        commands.push_back(SetPlaybackPolicy{settings.policy});
    return commands;
}

// OBS create/update/video_tick own the settings mailbox. Runtime is never
// replaced during source lifetime; transport readers use immutable snapshots.
class Source final {
  public:
    Source(obs_data_t* data, obs_source_t* parent) : output_(std::make_shared<ObsOutput>(parent)) {
        const auto desired = read_settings(data);
        persistence::Configuration config;
        config.playlist = std::make_shared<const Playlist>();
        const std::string saved = obs_data_get_string(data, state_key);
        if (!saved.empty())
            config = persistence::json::deserialize(saved);
        auto controller = persistence::restore(
            config, std::make_unique<ObsPlayer>(10s, ObsPlayer::Clock::now, output_),
            discovery::make_default_worker(), end_policy);
        // Queue initial configuration before any activation/transport command.
        for (auto& command : plan(controller->snapshot(), desired))
            controller->post(std::move(command));
        runtime_ = std::make_unique<ControllerRuntime>(std::move(controller));
        fence_ = runtime_->post_fence();
    }

    void update(obs_data_t* data) {
        desired_ = read_settings(data);
    }

    void tick() {
        const auto state = runtime_->snapshot();
        if (fence_ && state->state.completed_fence < *fence_)
            return;
        fence_.reset();
        if (desired_) {
            auto desired = std::exchange(desired_, std::nullopt);
            auto commands = plan(state->state, *desired);
            for (auto& command : commands)
                post(std::move(command));
            if (!commands.empty())
                fence_ = runtime_->post_fence();
        }
    }

    void post(Command command) {
        if (!runtime_->post(std::move(command)))
            throw std::runtime_error("Playlist runtime no longer accepts commands");
    }

    [[nodiscard]] PublishedState snapshot() const {
        return runtime_->snapshot();
    }

    void save(obs_data_t* data) const {
        // Save one coherent acknowledged revision. Native file/policy fields
        // are independently saved by OBS, and are reconciled on the next load.
        const auto json = persistence::json::serialize(persistence::capture(snapshot()->state));
        obs_data_set_string(data, state_key, json.c_str());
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

    [[nodiscard]] obs_media_state state() const {
        if (runtime_->failure())
            return OBS_MEDIA_STATE_ERROR;
        const auto published = snapshot();
        const auto& s = published->state;
        switch (s.session) {
        case SessionState::idle:
            return OBS_MEDIA_STATE_NONE;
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
    std::unique_ptr<ControllerRuntime> runtime_;
    std::optional<Settings> desired_;
    std::optional<uint64_t> fence_;
};

template <class F> void guarded(void* data, F&& f) noexcept {
    if (!data)
        return;
    try {
        f(*static_cast<Source*>(data));
    } catch (const std::exception& e) {
        blog(LOG_ERROR, "Playlist source: %s", e.what());
    } catch (...) {
        blog(LOG_ERROR, "Playlist source: unexpected exception");
    }
}

template <class T, class F> T query(void* data, T fallback, F&& f) noexcept {
    guarded(data, [&](Source& source) { fallback = f(source); });
    return fallback;
}

const char* name(void*) noexcept {
    return "Playlist Source (experimental)";
}
void* create(obs_data_t* data, obs_source_t* parent) noexcept {
    try {
        return new Source(data, parent);
    } catch (const std::exception& e) {
        blog(LOG_ERROR, "Playlist source creation: %s", e.what());
    } catch (...) {
        blog(LOG_ERROR, "Playlist source creation: unexpected exception");
    }
    return nullptr;
}
void destroy(void* data) noexcept {
    delete static_cast<Source*>(data);
}
void update(void* data, obs_data_t* settings) noexcept {
    guarded(data, [&](Source& source) { source.update(settings); });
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
void defaults(obs_data_t* data) noexcept {
    obs_data_set_default_bool(data, shuffle_key, false);
    obs_data_set_default_bool(data, loop_key, false);
    obs_data_set_default_int(data, limit_key, 0);
}
obs_properties_t* properties(void*) noexcept {
    auto* props = obs_properties_create();
    if (!props)
        return nullptr;
    obs_properties_set_flags(props, OBS_PROPERTIES_DEFER_UPDATE);
    obs_properties_add_editable_list(props, files_key, "Local media files",
                                     OBS_EDITABLE_LIST_TYPE_FILES, "All files (*)", nullptr);
    obs_properties_add_bool(props, shuffle_key, "Shuffle");
    obs_properties_add_bool(props, loop_key, "Loop");
    obs_properties_add_int(props, limit_key, "Completion limit (0 = unlimited)", 0, 1000000, 1);
    return props;
}
} // namespace

void register_source() noexcept {
    obs_source_info info{};
    info.id = source_id;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_CUSTOM_DRAW |
                        OBS_SOURCE_CONTROLLABLE_MEDIA;
    info.get_name = name;
    info.create = create;
    info.destroy = destroy;
    info.update = update;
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
    obs_register_source(&info);
}
} // namespace playlist::obs

bool obs_module_load() {
    playlist::obs::register_source();
    return true;
}
