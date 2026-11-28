#include "adapters/qt/playlist_model.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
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
    const auto utf8 = text.toUtf8();
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

class Preview final : public QWidget {
  public:
    Preview() {
        setWindowTitle("Playlist manager");
        setAttribute(Qt::WA_QuitOnClose, false);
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
        auto* add = new QToolButton(this);
        setup_icon(add, "list-add", QStyle::SP_FileDialogNewFolder, "Add…");
        add->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(add);
        connect(menu->addAction("Files…"), &QAction::triggered, this, [this] { add_files(); });
        connect(menu->addAction("Directory…"), &QAction::triggered, this,
                [this] { add_directory(); });
        connect(menu->addAction("URL…"), &QAction::triggered, this, [this] { add_url(); });
        add->setMenu(menu);
        buttons->addWidget(add);
        remove_ = icon_action(buttons, "Remove", "list-remove", QStyle::SP_TrashIcon,
                              [this] { remove_entry(); });
        configure_ = icon_action(buttons, "Configure…", "document-properties",
                                 QStyle::SP_FileDialogDetailedView, [this] { configure_entry(); });
        up_ = icon_action(buttons, "Up", "go-up", QStyle::SP_ArrowUp, [this] { move_entry(-1); });
        down_ = icon_action(buttons, "Down", "go-down", QStyle::SP_ArrowDown,
                            [this] { move_entry(1); });
        refresh_ = icon_action(buttons, "Refresh", "view-refresh", QStyle::SP_BrowserReload,
                               [this] { refresh_directory(); });
        buttons->addStretch();
        playlist_layout->addLayout(buttons);
        layout->addLayout(playlist_layout, 1);

        auto* settings = new QGroupBox("Playback settings (preview only)", this);
        auto* form = new QFormLayout(settings);
        auto* modes = new QHBoxLayout;
        loop_ = new QCheckBox("Loop", settings);
        modes->addWidget(loop_);
        shuffle_ = new QCheckBox("Shuffle", settings);
        modes->addWidget(shuffle_);
        modes->addStretch();
        form->addRow(modes);
        visibility_ = new QComboBox(settings);
        visibility_->addItems({"Continue playback", "Pause when inactive",
                               "Stop when inactive; restart when active"});
        form->addRow("Visibility behavior", visibility_);
        restart_ = new QComboBox(settings);
        restart_->addItems({"Play first file in playlist", "Restart current file"});
        form->addRow("Restart behavior", restart_);
        hardware_ = new QCheckBox("Use hardware decoding when available", settings);
        form->addRow(hardware_);
        close_inactive_ = new QCheckBox("Close file when inactive", settings);
        form->addRow(close_inactive_);
        refresh_playback_ = new QCheckBox("Refresh directories during playback", settings);
        form->addRow(refresh_playback_);
        speed_ = new QSpinBox(settings);
        speed_->setRange(1, 200);
        speed_->setValue(100);
        speed_->setSuffix(" %");
        form->addRow("Playback speed", speed_);
        layout->addWidget(settings);
        auto* footer = new QHBoxLayout;
        action(footer, "Defaults", [this] { reset_settings(); });
        footer->addStretch();
        action(footer, "OK", [this] { hide(); });
        layout->addLayout(footer);
        create_transport();

        connect(tree_, &QTreeView::doubleClicked, this, [this](const QModelIndex& index) {
            if (const auto id = model_->mediaId(index))
                play(*id);
        });
        connect(tree_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
                [this] { update_actions(); });
        auto track = [](ItemId id, const char* path, const char* title,
                        std::chrono::milliseconds duration) {
            return MediaItem{id, LocalFile{path},
                             Metadata{title, "Example artist", "CC BY 3.0", "", duration}};
        };
        publish(
            {track(1, "/music/intro.mp3", "Intro", 272s),
             DirectoryEntry{2,
                            "/music/ambient",
                            {track(3, "/music/ambient/one.mp3", "Distant Echoes", 238s),
                             track(4, "/music/ambient/two.mp3", "Ancient Mechanisms", 254s)}},
             MediaItem{5, LocalFile{"/music/outro.mp3"}, {}},
             MediaItem{6, RemoteMedia{"https://example.org/radio"}, Metadata{"Remote stream"}}});
        tree_->expandAll();
        resize(900, 650);
        transport_->show();
    }

