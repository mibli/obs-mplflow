// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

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
    // Optional host-only action editor; called on GUI thread, not a playback command.
    std::function<void(QWidget*)> edit_completion_action;
    std::function<void()> reset_completion_action;
};
// GUI-thread only. Host access is non-owning and can detach before the manager
// closes. The preview also keeps its own strong runtime owner.
[[nodiscard]] std::unique_ptr<QWidget>
make_playlist_window(std::shared_ptr<playback::RuntimeAccess> access, WindowOptions options = {});
[[nodiscard]] std::unique_ptr<QWidget>
make_playlist_window(const std::shared_ptr<playback::ControllerRuntime>& runtime,
                     WindowOptions options = {});
} // namespace playlist::qt
