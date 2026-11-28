#pragma once
#include "application/playback/controller_runtime.hpp"
#include <QString>
#include <QWidget>
#include <functional>
#include <memory>

namespace playlist::qt {
struct WindowOptions {
    // Preview only: expose controls that simulate environmental OBS commands.
    bool simulate_environment = false;
    // Optional explicit export. Called on GUI thread with a fenced publication.
    std::function<void(const QString&, playback::PublishedState)> export_configuration;
};
// GUI-thread only. The caller owns the source runtime and must destroy the
// returned manager (and its owned transport) before destroying the runtime.
[[nodiscard]] std::unique_ptr<QWidget> make_playlist_window(playback::ControllerRuntime& runtime,
                                                            WindowOptions options = {});
} // namespace playlist::qt