  private:
    static void setup_icon(QToolButton* button, const char* theme, QStyle::StandardPixmap fallback,
                           const char* label) {
        const auto icon =
            QIcon::fromTheme(QString::fromLatin1(theme), button->style()->standardIcon(fallback));
        button->setIcon(icon);
        button->setText(icon.isNull() ? QString::fromUtf8(label) : QString{});
        button->setToolTip(label);
        button->setAccessibleName(label);
        button->setToolButtonStyle(icon.isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
    }

    template <typename Layout, typename Callback>
    QToolButton* icon_action(Layout* layout, const char* label, const char* theme,
                             QStyle::StandardPixmap fallback, Callback callback) {
        auto* button = new QToolButton;
        setup_icon(button, theme, fallback, label);
        layout->addWidget(button);
        connect(button, &QToolButton::clicked, this, std::move(callback));
        return button;
    }

    void reset_settings() {
        loop_->setChecked(false);
        shuffle_->setChecked(false);
        visibility_->setCurrentIndex(0);
        restart_->setCurrentIndex(0);
        hardware_->setChecked(false);
        close_inactive_->setChecked(false);
        refresh_playback_->setChecked(false);
        speed_->setValue(100);
    }

    void create_transport() {
        transport_ = std::make_unique<QWidget>();
        transport_->setAttribute(Qt::WA_QuitOnClose, true);
        transport_->setWindowTitle("Media Playlist Source — transport (mock)");
        auto* layout = new QHBoxLayout(transport_.get());
        layout->addWidget(new QLabel("Media Playlist Source", transport_.get()));
        icon_action(layout, "Playlist manager", "view-list-details", QStyle::SP_FileDialogListView,
                    [this] {
                        show();
                        raise();
                        activateWindow();
                    });
        play_pause_ = icon_action(layout, "Play", "media-playback-start", QStyle::SP_MediaPlay,
                                  [this] { toggle_playback(); });
        icon_action(layout, "Previous", "media-skip-backward", QStyle::SP_MediaSkipBackward,
                    [this] { navigate(-1); });
        icon_action(layout, "Stop", "media-playback-stop", QStyle::SP_MediaStop,
                    [this] { stop(); });
        icon_action(layout, "Next", "media-skip-forward", QStyle::SP_MediaSkipForward,
                    [this] { navigate(1); });
        seek_ = new QSlider(Qt::Horizontal, transport_.get());
        seek_->setMinimumWidth(100);
        layout->addWidget(seek_, 1);
        time_ = new QLabel(transport_.get());
        layout->addWidget(time_);
        connect(seek_, &QSlider::valueChanged, this, [this](int value) {
            position_ = value;
            update_transport();
        });
        auto* timer = new QTimer(transport_.get());
        connect(timer, &QTimer::timeout, this, [this] {
            if (!playing_ || paused_ || seek_->isSliderDown())
                return;
            const int duration = duration_seconds();
            if (duration <= 0) {
                ++position_;
            } else if (++position_ >= duration) {
                const auto before = playing_;
                navigate(1);
                if (before == playing_)
                    stop();
            }
            update_transport();
        });
        timer->start(1000);
        update_transport();
        transport_->resize(700, transport_->sizeHint().height());
    }

    int duration_seconds() const {
        if (!playing_)
            return 0;
        const auto index = snapshot_->index_of(*playing_);
        if (!index)
            return 0;
        const auto& duration = snapshot_->at(*index)->metadata.duration;
        if (!duration)
            return 0;
        return static_cast<int>(
            std::chrono::duration_cast<std::chrono::seconds>(*duration).count());
    }

    static QString clock_text(int seconds) {
        return QString("%1:%2:%3")
            .arg(seconds / 3600, 2, 10, QChar('0'))
            .arg(seconds / 60 % 60, 2, 10, QChar('0'))
            .arg(seconds % 60, 2, 10, QChar('0'));
    }

    void update_transport() {
        const bool active = playing_.has_value() && !paused_;
        setup_icon(play_pause_, active ? "media-playback-pause" : "media-playback-start",
                   active ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay,
                   active ? "Pause" : "Play");
        const int duration = duration_seconds();
        const QSignalBlocker blocker(seek_);
        seek_->setEnabled(duration > 0);
        seek_->setRange(0, duration);
        if (!seek_->isSliderDown()) {
            seek_->setValue(position_);
        }
        const auto remaining = duration > 0
                                   ? QStringLiteral(" / -") + clock_text(duration - position_)
                                   : QStringLiteral(" / —");
        time_->setText(clock_text(position_) + remaining);
    }

    void toggle_playback() {
        if (!playing_) {
            if (const auto* first = snapshot_->at(0))
                play(first->id);
            return;
        }
        paused_ = !paused_;
        const auto index = snapshot_->index_of(*playing_);
        status_->setText(paused_ ? "Mock paused"
                                 : "Mock playing: " + QString::fromStdString(
                                                          snapshot_->at(*index)->display_name()));
        update_transport();
    }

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
        if (publishing_)
            return;
        const bool top = top_selected();
        const int row = selection().row();
        remove_->setEnabled(top);
        configure_->setEnabled(top);
        up_->setEnabled(top && row > 0);
        down_->setEnabled(top && row + 1 < model_->rowCount());
        refresh_->setEnabled(top &&
                             std::holds_alternative<DirectoryEntry>(snapshot_->entries()[row]));
    }

    // Preview-only command boundary. The future controller will publish snapshots.
    void publish(std::vector<Entry> entries, int select_row = -1) {
        publishing_ = true;
        snapshot_ = std::make_shared<const Playlist>(std::move(entries));
        if (playing_ && !snapshot_->index_of(*playing_))
            stop();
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
        if (files.isEmpty())
            return;
        for (const auto& file : files)
            entries.emplace_back(MediaItem{next_id_++, LocalFile{local_path(file)}, {}});
        publish(std::move(entries));
    }

