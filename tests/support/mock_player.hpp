// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "application/playback/player.hpp"

namespace playlist::playback::testing {

// Manually driven single-decoder test double. All calls are made on one thread.
// Commands emit synchronously; the sink must not reenter this object.
class MockPlayer final : public Player {
  public:
    void set_event_sink(EventSink sink) override;
    void load(LoadRequest request) override;
    void pause() override;
    void resume() override;
    void stop() override;
    void seek(Milliseconds position) override;
    [[nodiscard]] PlayerStatus status() const override;

    // Test driver: no clock, decoder, background work or automatic EOF.
    void ready(std::optional<Milliseconds> duration, bool seekable);
    void advance(Milliseconds elapsed);
    void finish();
    void fail(std::string message);
    void discover_metadata(Metadata metadata);

    // Deliver an already queued backend event without changing current status.
    void deliver_delayed(PlayerEvent event);

    [[nodiscard]] const std::optional<LoadRequest>& request() const noexcept;

  private:
    void notify(PlayerEventData data);
    void change_state(PlayerState state);

    EventSink sink_;
    std::optional<LoadRequest> request_;
    PlayerStatus status_;
    bool pause_on_ready_ = false;
};

} // namespace playlist::playback::testing
