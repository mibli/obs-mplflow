// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/qt/playlist_model.hpp"
#include "adapters/qt/playlist_window.hpp"
#include "support/mock_player.hpp"
#include "support/test_paths.hpp"
#ifdef MPLFLOW_HAVE_QT_MODEL_TESTER
#include <QAbstractItemModelTester>
#endif
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QLineEdit>
#include <QPersistentModelIndex>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QTreeView>
#include <algorithm>
#include <iostream>
#include <stdexcept>

using namespace playlist;
using namespace playlist::playback;
using playlist::playback::testing::MockPlayer;

namespace {
void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
void model_contract() {
    // Contract: Tree identity, parent/child relations and numbering follow
    // the controller; metadata and policy changes preserve indexes while topology
    // edits reset them, and discovery errors remain visible.
    PlaybackController controller(
        std::make_shared<const Playlist>(std::vector<Entry>{
            MediaItem{1, LocalFile{test::absolute_path("music/a.mp3")}, {}},
            DirectoryEntry{2,
                           test::absolute_path("music"),
                           {MediaItem{3, LocalFile{test::absolute_path("music/b.mp3")}, {}}}}}),
        std::make_unique<MockPlayer>());
    auto drain = [&] {
        while (controller.step()) {
        }
    };
    qt::PlaylistModel model;
#ifdef MPLFLOW_HAVE_QT_MODEL_TESTER
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::Fatal);
#endif
    check(model.setState(controller.snapshot()), "Initial structure requires reset");
    const auto child = model.indexForId(3);
    check(child.isValid() && model.parent(child) == model.indexForId(2), "Child parent relation");
    check(!model.mediaId(model.indexForId(2)), "Directory is not playable");
    QPersistentModelIndex retained(child);
    Metadata tags;
    tags.title = "Updated title";
    controller.post(EditCommand{UpdateMetadata{3, tags}});
    drain();
    check(!model.setState(controller.snapshot()) && retained.isValid(),
          "Metadata update retains indexes");
    check(model.data(model.index(child.row(), qt::PlaylistModel::Title, child.parent()),
                     Qt::DisplayRole)
                  .toString() == QStringLiteral("Updated title"),
          "Metadata is displayed");
    controller.post(Select{3});
    drain();
    model.setState(controller.snapshot());
    check(controller.snapshot().order == std::vector<ItemId>{1, 3},
          "Sequential selection does not reorder display");
    controller.post(SetPlaybackPolicy{{true, false, std::nullopt}});
    drain();
    model.setState(controller.snapshot());
    const auto order = controller.snapshot().order;
    check(order == std::vector<ItemId>{3, 1}, "Shuffle commits current item only");
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto row = model.indexForId(order[i]);
        check(model.data(row, Qt::DisplayRole).toULongLong() == i + 1,
              "Traversal order, not configured order");
    }
    controller.post(SetPlaybackPolicy{{false, false, std::nullopt}});
    drain();
    check(!model.setState(controller.snapshot()), "Mode change is nonstructural");
    check(model.data(model.indexForId(1), Qt::DisplayRole).toULongLong() == 1 &&
              model.data(model.indexForId(3), Qt::DisplayRole).toULongLong() == 2,
          "Disabling shuffle restores configured numbering");
    controller.post(EditCommand{MoveEntry{2, 0}});
    drain();
    check(model.setState(controller.snapshot()) && !retained.isValid(),
          "Topology change resets indexes");
    check(model.indexForId(3).parent().row() == 0, "ID resolves after reorder");
    auto state = controller.snapshot();
    state.discovery_errors[2] = "scan failed";
    model.setState(state);
    check(model.data(model.indexForId(2), Qt::ToolTipRole).toString().contains("scan failed"),
          "Discovery error exposed");
}
// Contract: Host mode embeds transport in the same widget and closes on detach
// without retaining the source runtime.
void host_window_contract() {
    auto controller = std::make_unique<PlaybackController>(
        std::make_shared<const Playlist>(
            std::vector<Entry>{MediaItem{1, LocalFile{test::absolute_path("music/a.mp3")}, {}}}),
        std::make_unique<MockPlayer>());
    auto runtime = std::make_shared<ControllerRuntime>(std::move(controller));
    const auto access = std::make_shared<RuntimeAccess>(runtime);
    QWidget parent;
    qt::WindowOptions options;
    options.embedded_transport = true;
    options.parent = &parent;
    auto editor = qt::make_playlist_window(access, options);
    check(editor->parentWidget() == &parent && editor->isWindow(), "Host dialog is parented");
    check(editor->findChild<QSlider*>() && editor->findChild<QTreeView*>(),
          "Transport and tree are in the same dialog");
    const auto actions = editor->findChildren<QAction*>();
    check(
        std::any_of(actions.begin(), actions.end(),
                    [](const QAction* action) { return action->text() == QStringLiteral("URL…"); }),
        "Host editor exposes URL insertion");
    editor->show();
    access->detach();
    runtime.reset();
    // Deliver the existing refresh timer without sleeping or running a nested event loop.
    for (auto* timer : editor->findChildren<QTimer*>(QString(), Qt::FindDirectChildrenOnly))
        QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
    check(!editor->isVisible(), "Detached editor closes without retaining runtime");
}
void host_action_controls_contract() {
    // Contract: a host-supplied action editor and Defaults handler are optional
    // callbacks, not commands or OBS dependencies in the shared Qt manager.
    auto runtime = std::make_shared<ControllerRuntime>(std::make_unique<PlaybackController>(
        std::make_shared<const Playlist>(), std::make_unique<MockPlayer>()));
    qt::WindowOptions options;
    options.embedded_transport = true;
    QWidget* callback_parent = nullptr;
    int resets = 0;
    options.edit_completion_action = [&](QWidget* parent) { callback_parent = parent; };
    options.reset_completion_action = [&] { ++resets; };
    auto editor = qt::make_playlist_window(runtime, options);
    QPushButton* completion = nullptr;
    QPushButton* defaults = nullptr;
    for (auto* button : editor->findChildren<QPushButton*>()) {
        if (button->text() == QStringLiteral("Completion action…"))
            completion = button;
        if (button->text() == QStringLiteral("Defaults"))
            defaults = button;
    }
    check(completion && defaults, "Host editor exposes action and reset controls");
    completion->click();
    check(callback_parent == editor.get(), "Host owns the action editor and receives its parent");
    defaults->click();
    check(resets == 1, "Defaults disables the host rule via the supplied callback");

    options.edit_completion_action = {};
    options.reset_completion_action = {};
    auto standalone = qt::make_playlist_window(runtime, options);
    for (auto* button : standalone->findChildren<QPushButton*>())
        check(button->text() != QStringLiteral("Completion action…"),
              "No host-only action without callback");
}
void lifecycle_settings_contract() {
    // Contract: Reactivation is disabled only for non-reactivating visibility
    // choices, its value is retained, and speed warnings never clamp a positive
    // setting. Synchronous GUI events plus runtime fences avoid timer sleeps.
    auto runtime = std::make_shared<ControllerRuntime>(std::make_unique<PlaybackController>(
        std::make_shared<const Playlist>(), std::make_unique<MockPlayer>()));
    qt::WindowOptions options;
    options.embedded_transport = true;
    auto editor = qt::make_playlist_window(runtime, options);
    auto* visibility = editor->findChild<QComboBox*>("visibilityBehavior");
    auto* reactivation = editor->findChild<QComboBox*>("reactivationBehavior");
    auto* speed = editor->findChild<QLineEdit*>("playbackSpeed");
    check(visibility && reactivation && speed, "Lifecycle and speed widgets exist");
    check(!reactivation->isEnabled(), "Default Continue disables reactivation");
    auto set_visibility = [&](VisibilityBehavior behavior) {
        visibility->setCurrentIndex(static_cast<int>(behavior));
    };
    set_visibility(VisibilityBehavior::pause_and_reactivate);
    check(reactivation->isEnabled(), "Pause and reactivate enables the second selector");
    reactivation->setCurrentIndex(static_cast<int>(ReactivationBehavior::resume_item));
    set_visibility(VisibilityBehavior::continue_playback);
    check(!reactivation->isEnabled(), "Continue disables reactivation");
    set_visibility(VisibilityBehavior::stop_when_inactive);
    check(!reactivation->isEnabled(), "Stop-only disables reactivation");
    set_visibility(VisibilityBehavior::stop_and_reactivate);
    check(reactivation->isEnabled() &&
              reactivation->currentIndex() == static_cast<int>(ReactivationBehavior::resume_item),
          "Re-enabling preserves the selected reactivation action");

    for (const auto* value : {"1", "200"}) {
        speed->setText(value);
        check(speed->styleSheet().isEmpty(), "Inclusive OBS boundaries are not warnings");
    }
    for (const auto* value : {"0", "-1", "201", "400"}) {
        speed->setText(value);
        check(!speed->styleSheet().isEmpty(), "Outside OBS range is warned immediately");
    }
    QMetaObject::invokeMethod(speed, "editingFinished", Qt::DirectConnection);
    const auto fence = runtime->post_fence();
    check(fence.has_value(), "Settings fence accepted");
    auto published = runtime->snapshot();
    while (published->state.completed_fence < *fence) {
        published = runtime->wait_for_change(published, std::chrono::seconds(2));
        check(bool(published), "Runtime acknowledges GUI settings");
    }
    check(published->state.lifecycle == LifecyclePolicy{VisibilityBehavior::stop_and_reactivate,
                                                        ReactivationBehavior::resume_item} &&
              published->state.player_options.speed_percent == 400,
          "GUI sends remembered policy and unmodified out-of-range positive speed");
    for (auto* timer : editor->findChildren<QTimer*>(QString(), Qt::FindDirectChildrenOnly))
        QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
    check(!speed->styleSheet().isEmpty(), "Acknowledged unsupported speed stays red");
    speed->setText("100");
    check(speed->styleSheet().isEmpty(), "Supported speed restores theme color");
}
void remote_speed_warning_contract() {
    // Contract: a URL occurrence changes only the presentation advice, not
    // the persisted speed or the shared application's positive-value contract.
    auto runtime = std::make_shared<ControllerRuntime>(std::make_unique<PlaybackController>(
        std::make_shared<const Playlist>(
            std::vector<Entry>{MediaItem{1, RemoteMedia{"https://example.invalid/radio"}, {}}}),
        std::make_unique<MockPlayer>()));
    qt::WindowOptions options;
    options.embedded_transport = true;
    auto editor = qt::make_playlist_window(runtime, options);
    auto* speed = editor->findChild<QLineEdit*>("playbackSpeed");
    check(speed && speed->styleSheet().isEmpty(), "100 percent is valid for URLs");
    speed->setText("150");
    check(!speed->styleSheet().isEmpty(), "URL warns for otherwise valid local speed");
    QMetaObject::invokeMethod(speed, "editingFinished", Qt::DirectConnection);
    const auto fence = runtime->post_fence();
    check(fence.has_value(), "Speed fence accepted");
    auto published = runtime->snapshot();
    while (published->state.completed_fence < *fence) {
        published = runtime->wait_for_change(published, std::chrono::seconds(2));
        check(bool(published), "Runtime acknowledges URL speed edit");
    }
    check(published->state.player_options.speed_percent == 150,
          "Unsupported URL speed remains persistable");
    check(runtime->post(EditCommand{RemoveEntry{1}}), "Remove URL");
    const auto removed = runtime->post_fence();
    check(removed.has_value(), "Remove fence accepted");
    while (published->state.completed_fence < *removed) {
        published = runtime->wait_for_change(published, std::chrono::seconds(2));
        check(bool(published), "Runtime acknowledges URL removal");
    }
    for (auto* timer : editor->findChildren<QTimer*>(QString(), Qt::FindDirectChildrenOnly))
        QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
    check(speed->text() == "150" && speed->styleSheet().isEmpty(),
          "Removing final URL restores local-speed advice without changing speed");
}
} // namespace
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    try {
        model_contract();
        host_window_contract();
        host_action_controls_contract();
        lifecycle_settings_contract();
        remote_speed_warning_contract();
        std::cout << "Qt model contract passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
