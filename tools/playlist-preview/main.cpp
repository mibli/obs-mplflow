#include "adapters/qt/playlist_model.hpp"

#include <QApplication>
#include <QAction>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QTreeView>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <algorithm>
#include <utility>

using namespace playlist;
using namespace std::chrono_literals;

namespace {

QString path_text(const std::filesystem::path& path) {
    const auto value = path.u8string();
    return QString::fromUtf8(reinterpret_cast<const char*>(value.data()),
                             static_cast<qsizetype>(value.size()));
}

std::filesystem::path local_path(const QString& text) {
    return std::filesystem::u8path(text.toUtf8().toStdString());
}

class Preview final : public QWidget {
public:
    Preview() {
        setWindowTitle("Playlist — standalone preview");
        auto* layout = new QVBoxLayout(this);
        status_ = new QLabel("Mock playback — double-click a media row", this);
        layout->addWidget(status_);

        auto* playlist_layout = new QHBoxLayout;
        tree_ = new QTreeView(this);
        model_ = new qt::PlaylistModel(tree_);
        tree_->setModel(model_);
        tree_->setTreePosition(qt::PlaylistModel::Title);
        tree_->setAlternatingRowColors(true);
        tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
        tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        tree_->header()->setSectionResizeMode(QHeaderView::Interactive);
        tree_->header()->resizeSection(qt::PlaylistModel::Order, 48);
        tree_->header()->resizeSection(qt::PlaylistModel::Title, 240);
        tree_->header()->resizeSection(qt::PlaylistModel::Artist, 120);
        tree_->header()->resizeSection(qt::PlaylistModel::License, 100);
        tree_->header()->setStretchLastSection(true);
        playlist_layout->addWidget(tree_, 1);

        auto* buttons = new QVBoxLayout;
        auto* add = new QPushButton("Add…", this);
        auto* menu = new QMenu(add);
        connect(menu->addAction("Files…"), &QAction::triggered, this, [this] { add_files(); });
        connect(menu->addAction("Directory…"), &QAction::triggered, this, [this] { add_directory(); });
        connect(menu->addAction("URL…"), &QAction::triggered, this, [this] { add_url(); });
        add->setMenu(menu);
        buttons->addWidget(add);
        remove_ = action(buttons, "Remove", [this] { remove_entry(); });
        configure_ = action(buttons, "Configure…", [this] { configure_entry(); });
        up_ = action(buttons, "Up", [this] { move_entry(-1); });
        down_ = action(buttons, "Down", [this] { move_entry(1); });
        refresh_ = action(buttons, "Refresh", [this] { refresh_directory(); });
        buttons->addStretch();
        playlist_layout->addLayout(buttons);
        layout->addLayout(playlist_layout, 1);

        auto* transport = new QHBoxLayout;
        action(transport, "Previous", [this] { navigate(-1); });
        action(transport, "Play", [this] { play_selected(); });
        action(transport, "Pause", [this] { if (playing_) status_->setText("Mock paused"); });
        action(transport, "Stop", [this] { stop(); });
        action(transport, "Next", [this] { navigate(1); });
        transport->addStretch();
        layout->addLayout(transport);

        auto* settings = new QGroupBox("Playback settings (preview only)", this);
        auto* form = new QFormLayout(settings);
        auto* modes = new QHBoxLayout;
        modes->addWidget(new QCheckBox("Loop", settings));
        modes->addWidget(new QCheckBox("Shuffle", settings));
        modes->addStretch();
        form->addRow(modes);
        auto* visibility = new QComboBox(settings);
        visibility->addItems({"Continue playback", "Pause when inactive", "Stop when inactive; restart when active"});
        form->addRow("Visibility behavior", visibility);
        auto* restart = new QComboBox(settings);
        restart->addItems({"Play first file in playlist", "Restart current file"});
        form->addRow("Restart behavior", restart);
        form->addRow(new QCheckBox("Use hardware decoding when available", settings));
        form->addRow(new QCheckBox("Close file when inactive", settings));
        form->addRow(new QCheckBox("Refresh directories during playback", settings));
        auto* speed = new QSpinBox(settings);
        speed->setRange(1, 200);
        speed->setValue(100);
        speed->setSuffix(" %");
        form->addRow("Playback speed", speed);
        layout->addWidget(settings);

        connect(tree_, &QTreeView::doubleClicked, this, [this](const QModelIndex& index) {
            if (const auto id = model_->mediaId(index)) play(*id);
        });
        connect(tree_->selectionModel(), &QItemSelectionModel::selectionChanged,
                this, [this] { update_actions(); });
        auto track = [](ItemId id, const char* path, const char* title,
                        std::chrono::milliseconds duration) {
            return MediaItem{id, LocalFile{path}, Metadata{title, "Example artist", "CC BY 3.0", "", duration}};
        };
        publish({track(1, "/music/intro.mp3", "Intro", 272s),
                 DirectoryEntry{2, "/music/ambient", {track(3, "/music/ambient/one.mp3", "Distant Echoes", 238s),
                                                       track(4, "/music/ambient/two.mp3", "Ancient Mechanisms", 254s)}},
                 MediaItem{5, LocalFile{"/music/outro.mp3"}, {}},
                 MediaItem{6, RemoteMedia{"https://example.org/radio"}, Metadata{"Remote stream"}}});
        tree_->expandAll();
        resize(900, 650);
    }

private:
    template <typename Layout, typename Callback>
    QPushButton* action(Layout* layout, const char* label, Callback callback) {
        auto* button = new QPushButton(label, this);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, std::move(callback));
        return button;
    }

    QModelIndex selection() const {
        const auto rows = tree_->selectionModel()->selectedRows();
        return rows.isEmpty() ? QModelIndex{} : rows.front();
    }

