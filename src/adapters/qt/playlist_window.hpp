#pragma once
#include "application/playback/runtime_access.hpp"
#include <QString>
#include <QWidget>
#include <functional>
#include <memory>

namespace playlist::qt {
struct WindowOptions {
    // Preview only: expose controls that simulate environmental OBS commands.
    bool simulate_environment = false;
    // Host mode keeps transport in the manager and closes the dialog on detach.
    bool embedded_transport = false;
    bool allow_remote = true;
    QWidget* parent = nullptr;
    // Optional explicit export. Called on GUI thread with a fenced publication.
    std::function<void(const QString&, playback::PublishedState)> export_configuration;
};
// GUI-thread only. Host access is non-owning and can detach before the manager
// closes. The preview overload retains its original caller-lifetime contract.
[[nodiscard]] std::unique_ptr<QWidget>
make_playlist_window(std::shared_ptr<playback::RuntimeAccess> access, WindowOptions options = {});
[[nodiscard]] std::unique_ptr<QWidget> make_playlist_window(playback::ControllerRuntime& runtime,
                                                            WindowOptions options = {});
} // namespace playlist::qt
