// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/obs/obs_player.hpp"
#include "adapters/obs/obs_output.hpp"

#include <obs.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace playlist::obs {
using namespace playback;
using namespace std::chrono_literals;

namespace {
using DataRef = std::unique_ptr<obs_data_t, decltype(&obs_data_release)>;
using SourceRef = std::shared_ptr<obs_source_t>;

// Limit the initial network-input feature to direct HTTP(S) resources. This
// is a scheme/shape check, not a URL parser or a trust boundary. FFmpeg handles
// the actual authority, escaping, redirects and format negotiation.
bool supported_remote_url(std::string_view url) {
    const auto prefix = url.starts_with("https://") ? 8u : url.starts_with("http://") ? 7u : 0u;
    if (!prefix)
        return false;
    const auto authority = url.substr(prefix, url.find_first_of("/?#", prefix) - prefix);
    return !authority.empty() && std::none_of(url.begin(), url.end(), [](unsigned char ch) {
        return ch <= 0x20 || ch == 0x7f;
    });
}

bool same_status(const PlayerStatus& a, const PlayerStatus& b) {
    return a.state == b.state && a.position == b.position && a.duration == b.duration &&
           a.seekable == b.seekable;
}

// One private source and one callback context per attempt. Decoder callbacks
// never acquire the player mutex or invoke the event sink. Audio may be copied into
// the independent parent-output worker queue via ObsOutput.
struct Attempt {
    Attempt(PlaybackToken token, SourceRef source, ObsPlayer::Clock::time_point opened,
            bool local_file, std::shared_ptr<ObsOutput> output)
        : token(token), source(std::move(source)), opened(opened), local_file(local_file),
          output(std::move(output)), signals(obs_source_get_signal_handler(this->source.get())) {
        signal_handler_connect(signals, "media_ended", on_ended, this);
        obs_source_add_audio_capture_callback(this->source.get(), on_audio, this);
        // Own one active/showing lease per attempt; parent lifecycle is controlled
        // by the application, not by implicit child restart/stop behavior.
        obs_source_set_audio_mixers(this->source.get(), 0);
        obs_source_inc_active(this->source.get());
        if (this->output)
            this->output->publish(this->source);
    }

    ~Attempt() {
        // OBS 32.2.2 synchronizes both removals with callback dispatch. Keep
        // the source reference and this context alive until both have returned.
        if (output)
            output->publish({});
        signal_handler_disconnect(signals, "media_ended", on_ended, this);
        obs_source_remove_audio_capture_callback(source.get(), on_audio, this);
        obs_source_media_stop(source.get());
        obs_source_dec_active(source.get());
        // Source destruction may be deferred by libobs; never wait for the
        // destroy queue here (the parent could itself be destroyed on it).
    }

    Attempt(const Attempt&) = delete;
    Attempt& operator=(const Attempt&) = delete;

    static void on_ended(void* data, calldata_t*) noexcept {
        static_cast<Attempt*>(data)->ended.store(true, std::memory_order_release);
    }

    static void on_audio(void* data, obs_source_t* source, const audio_data* audio,
                         bool muted) noexcept {
        auto& attempt = *static_cast<Attempt*>(data);
        if (audio && audio->frames)
            attempt.audio_seen.store(true, std::memory_order_release);
        if (attempt.output)
            attempt.output->forward_audio(source, audio, muted);
    }

    const PlaybackToken token;
    const SourceRef source;
    const ObsPlayer::Clock::time_point opened;
    const bool local_file;
    const std::shared_ptr<ObsOutput> output;
    signal_handler_t* const signals;
    std::atomic<bool> ended{false};
    std::atomic<bool> audio_seen{false};
    bool ready = false;
    std::optional<bool> pause_requested;
};

struct Pending {
    std::optional<LoadRequest> load;
    std::optional<bool> pause;
    std::optional<Milliseconds> seek;
};
} // namespace

struct ObsPlayer::Impl {
    explicit Impl(Milliseconds opening_timeout, Now now, std::shared_ptr<ObsOutput> output)
        : opening_timeout_(opening_timeout), now_(std::move(now)), output_(std::move(output)) {
        if (opening_timeout_ <= 0ms || !now_)
            throw std::invalid_argument("OBS player requires a positive timeout and a clock");
        if (!obs_initialized() || !obs_get_video() || !obs_get_audio())
            throw std::logic_error("OBS player requires initialized audio and video");
    }

