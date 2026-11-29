#pragma once

#include "application/playback/player.hpp"

#include <memory>

namespace playlist::obs {

class ObsOutput;

// Experimental OBS 32.2.2 Media Source adapter. See OBS_BACKEND.md for the
// supported subset. Media Source can report unverified ends, not authoritative EOF.
// Construct with an initialized OBS audio/video context; destroy before OBS
// shutdown, outside OBS tick callbacks and the event sink. The Player owner
// may run on its controller thread. OBS operations execute on the video tick,
// except callback registration/removal and final source reference release.
class ObsPlayer final : public playback::Player {
  public:
    using Clock = std::chrono::steady_clock;
    using Now = std::function<Clock::time_point()>;

    explicit ObsPlayer(playback::Milliseconds opening_timeout = std::chrono::seconds{10},
                       Now now = Clock::now, std::shared_ptr<ObsOutput> output = {});
    ~ObsPlayer() override;

    void set_event_sink(playback::EventSink sink) override;
    void load(playback::LoadRequest request) override;
    void pause() override;
    void resume() override;
    void stop() override;
    void seek(playback::Milliseconds position) override;
    [[nodiscard]] playback::PlayerStatus status() const override;

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace playlist::obs