    bool top_selected() const {
        const auto index = selection();
        return index.isValid() && !index.parent().isValid();
    }

    void update_actions() {
        if (publishing_) return;
        const bool top = top_selected();
        const int row = selection().row();
        remove_->setEnabled(top);
        configure_->setEnabled(top);
        up_->setEnabled(top && row > 0);
        down_->setEnabled(top && row + 1 < model_->rowCount());
        refresh_->setEnabled(top && std::holds_alternative<DirectoryEntry>(snapshot_->entries()[row]));
    }

    // Preview-only command boundary. The future controller will publish snapshots.
    void publish(std::vector<Entry> entries, int select_row = -1) {
        publishing_ = true;
        snapshot_ = std::make_shared<const Playlist>(std::move(entries));
        if (playing_ && !snapshot_->index_of(*playing_)) stop();
        model_->setSnapshot(snapshot_);
        tree_->expandAll();
        if (select_row >= 0 && select_row < model_->rowCount()) {
            tree_->setCurrentIndex(model_->index(select_row, 0));
        }
        publishing_ = false;
        update_actions();
    }

    void add_files() {
        auto entries = snapshot_->entries();
        const auto files = QFileDialog::getOpenFileNames(this, "Add media files");
        if (files.isEmpty()) return;
        for (const auto& file : files) entries.emplace_back(MediaItem{next_id_++, LocalFile{local_path(file)}, {}});
        publish(std::move(entries));
    }

    void add_directory() {
        const auto path = QFileDialog::getExistingDirectory(this, "Add directory");
        if (path.isEmpty()) return;
        auto entries = snapshot_->entries();
        entries.emplace_back(DirectoryEntry{next_id_++, local_path(path), {}});
        publish(std::move(entries), static_cast<int>(snapshot_->entries().size()));
        status_->setText("Directory added — resolver not implemented yet");
    }

    void add_url() {
        bool ok = false;
        const auto url = QInputDialog::getText(this, "Add URL", "Media URL", QLineEdit::Normal, {}, &ok).trimmed();
        if (!ok || url.isEmpty()) return;
        auto entries = snapshot_->entries();
        entries.emplace_back(MediaItem{next_id_++, RemoteMedia{url.toUtf8().toStdString()}, {}});
        publish(std::move(entries));
    }

    void remove_entry() {
        if (!top_selected()) return;
        auto entries = snapshot_->entries();
        const int row = selection().row();
        entries.erase(entries.begin() + row);
        publish(std::move(entries), row);
    }

    void move_entry(int delta) {
        if (!top_selected()) return;
        auto entries = snapshot_->entries();
        const int row = selection().row();
        const int target = row + delta;
        if (target < 0 || target >= static_cast<int>(entries.size())) return;
        std::swap(entries[row], entries[target]);
        publish(std::move(entries), target);
    }

    void configure_entry() {
        if (!top_selected()) return;
        auto entries = snapshot_->entries();
        const int row = selection().row();
        auto& entry = entries[row];
        if (auto* directory = std::get_if<DirectoryEntry>(&entry)) {
            const auto path = QFileDialog::getExistingDirectory(this, "Change directory", path_text(directory->path));
            if (path.isEmpty() || local_path(path) == directory->path) return;
            directory->path = local_path(path);
            directory->children.clear();
        } else {
            auto& media = std::get<MediaItem>(entry);
            if (auto* local = std::get_if<LocalFile>(&media.location)) {
                const auto path = QFileDialog::getOpenFileName(this, "Change media file", path_text(local->path));
                if (path.isEmpty() || local_path(path) == local->path) return;
                local->path = local_path(path);
            } else {
                auto& remote = std::get<RemoteMedia>(media.location);
                bool ok = false;
                const auto url = QInputDialog::getText(this, "Change URL", "Media URL", QLineEdit::Normal,
                                                       QString::fromStdString(remote.url), &ok).trimmed();
                if (!ok || url.isEmpty() || url.toStdString() == remote.url) return;
                remote.url = url.toUtf8().toStdString();
            }
            if (playing_ == media.id) stop();
            media.metadata = {};
        }
        publish(std::move(entries), row);
    }

    void refresh_directory() {
        if (!top_selected()) return;
        status_->setText("Refresh requested — directory resolver not implemented yet");
    }

    void play(ItemId id) {
        const auto position = snapshot_->index_of(id);
        if (!position) return;
        playing_ = id;
        model_->setPlaying(id);
        status_->setText("Mock playing: " + QString::fromStdString(snapshot_->at(*position)->display_name()));
    }

    void play_selected() {
        if (const auto id = model_->mediaId(selection())) play(*id);
        else if (playing_) play(*playing_);
        else if (const auto* first = snapshot_->at(0)) play(first->id);
    }

    void stop() {
        playing_.reset();
        model_->setPlaying(std::nullopt);
        status_->setText("Stopped");
    }

    void navigate(int delta) {
        if (!playing_) {
            if (delta > 0 && snapshot_->at(0)) play(snapshot_->at(0)->id);
            return;
        }
        const auto position = snapshot_->index_of(*playing_);
        if (!position || (delta < 0 && *position == 0)) return;
        const auto target = delta < 0 ? *position - 1 : *position + 1;
        if (const auto* item = snapshot_->at(target)) play(item->id);
    }

    Snapshot snapshot_ = std::make_shared<const Playlist>();
    ItemId next_id_ = 7;
    bool publishing_ = false;
    std::optional<ItemId> playing_;
    QTreeView* tree_ = nullptr;
    qt::PlaylistModel* model_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* configure_ = nullptr;
    QPushButton* up_ = nullptr;
    QPushButton* down_ = nullptr;
    QPushButton* refresh_ = nullptr;
};

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    Preview window;
    window.show();
    return app.exec();
}