    ~Impl() {
        // Do not hold the player mutex: the in-flight tick may be publishing.
        obs_remove_tick_callback(on_tick, this);
        set_event_sink({});
        attempt_.reset();
    }

    void start() {
        obs_add_tick_callback(on_tick, this);
    }

    void set_event_sink(EventSink sink) {
        std::lock_guard lock(mutex_);
        sink_ = std::move(sink);
    }

    void load(LoadRequest request) {
        std::lock_guard lock(mutex_);
        token_ = request.token;
        pending_ = {};
        pending_.load = std::move(request);
        status_ = {PlayerState::loading, {}, {}, false};
        publish_locked(*token_);
    }

    void pause(bool paused) {
        std::lock_guard lock(mutex_);
        if (token_)
            pending_.pause = paused;
    }

    void stop() {
        std::lock_guard lock(mutex_);
        const auto token = std::exchange(token_, std::nullopt);
        pending_ = {};
        status_ = {PlayerState::stopped, {}, {}, false};
        if (token)
            publish_locked(*token);
    }

    void seek(Milliseconds position) {
        std::lock_guard lock(mutex_);
        if (token_ && status_.seekable && status_.duration &&
            (status_.state == PlayerState::playing || status_.state == PlayerState::paused)) {
            pending_.seek = std::clamp(position, 0ms, *status_.duration);
        }
    }

    PlayerStatus status() const {
        std::lock_guard lock(mutex_);
        return status_;
    }

  private:
    static void on_tick(void* data, float) noexcept {
        try {
            static_cast<Impl*>(data)->tick();
        } catch (const std::exception& e) {
            blog(LOG_ERROR, "[obs-mplflow] Player tick: %s", e.what());
        } catch (...) {
            blog(LOG_ERROR, "[obs-mplflow] Player tick: unexpected exception");
        }
    }

    void publish_locked(PlaybackToken token) {
        // The Player contract requires an enqueue-only, non-reentrant sink.
        // Holding this mutex makes sink detachment a quiescence boundary.
        if (sink_)
            sink_({token, StateChanged{status_}});
    }

    bool current(PlaybackToken token) const {
        std::lock_guard lock(mutex_);
        return token_ == token;
    }

    void publish(PlaybackToken token, PlayerStatus status) {
        std::lock_guard lock(mutex_);
        if (token_ != token || same_status(status_, status))
            return;
        status_ = std::move(status);
        publish_locked(token);
    }

    void fail(PlaybackToken token, std::string message) {
        // Retire the OBS callback context before notifying the controller.
        attempt_.reset();
        std::lock_guard lock(mutex_);
        if (token_ != token)
            return;
        token_.reset();
        pending_ = {};
        status_ = {PlayerState::failed, {}, {}, false};
        if (sink_)
            sink_({token, PlaybackFailed{std::move(message)}});
    }

    void end_unverified(PlaybackToken token) {
        // Preserve the last observed timeline, never sample the rewound source
        // or manufacture an exact final position from estimated duration.
        attempt_.reset();
        std::lock_guard lock(mutex_);
        if (token_ != token)
            return;
        token_.reset();
        pending_ = {};
        status_.state = PlayerState::ended_unverified;
        status_.seekable = false;
        publish_locked(token);
    }

