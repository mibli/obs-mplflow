// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <obs.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace playlist::obs {

// A source-private output bridge, independent of ControllerRuntime lifetime.
// The parent is borrowed until its destroy callback returns. Destroy this bridge
// outside OBS render/tick/capture callbacks, after destroying the player.
class ObsOutput final {
  public:
    explicit ObsOutput(obs_source_t* parent);
    ~ObsOutput();

    // Called by the player on the video tick or after tick quiescence. Discard
    // queued packets on replacement/stop; never wait for the output worker here.
    void publish(std::shared_ptr<obs_source_t> child) noexcept;
    [[nodiscard]] std::shared_ptr<obs_source_t> child() const noexcept;

    void render() const noexcept;
    [[nodiscard]] uint32_t width() const noexcept;
    [[nodiscard]] uint32_t height() const noexcept;
    [[nodiscard]] gs_color_space color_space(size_t count,
                                             const gs_color_space* preferred) const noexcept;

    // Copy borrowed capture data and enqueue; never call parent libobs APIs from
    // a child capture callback (OBS holds child filter/audio/callback locks).
    void forward_audio(obs_source_t* child, const audio_data* audio, bool muted) noexcept;

  private:
    struct Packet {
        std::vector<std::vector<float>> planes;
        uint32_t frames;
        uint64_t timestamp;
    };
    void run(std::stop_token stop) noexcept;

    obs_source_t* const parent_;
    obs_audio_info audio_info_{};
    size_t channels_ = 0;
    std::atomic<std::shared_ptr<obs_source_t>> child_;
    std::mutex mutex_;
    std::condition_variable_any ready_;
    std::deque<Packet> packets_;
    size_t queued_frames_ = 0;
    std::jthread worker_;
};

} // namespace playlist::obs
