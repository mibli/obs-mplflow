// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "application/playback/player.hpp"
#include <condition_variable>
#include <mutex>
#include <thread>

namespace playlist::preview {
// Silent demonstration backend. Local media have a synthetic duration; URLs
// have unknown duration. No decoding or filesystem/network access takes place.
class SimulatedPlayer final : public playback::Player {
  public:
    SimulatedPlayer();
    ~SimulatedPlayer() override;
    void set_event_sink(playback::EventSink sink) override;
    void load(playback::LoadRequest request) override;
    void pause() override;
    void resume() override;
    void stop() override;
    void seek(playback::Milliseconds position) override;
    [[nodiscard]] playback::PlayerStatus status() const override;

  private:
    void publish();         // mutex held; sink must only enqueue
    void sample_position(); // mutex held; uses current playback anchor
    void run(std::stop_token stop);
    mutable std::mutex mutex_;
    std::condition_variable_any ready_;
    playback::EventSink sink_;
    playback::PlayerStatus status_;
    playback::PlaybackToken token_ = 0;
    unsigned speed_ = 100;
    std::chrono::steady_clock::time_point sampled_;
    playback::Milliseconds base_position_{0};
    std::jthread thread_;
};
} // namespace playlist::preview