    std::optional<std::string> open(const LoadRequest& request) {
        const auto* local = std::get_if<LocalFile>(&request.location);
        if (request.options.speed_percent < 1 || request.options.speed_percent > 200)
            return "OBS Media Source supports speed from 1 to 200 percent";

        std::string locator;
        if (local) {
            if (!local->path.is_absolute())
                return "OBS media source requires an absolute local path";
            try {
                const auto path = local->path.u8string();
                locator.assign(path.begin(), path.end());
            } catch (const std::exception& e) {
                return std::string{"Cannot encode media path as UTF-8: "} + e.what();
            }
            if (locator.find('\0') != std::string::npos)
                return "OBS media path contains an embedded NUL";
        } else {
            locator = std::get<RemoteMedia>(request.location).url;
            if (!supported_remote_url(locator))
                return "OBS remote input requires a direct http:// or https:// media URL";
            // OBS 32.2.2 forces non-seekable network inputs to 100%. Do not
            // silently violate the controller's loaded-speed/timing contract.
            if (request.options.speed_percent != 100)
                return "OBS remote media requires 100 percent playback speed";
        }

        if (!(obs_get_source_output_flags("ffmpeg_source") & OBS_SOURCE_CONTROLLABLE_MEDIA))
            return "OBS ffmpeg_source is unavailable (load the obs-ffmpeg module)";

        // Create with no resource, then subscribe before supplying the real
        // locator. Creating directly with a file can start decoding before
        // media_ended can be connected. Update is deferred to the source tick.
        DataRef settings{obs_data_create(), obs_data_release};
        if (!settings)
            return "Cannot allocate OBS media source settings";
        const auto* input_key = local ? "local_file" : "input";
        obs_data_set_bool(settings.get(), "is_local_file", local != nullptr);
        obs_data_set_string(settings.get(), input_key, "");
        if (local) {
            obs_data_set_string(settings.get(), "ffmpeg_options", "protocol_whitelist=file");
        } else {
            // Keep the native network path (including its interrupt callback).
            // Do not enable OBS's seekable option: that treats remote as local.
            // Restrict nested FFmpeg protocols to HTTP(S) and their transports.
            // rw_timeout is a per-I/O hint, not a hard shutdown deadline.
            obs_data_set_bool(settings.get(), "seekable", false);
            obs_data_set_string(settings.get(), "input_format", "");
            obs_data_set_string(settings.get(), "ffmpeg_options",
                                "protocol_whitelist=http,https,tcp,tls,httpproxy,crypto "
                                "rw_timeout=10000000 tls_verify=1");
            // Media Source has no reconnect-disable setting. Delay its retry;
            // we retire the child on the first observed terminal signal/state.
            obs_data_set_int(settings.get(), "reconnect_delay_sec", 60);
            obs_data_set_bool(settings.get(), "log_changes", false);
        }
        obs_data_set_bool(settings.get(), "looping", false);
        obs_data_set_bool(settings.get(), "restart_on_activate", false);
        obs_data_set_bool(settings.get(), "clear_on_media_end", true);
        obs_data_set_bool(settings.get(), "hw_decode", request.options.hardware_decoding);
        obs_data_set_bool(settings.get(), "close_when_inactive",
                          request.options.close_when_inactive);
        obs_data_set_int(settings.get(), "speed_percent", request.options.speed_percent);

        auto* raw = obs_source_create_private("ffmpeg_source", "MPLFlow decoder", settings.get());
        if (!raw)
            return "Cannot create private OBS media source";
        SourceRef source{raw, obs_source_release};
        if (!source || obs_obj_invalid(source.get()))
            return "Cannot create private OBS media source";
        if (!obs_source_get_signal_handler(source.get()))
            return "OBS media source has no signal handler";

        attempt_ = std::make_unique<Attempt>(request.token, std::move(source), now_(),
                                             local != nullptr, output_);
        // A separate data object avoids mutating the settings retained by OBS
        // before obs_source_update has applied them.
        DataRef input{obs_data_create(), obs_data_release};
        if (!input)
            return "Cannot allocate OBS media input settings";
        obs_data_set_string(input.get(), input_key, locator.c_str());
        obs_source_update(attempt_->source.get(), input.get());
        return {};
    }

    void tick() {
        // The OBS video thread alone owns the attempt. The controller thread
        // can replace or retire a request while a tick is opening/sampling.
        // No libobs call runs under the publication/command mutex.
        Pending commands;
        std::optional<PlaybackToken> token;
        {
            std::lock_guard lock(mutex_);
            token = token_;
            commands = std::exchange(pending_, {});
        }
        if (!token) {
            attempt_.reset();
            return;
        }
        if (commands.load) {
            attempt_.reset();
            if (!current(*token))
                return;
            if (auto error = open(*commands.load)) {
                fail(*token, std::move(*error));
                return;
            }
        }
        if (!attempt_ || attempt_->token != *token || !current(*token)) {
            attempt_.reset();
            return;
        }
        if (commands.pause)
            attempt_->pause_requested = commands.pause;
        sample(commands.seek);
    }