    void add_directory() {
        const auto path = QFileDialog::getExistingDirectory(this, "Add directory");
        if (path.isEmpty())
            return;
        auto entries = snapshot_->entries();
        entries.emplace_back(DirectoryEntry{next_id_++, local_path(path), {}});
        publish(std::move(entries), static_cast<int>(snapshot_->entries().size()));
        status_->setText("Directory added — resolver not implemented yet");
    }

    void add_url() {
        bool ok = false;
        const auto url =
            QInputDialog::getText(this, "Add URL", "Media URL", QLineEdit::Normal, {}, &ok)
                .trimmed();
        if (!ok || url.isEmpty())
            return;
        auto entries = snapshot_->entries();
        entries.emplace_back(MediaItem{next_id_++, RemoteMedia{url.toUtf8().toStdString()}, {}});
        publish(std::move(entries));
    }

    void remove_entry() {
        if (!top_selected())
            return;
        auto entries = snapshot_->entries();
        const int row = selection().row();
        entries.erase(entries.begin() + row);
        publish(std::move(entries), row);
    }

    void move_entry(int delta) {
        if (!top_selected())
            return;
        auto entries = snapshot_->entries();
        const int row = selection().row();
        const int target = row + delta;
        if (target < 0 || target >= static_cast<int>(entries.size()))
            return;
        std::swap(entries[row], entries[target]);
        publish(std::move(entries), target);
    }

    void configure_entry() {
        if (!top_selected())
            return;
        auto entries = snapshot_->entries();
        const int row = selection().row();
        auto& entry = entries[row];
        if (auto* directory = std::get_if<DirectoryEntry>(&entry)) {
            const auto path = QFileDialog::getExistingDirectory(this, "Change directory",
                                                                path_text(directory->path));
            if (path.isEmpty() || local_path(path) == directory->path)
                return;
            directory->path = local_path(path);
            directory->children.clear();
        } else {
            auto& media = std::get<MediaItem>(entry);
            if (auto* local = std::get_if<LocalFile>(&media.location)) {
                const auto path =
                    QFileDialog::getOpenFileName(this, "Change media file", path_text(local->path));
                if (path.isEmpty() || local_path(path) == local->path)
                    return;
                local->path = local_path(path);
            } else {
                auto& remote = std::get<RemoteMedia>(media.location);
                bool ok = false;
                const auto url =
                    QInputDialog::getText(this, "Change URL", "Media URL", QLineEdit::Normal,
                                          QString::fromStdString(remote.url), &ok)
                        .trimmed();
                if (!ok || url.isEmpty() || url.toStdString() == remote.url)
                    return;
                remote.url = url.toUtf8().toStdString();
            }
            if (playing_ == media.id)
                stop();
            media.metadata = {};
        }
        publish(std::move(entries), row);
    }

    void refresh_directory() {
        if (!top_selected())
            return;
        status_->setText("Refresh requested — directory resolver not implemented yet");
    }

    void play(ItemId id) {
        const auto position = snapshot_->index_of(id);
        if (!position)
            return;
        playing_ = id;
        paused_ = false;
        position_ = 0;
        model_->setPlaying(id);
        status_->setText("Mock playing: " +
                         QString::fromStdString(snapshot_->at(*position)->display_name()));
        update_transport();
    }

    void stop() {
        playing_.reset();
        paused_ = false;
        position_ = 0;
        model_->setPlaying(std::nullopt);
        status_->setText("Stopped");
        update_transport();
    }

    void navigate(int delta) {
        if (!playing_) {
            if (delta > 0 && snapshot_->at(0))
                play(snapshot_->at(0)->id);
            return;
        }
        const auto position = snapshot_->index_of(*playing_);
        if (!position || (delta < 0 && *position == 0))
            return;
        const auto target = delta < 0 ? *position - 1 : *position + 1;
        if (const auto* item = snapshot_->at(target))
            play(item->id);
    }

    std::unique_ptr<QWidget> transport_;
    QToolButton* play_pause_ = nullptr;
    QSlider* seek_ = nullptr;
    QLabel* time_ = nullptr;
    bool paused_ = false;
    int position_ = 0;
    QCheckBox* loop_ = nullptr;
    QCheckBox* shuffle_ = nullptr;
    QComboBox* visibility_ = nullptr;
    QComboBox* restart_ = nullptr;
    QCheckBox* hardware_ = nullptr;
    QCheckBox* close_inactive_ = nullptr;
    QCheckBox* refresh_playback_ = nullptr;
    QSpinBox* speed_ = nullptr;
    Snapshot snapshot_ = std::make_shared<const Playlist>();
    ItemId next_id_ = 7;
    bool publishing_ = false;
    std::optional<ItemId> playing_;
    QTreeView* tree_ = nullptr;
    qt::PlaylistModel* model_ = nullptr;
    QLabel* status_ = nullptr;
    QToolButton* remove_ = nullptr;
    QToolButton* configure_ = nullptr;
    QToolButton* up_ = nullptr;
    QToolButton* down_ = nullptr;
    QToolButton* refresh_ = nullptr;
};

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    Preview window;
    window.show();
    return app.exec();
}
