#include "adapters/qt/playlist_model.hpp"
#include "adapters/qt/playlist_window.hpp"
#include "support/mock_player.hpp"
#include <QAbstractItemModelTester>
#include <QApplication>
#include <QPersistentModelIndex>
#include <QSlider>
#include <QTimer>
#include <QTreeView>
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
            MediaItem{1, LocalFile{"/music/a.mp3"}, {}},
            DirectoryEntry{2, "/music", {MediaItem{3, LocalFile{"/music/b.mp3"}, {}}}}}),
        std::make_unique<MockPlayer>());
    auto drain = [&] {
        while (controller.step()) {
        }
    };
    qt::PlaylistModel model;
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::Fatal);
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
    auto controller =
        std::make_unique<PlaybackController>(std::make_shared<const Playlist>(std::vector<Entry>{
                                                 MediaItem{1, LocalFile{"/music/a.mp3"}, {}}}),
                                             std::make_unique<MockPlayer>());
    auto runtime = std::make_shared<ControllerRuntime>(std::move(controller));
    const auto access = std::make_shared<RuntimeAccess>(runtime);
    QWidget parent;
    qt::WindowOptions options;
    options.embedded_transport = true;
    options.allow_remote = false;
    options.parent = &parent;
    auto editor = qt::make_playlist_window(access, options);
    check(editor->parentWidget() == &parent && editor->isWindow(), "Host dialog is parented");
    check(editor->findChild<QSlider*>() && editor->findChild<QTreeView*>(),
          "Transport and tree are in the same dialog");
    editor->show();
    access->detach();
    runtime.reset();
    // Deliver the existing refresh timer without sleeping or running a nested event loop.
    for (auto* timer : editor->findChildren<QTimer*>(QString(), Qt::FindDirectChildrenOnly))
        QMetaObject::invokeMethod(timer, "timeout", Qt::DirectConnection);
    check(!editor->isVisible(), "Detached editor closes without retaining runtime");
}
} // namespace
int main(int argc, char** argv) {
    QApplication app(argc, argv);
    try {
        model_contract();
        host_window_contract();
        std::cout << "Qt model contract passed\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