    void sample(std::optional<Milliseconds> seek_requested) {
        auto& attempt = *attempt_;
        const auto token = attempt.token;
        auto* source = attempt.source.get();
        const auto state = obs_source_media_get_state(source);
        // Explicit failure or unexpected stop takes precedence over an end signal.
        if (state == OBS_MEDIA_STATE_ERROR || state == OBS_MEDIA_STATE_STOPPED) {
            fail(token, "OBS media source stopped or failed unexpectedly");
            return;
        }
        // Media Source conflates EOF and decoder failures. Preserve uncertainty
        // after output evidence, including audio that starts and ends between ticks.
        // For a remote input this can also be a disconnection. The latched
        // signal wins even if OBS has already tried to reconnect the child.
        // A terminal video width may reflect a preloaded frame, so use only a
        // readiness observation made on an earlier active sample for video.
        if (attempt.ended.load(std::memory_order_acquire) || state == OBS_MEDIA_STATE_ENDED) {
            if (attempt.ready || attempt.audio_seen.load(std::memory_order_acquire))
                end_unverified(token);
            else
                fail(token, "OBS media ended before decoded output was observed");
            return;
        }

        // media_started/PLAYING can precede asynchronous decoder open. Wait
        // for actual audio output or an async video dimension on this source.
        // Do not consume obs_source_get_frame: that removes the render frame.
        const bool active = state == OBS_MEDIA_STATE_PLAYING || state == OBS_MEDIA_STATE_PAUSED;
        if (!attempt.ready && active &&
            (attempt.audio_seen.load(std::memory_order_acquire) || obs_source_get_width(source))) {
            attempt.ready = true;
        }
        if (!attempt.ready) {
            if (now_() - attempt.opened >= opening_timeout_)
                fail(token, "OBS media source timed out waiting for decoded output");
            return;
        }
        if (!active) {
            publish(token, {PlayerState::loading, {}, {}, false});
            return;
        }

        const auto duration = obs_source_media_get_duration(source);
        const auto position = obs_source_media_get_time(source);
        PlayerStatus next{state == OBS_MEDIA_STATE_PAUSED ? PlayerState::paused
                                                          : PlayerState::playing,
                          {},
                          {},
                          false};
        if (duration > 0) {
            next.duration = Milliseconds{duration};
            // A finite duration does not prove a remote stream is seekable.
            // Local finite media keeps the existing best-effort seek contract.
            next.seekable = attempt.local_file;
        }
        if (position >= 0)
            next.position = Milliseconds{position};

        if (current(token)) {
            // These calls enqueue actions, not acknowledgements. In particular,
            // do not publish the requested seek position or requested pause state.
            if (attempt.pause_requested) {
                obs_source_media_play_pause(source, *attempt.pause_requested);
                attempt.pause_requested.reset();
            }
            if (seek_requested && next.seekable)
                obs_source_media_set_time(source,
                                          std::clamp(*seek_requested, 0ms, *next.duration).count());
        }
        publish(token, std::move(next));
    }

    const Milliseconds opening_timeout_;
    const Now now_;
    const std::shared_ptr<ObsOutput> output_;
    // All fields below except attempt_ are accessed under mutex_. The tick
    // is quiesced before destructor access to attempt_.
    mutable std::mutex mutex_;
    EventSink sink_;
    std::optional<PlaybackToken> token_;
    Pending pending_;
    PlayerStatus status_;
    std::unique_ptr<Attempt> attempt_;
};

ObsPlayer::ObsPlayer(Milliseconds opening_timeout, Now now, std::shared_ptr<ObsOutput> output)
    : impl_(std::make_unique<Impl>(opening_timeout, std::move(now), std::move(output))) {
    impl_->start();
}

ObsPlayer::~ObsPlayer() = default;

void ObsPlayer::set_event_sink(EventSink sink) {
    impl_->set_event_sink(std::move(sink));
}

void ObsPlayer::load(LoadRequest request) {
    impl_->load(std::move(request));
}

void ObsPlayer::pause() {
    impl_->pause(true);
}

void ObsPlayer::resume() {
    impl_->pause(false);
}

void ObsPlayer::stop() {
    impl_->stop();
}

void ObsPlayer::seek(Milliseconds position) {
    impl_->seek(position);
}

PlayerStatus ObsPlayer::status() const {
    return impl_->status();
}

} // namespace playlist::obs
