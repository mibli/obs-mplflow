// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/qt/playlist_window.hpp"
#include "adapters/qt/playlist_model.hpp"
#include "application/playback/controller_runtime.hpp"
#include <QMessageBox>
#include <limits>
#include <set>
#include <stdexcept>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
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
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

using namespace playlist;
using namespace playlist::playback;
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

class PlaylistWindow final : public QWidget {
  public:
    explicit PlaylistWindow(std::shared_ptr<RuntimeAccess> runtime, qt::WindowOptions options)
        : QWidget(options.parent), runtime_(std::move(runtime)), options_(std::move(options)) {
        setWindowFlag(Qt::Dialog);
        setWindowTitle("MPLFlow Playlist Manager");
        setAttribute(Qt::WA_QuitOnClose, false);
        auto* layout = new QVBoxLayout(this);
        status_ = new QLabel(this);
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

        auto* settings = new QGroupBox("Playback settings", this);
        auto* form = new QFormLayout(settings);
        auto* modes = new QHBoxLayout;
        loop_ = new QCheckBox("Loop", settings);
        modes->addWidget(loop_);
        shuffle_ = new QCheckBox("Shuffle", settings);
        modes->addWidget(shuffle_);
        modes->addStretch();
        form->addRow(modes);
        limit_ = new QLineEdit(settings);
        limit_->setPlaceholderText("Unlimited (0)");
        limit_->setToolTip(
            "Counts accepted track completions; manual skips and explicit failures do not count.");
        form->addRow("Completed track limit", limit_);
        visibility_ = new QComboBox(settings);
        visibility_->setObjectName("visibilityBehavior");
        visibility_->addItems({"Stop when inactive; reactivate when active",
                               "Pause when inactive; reactivate when active", "Continue playback",
                               "Stop when inactive"});
        form->addRow("Visibility behavior", visibility_);
        reactivation_ = new QComboBox(settings);
        reactivation_->setObjectName("reactivationBehavior");
        reactivation_->addItems({"Play first file in playlist", "Restart current file",
                                 "Play next file", "Resume current file"});
        reactivation_->setToolTip("Resume keeps the paused attempt; a stopped file restarts. "
                                  "Next follows the configured traversal and loop setting.");
        form->addRow("Reactivation behavior", reactivation_);
        reactivation_label_ = form->labelForField(reactivation_);
        require_streaming_ =
            new QCheckBox("Require established stream for automatic playback", settings);
        form->addRow(require_streaming_);
        hardware_ = new QCheckBox("Use hardware decoding when available", settings);
        form->addRow(hardware_);
        close_inactive_ = new QCheckBox("Close file when inactive", settings);
        form->addRow(close_inactive_);
        refresh_playback_ = new QCheckBox("Refresh directories during playback", settings);
        form->addRow(refresh_playback_);
        speed_ = new QLineEdit("100", settings);
        speed_->setObjectName("playbackSpeed");
        form->addRow("Playback speed % (next load)", speed_);
        hardware_->setToolTip("Applies to the next load");
        close_inactive_->setToolTip("Applies to the next load");
        layout->addWidget(settings);
        auto* footer = new QHBoxLayout;
        action(footer, "Defaults", [this] { reset_settings(); });
        if (options_.export_configuration)
            action(footer, "Export configuration…", [this] { export_configuration(); });
        if (options_.edit_completion_action)
            action(footer, "Completion action…", [this] {
                ModalScope modal(*this);
                options_.edit_completion_action(this);
            });
        footer->addStretch();
        action(footer, "OK", [this] {
            if (options_.embedded_transport)
                close();
            else
                hide();
        });
        layout->addLayout(footer);
        create_transport();
        if (options_.embedded_transport)
            layout->insertWidget(1, transport_.get());

        connect(tree_, &QTreeView::doubleClicked, this, [this](const QModelIndex& index) {
            if (const auto id = model_->mediaId(index))
                play(*id);
        });
        connect(tree_->selectionModel(), &QItemSelectionModel::selectionChanged, this,
                [this] { update_actions(); });
        sync_settings(runtime_->snapshot()->state);
        connect(loop_, &QCheckBox::toggled, this, [this] { playback_settings(); });
        connect(shuffle_, &QCheckBox::toggled, this, [this] { playback_settings(); });
        connect(limit_, &QLineEdit::editingFinished, this, [this] { playback_settings(); });
        connect(visibility_, &QComboBox::currentIndexChanged, this,
                [this] { lifecycle_settings(); });
        connect(reactivation_, &QComboBox::currentIndexChanged, this,
                [this] { lifecycle_settings(); });
        connect(require_streaming_, &QCheckBox::toggled, this, [this] { lifecycle_settings(); });
        connect(hardware_, &QCheckBox::toggled, this, [this] { player_settings(); });
        connect(close_inactive_, &QCheckBox::toggled, this, [this] { player_settings(); });
        connect(speed_, &QLineEdit::textChanged, this, [this] { update_speed_warning(); });
        connect(speed_, &QLineEdit::editingFinished, this, [this] { player_settings(); });
        connect(refresh_playback_, &QCheckBox::toggled, this,
                [this](bool value) { post_setting(SetRefreshPolicy{{value}}); });
        auto* timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this] { refresh_state(); });
        timer->start(100);
        refresh_state();
        resize(900, 650);
        if (!options_.embedded_transport)
            transport_->show();
    }

  protected:
    void closeEvent(QCloseEvent* event) override {
        if (options_.embedded_transport && modal_depth_ != 0) {
            // File/message dialogs run nested loops. Do not delete the manager
            // underneath a slot that is still using it.
            close_pending_ = true;
            event->ignore();
            hide();
            for (auto* dialog : findChildren<QDialog*>())
                dialog->reject();
            return;
        }
        QWidget::closeEvent(event);
    }

  private:
    struct ModalScope {
        explicit ModalScope(PlaylistWindow& window) : window(window) {
            ++window.modal_depth_;
        }
        ~ModalScope() {
            if (--window.modal_depth_ == 0 && window.close_pending_)
                QTimer::singleShot(0, &window, [w = &window] { w->close(); });
        }
        PlaylistWindow& window;
    };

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
        const QSignalBlocker a(loop_), b(shuffle_), c(limit_), d(visibility_), e(reactivation_),
            f(require_streaming_), g(hardware_), h(close_inactive_), i(speed_),
            j(refresh_playback_);
        limit_->clear();
        require_streaming_->setChecked(false);
        loop_->setChecked(false);
        shuffle_->setChecked(false);
        visibility_->setCurrentIndex(static_cast<int>(LifecyclePolicy{}.visibility));
        reactivation_->setCurrentIndex(static_cast<int>(LifecyclePolicy{}.reactivation));
        hardware_->setChecked(false);
        close_inactive_->setChecked(false);
        refresh_playback_->setChecked(false);
        speed_->setText("100");
        playback_settings();
        lifecycle_settings();
        player_settings();
        post_setting(SetRefreshPolicy{{false}});
        if (options_.reset_completion_action)
            options_.reset_completion_action();
    }

    void create_transport() {
        transport_ = std::make_unique<QWidget>(options_.embedded_transport ? this : nullptr);
        transport_->setAttribute(Qt::WA_QuitOnClose, options_.simulate_environment);
        transport_->setWindowTitle(options_.simulate_environment
                                       ? "MPLFlow — transport (silent simulation)"
                                       : "MPLFlow — transport");
        auto* layout = new QHBoxLayout(transport_.get());
        layout->addWidget(new QLabel("MPLFlow", transport_.get()));
        if (!options_.embedded_transport)
            icon_action(layout, "Playlist manager", "view-list-details",
                        QStyle::SP_FileDialogListView, [this] {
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
        connect(seek_, &QSlider::sliderPressed, this,
                [this] { seek_token_ = state_ ? state_->state.token : std::nullopt; });
        connect(seek_, &QSlider::sliderReleased, this, [this] {
            // Do not seek a different track if EOF occurred during dragging.
            const auto latest = runtime_->snapshot();
            if (seek_token_ && latest->state.token == seek_token_)
                post(
                    Seek{Milliseconds{static_cast<Milliseconds::rep>(seek_->value()) * seek_scale_},
                         seek_token_});
            seek_token_.reset();
        });
        connect(seek_, &QSlider::actionTriggered, this, [this](int) {
            if (!seek_->isSliderDown() && !seek_token_ && state_ && state_->state.token)
                post(Seek{Milliseconds{static_cast<Milliseconds::rep>(seek_->sliderPosition()) *
                                       seek_scale_},
                          state_->state.token});
        });
        if (options_.simulate_environment) {
            auto* active = new QCheckBox("Active", transport_.get());
            auto* streaming = new QCheckBox("Streaming", transport_.get());
            active->setToolTip("Simulate OBS source activation");
            streaming->setToolTip("Simulate established stream");
            layout->addWidget(active);
            layout->addWidget(streaming);
            connect(active, &QCheckBox::toggled, this,
                    [this](bool value) { post(SetSourceActive{value}); });
            connect(streaming, &QCheckBox::toggled, this,
                    [this](bool value) { post(SetStreamingEstablished{value}); });
        }
        transport_->resize(850, transport_->sizeHint().height());
    }

    static QString clock_text(std::optional<Milliseconds> duration) {
        if (!duration)
            return QStringLiteral("—");
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(*duration).count();
        return QString("%1:%2:%3")
            .arg(static_cast<qlonglong>(seconds / 3600), 2, 10, QChar('0'))
            .arg(static_cast<qlonglong>(seconds / 60 % 60), 2, 10, QChar('0'))
            .arg(static_cast<qlonglong>(seconds % 60), 2, 10, QChar('0'));
    }
    static QString estimate_text(const TimeEstimate& estimate) {
        switch (estimate.kind) {
        case EstimateKind::finite:
            return clock_text(estimate.value);
        case EstimateKind::unknown:
            return "Unknown";
        case EstimateKind::unbounded:
            return "Unlimited";
        default:
            return QStringLiteral("—");
        }
    }
    void update_transport() {
        const auto& s = state_->state;
        const bool active = s.token && s.player.state != PlayerState::paused;
        setup_icon(play_pause_, active ? "media-playback-pause" : "media-playback-start",
                   active ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay,
                   active ? "Pause" : "Play");
        if (!seek_->isSliderDown()) {
            const auto duration = s.timing.duration.value_or(0ms).count();
            seek_scale_ =
                std::max<Milliseconds::rep>(1, duration / std::numeric_limits<int>::max() + 1);
            const QSignalBlocker blocker(seek_);
            seek_->setRange(0, static_cast<int>(duration / seek_scale_));
            seek_->setSingleStep(
                static_cast<int>(std::max<Milliseconds::rep>(1, 1000 / seek_scale_)));
            seek_->setPageStep(
                static_cast<int>(std::max<Milliseconds::rep>(1, 10000 / seek_scale_)));
            seek_->setEnabled(s.token && s.player.seekable && duration > 0);
            seek_->setValue(static_cast<int>(
                std::min(s.timing.elapsed.value_or(0ms).count(), duration) / seek_scale_));
        }
        // The precise snapshot drives the seek bar. All labels use its separate
        // common-phase display sample, including after seeks or policy changes.
        const auto& display = s.timing.display;
        time_->setText(clock_text(display.elapsed) + " / -" +
                       estimate_text(display.track_remaining) +
                       " | Session: " + estimate_text(display.session_remaining));
    }
    void toggle_playback() {
        const auto latest = runtime_->snapshot();
        const auto& s = latest->state;
        if (!s.token)
            post(Start{});
        else if (s.player.state == PlayerState::paused)
            post(Resume{});
        else
            post(Pause{});
    }
    void post(Command command) {
        if (close_pending_ || !runtime_->post(std::move(command)))
            status_->setText("Controller unavailable");
    }
    void sync_settings(const ControllerSnapshot& state) {
        const QSignalBlocker a(loop_), b(shuffle_), c(limit_), d(visibility_), e(reactivation_),
            f(require_streaming_), g(hardware_), h(close_inactive_), i(speed_),
            j(refresh_playback_);
        loop_->setChecked(state.policy.loop);
        shuffle_->setChecked(state.policy.shuffle);
        const auto limit = state.policy.item_limit
                               ? QString::number(static_cast<qulonglong>(*state.policy.item_limit))
                               : QString{};
        if (!limit_->isModified() && limit_->text() != limit)
            limit_->setText(limit);
        visibility_->setCurrentIndex(static_cast<int>(state.lifecycle.visibility));
        reactivation_->setCurrentIndex(static_cast<int>(state.lifecycle.reactivation));
        update_reactivation_enabled();
        require_streaming_->setChecked(state.lifecycle.require_streaming);
        hardware_->setChecked(state.player_options.hardware_decoding);
        close_inactive_->setChecked(state.player_options.close_when_inactive);
        const auto speed = QString::number(state.player_options.speed_percent);
        if (!speed_->isModified() && speed_->text() != speed)
            speed_->setText(speed);
        update_speed_warning();
        refresh_playback_->setChecked(state.refresh_policy.on_track_change);
    }
    void post_setting(Command command) {
        if (!close_pending_ && runtime_->post(std::move(command)))
            settings_fence_ = runtime_->post_fence();
        else
            status_->setText("Controller unavailable");
    }
    void playback_settings() {
        bool ok = false;
        const auto text = limit_->text().trimmed();
        const auto limit = text.isEmpty() ? 0 : text.toULongLong(&ok);
        if ((!text.isEmpty() && (!ok || text.startsWith('-'))) ||
            limit > std::numeric_limits<std::size_t>::max()) {
            limit_->setToolTip("Invalid track limit; enter a positive integer or 0 for unlimited");
            status_->setText(limit_->toolTip());
            return;
        }
        limit_->setModified(false);
        limit_->setToolTip(
            "Counts accepted track completions; manual skips and explicit failures do not count.");
        post_setting(SetPlaybackPolicy{
            {shuffle_->isChecked(), loop_->isChecked(),
             limit ? std::optional<std::size_t>{static_cast<std::size_t>(limit)} : std::nullopt}});
    }
    void update_reactivation_enabled() {
        const bool enabled =
            reactivates(static_cast<VisibilityBehavior>(visibility_->currentIndex()));
        reactivation_->setEnabled(enabled);
        reactivation_label_->setEnabled(enabled);
    }
    void lifecycle_settings() {
        update_reactivation_enabled();
        post_setting(
            SetLifecyclePolicy{{static_cast<VisibilityBehavior>(visibility_->currentIndex()),
                                static_cast<ReactivationBehavior>(reactivation_->currentIndex()),
                                require_streaming_->isChecked()}});
    }
    void update_speed_warning() {
        bool ok = false;
        const auto text = speed_->text().trimmed();
        const auto speed = text.toUInt(&ok);
        const bool positive = ok && speed != 0 && !text.startsWith('-');
        // Presentation-only advice for OBS Media Source, not a Player-port limit.
        // URL entries are top-level media; directory children are local files.
        const bool supported = positive && speed <= 200 && (!has_remote_ || speed == 100);
        const auto style = supported ? QString{} : QStringLiteral("QLineEdit { color: #e53935; }");
        if (speed_->styleSheet() != style)
            speed_->setStyleSheet(style);
        speed_->setToolTip(!positive ? "Invalid playback speed; enter a positive percentage"
                           : supported
                               ? "Applies to the next load (OBS local files: 1–200%; "
                                 "URLs: 100%)"
                               : "OBS supports 1–200% for local files and 100% for URLs. "
                                 "This value is saved but playback may fail on the next load.");
    }
    void player_settings() {
        update_speed_warning();
        bool ok = false;
        const auto speed = speed_->text().trimmed().toUInt(&ok);
        if (!ok || !speed || speed_->text().trimmed().startsWith('-')) {
            speed_->setToolTip("Invalid playback speed; enter a positive percentage");
            status_->setText(speed_->toolTip());
            return;
        }
        speed_->setModified(false);
        post_setting(
            SetPlayerOptions{{hardware_->isChecked(), close_inactive_->isChecked(), speed}});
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

    void refresh_state() {
        if (!runtime_->connected()) {
            status_->setText("Source removed");
            if (options_.embedded_transport && !close_pending_)
                close();
            return;
        }
        auto next = runtime_->snapshot();
        if (runtime_->failure()) {
            status_->setText("Controller execution failed");
            if (export_fence_) {
                export_fence_.reset();
                ModalScope modal(*this);
                QMessageBox::warning(this, "Export failed",
                                     "Controller execution failed before export");
            }
            return;
        }
        if (next == state_)
            return;
        const bool reset = snapshot_ != next->state.playlist;
        const auto selected = model_->entryId(selection());
        std::set<ItemId> collapsed;
        if (reset) {
            for (int r = 0; r < model_->rowCount(); ++r) {
                auto i = model_->index(r, 0);
                if (!tree_->isExpanded(i) && model_->entryId(i))
                    collapsed.insert(*model_->entryId(i));
            }
        }
        publishing_ = true;
        state_ = std::move(next);
        snapshot_ = state_->state.playlist;
        if (reset) {
            has_remote_ = std::ranges::any_of(snapshot_->entries(), [](const Entry& entry) {
                const auto* media = std::get_if<MediaItem>(&entry);
                return media && std::holds_alternative<RemoteMedia>(media->location);
            });
            update_speed_warning();
        }
        const bool model_reset = model_->setState(state_->state);
        if (!settings_fence_ || state_->state.completed_fence >= *settings_fence_) {
            settings_fence_.reset();
            sync_settings(state_->state);
        }
        if (model_reset) {
            for (int r = 0; r < model_->rowCount(); ++r) {
                auto i = model_->index(r, 0);
                if (model_->entryId(i) && !collapsed.contains(*model_->entryId(i)))
                    tree_->expand(i);
            }
            if (selected) {
                auto index = model_->indexForId(*selected);
                if (index.isValid())
                    tree_->setCurrentIndex(index);
            }
        }
        publishing_ = false;
        update_actions();
        update_transport();
        const auto& s = state_->state;
        QString label = options_.simulate_environment ? "Silent simulation — " : "";
        if (s.waiting_for_stream)
            label += "waiting for stream";
        else if (s.waiting_for_discovery)
            label += "waiting for discovery";
        else if (s.session == SessionState::completed)
            label += "playlist completed";
        else if (s.session == SessionState::failed)
            label += "failed";
        else if (s.token) {
            label += s.player.state == PlayerState::paused    ? "paused"
                     : s.player.state == PlayerState::loading ? "loading"
                                                              : "playing";
            if (s.current) {
                const auto i = snapshot_->index_of(*s.current);
                label += i ? ": " + QString::fromStdString(snapshot_->at(*i)->display_name())
                           : " (removed occurrence)";
            }
        } else
            label += "idle/stopped";
        for (const auto* error : {&s.error, &s.edit_error, &s.policy_error})
            if (!error->empty())
                label += " | " + QString::fromStdString(*error);
        status_->setText(label);
        if (export_fence_ && state_->state.completed_fence >= *export_fence_) {
            const auto path = std::exchange(export_path_, QString{});
            export_fence_.reset();
            write_configuration(path, state_);
        }
    }
    void add_files() {
        ModalScope modal(*this);
        const auto files = QFileDialog::getOpenFileNames(this, "Add media files");
        for (const auto& file : files) {
            auto path = local_path(file);
            if (path.is_absolute())
                post(EditCommand{InsertMedia{std::nullopt, LocalFile{std::move(path)}}});
        }
    }
    void add_directory() {
        ModalScope modal(*this);
        const auto path = QFileDialog::getExistingDirectory(this, "Add directory");
        if (close_pending_ || path.isEmpty() || !local_path(path).is_absolute())
            return;
        const auto answer = QMessageBox::question(
            this, "Directory", "Include subdirectories?",
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::No);
        if (answer != QMessageBox::Cancel)
            post(EditCommand{
                InsertDirectory{std::nullopt, local_path(path), answer == QMessageBox::Yes}});
    }
    void add_url() {
        ModalScope modal(*this);
        bool ok = false;
        const auto url =
            QInputDialog::getText(this, "Add URL", "Direct media URL (HTTP or HTTPS for OBS)",
                                  QLineEdit::Normal, {}, &ok)
                .trimmed();
        if (ok && !url.isEmpty() && !url.contains(QChar(u'\0')))
            post(EditCommand{InsertMedia{std::nullopt, RemoteMedia{url.toUtf8().toStdString()}}});
    }
    void remove_entry() {
        if (top_selected())
            post(EditCommand{RemoveEntry{*model_->entryId(selection())}});
    }
    void move_entry(int delta) {
        if (!top_selected())
            return;
        const auto target = selection().row() + delta;
        if (target >= 0 && target < model_->rowCount())
            post(EditCommand{
                MoveEntry{*model_->entryId(selection()), static_cast<std::size_t>(target)}});
    }
    void configure_entry() {
        ModalScope modal(*this);
        if (!top_selected())
            return;
        // Copy the entry before entering a nested dialog event loop.
        const auto entry = snapshot_->entries().at(selection().row());
        if (const auto* directory = std::get_if<DirectoryEntry>(&entry)) {
            const auto path = QFileDialog::getExistingDirectory(this, "Change directory",
                                                                path_text(directory->path));
            if (close_pending_ || path.isEmpty() || !local_path(path).is_absolute())
                return;
            const auto answer =
                QMessageBox::question(this, "Directory", "Include subdirectories?",
                                      QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
                                      directory->recursive ? QMessageBox::Yes : QMessageBox::No);
            if (answer != QMessageBox::Cancel)
                post(EditCommand{ConfigureDirectory{directory->id, local_path(path),
                                                    answer == QMessageBox::Yes}});
        } else {
            const auto& media = std::get<MediaItem>(entry);
            if (const auto* local = std::get_if<LocalFile>(&media.location)) {
                const auto path =
                    QFileDialog::getOpenFileName(this, "Change media file", path_text(local->path));
                if (!path.isEmpty() && local_path(path).is_absolute())
                    post(EditCommand{ConfigureMedia{media.id, LocalFile{local_path(path)}}});
            } else {
                bool ok = false;
                const auto url =
                    QInputDialog::getText(
                        this, "Change URL", "Direct media URL (HTTP or HTTPS for OBS)",
                        QLineEdit::Normal,
                        QString::fromStdString(std::get<RemoteMedia>(media.location).url), &ok)
                        .trimmed();
                if (ok && !url.isEmpty() && !url.contains(QChar(u'\0')))
                    post(EditCommand{
                        ConfigureMedia{media.id, RemoteMedia{url.toUtf8().toStdString()}}});
            }
        }
    }
    void refresh_directory() {
        if (top_selected())
            post(RequestDirectoryScan{*model_->entryId(selection()), std::nullopt});
    }
    void play(ItemId id) {
        post(Select{id});
    }
    void stop() {
        post(Stop{});
    }
    void navigate(int delta) {
        if (delta < 0)
            post(Previous{});
        else
            post(Next{});
    }
    void export_configuration() {
        ModalScope modal(*this);
        const auto path = QFileDialog::getSaveFileName(this, "Export published configuration", {},
                                                       "JSON (*.json)");
        if (close_pending_ || path.isEmpty())
            return;
        if (export_fence_) {
            QMessageBox::information(this, "Export pending", "A previous export is still pending.");
            return;
        }
        export_fence_ = runtime_->post_fence();
        if (!export_fence_) {
            QMessageBox::warning(this, "Export failed", "Controller unavailable");
            return;
        }
        export_path_ = path;
    }
    void write_configuration(const QString& path, PublishedState published) {
        ModalScope modal(*this);
        try {
            options_.export_configuration(path, std::move(published));
        } catch (const std::exception& e) {
            QMessageBox::warning(this, "Export failed", QString::fromUtf8(e.what()));
        }
    }
    QString export_path_;
    std::optional<std::uint64_t> export_fence_;
    std::shared_ptr<RuntimeAccess> runtime_;
    int modal_depth_ = 0;
    bool close_pending_ = false;
    qt::WindowOptions options_;
    PublishedState state_;
    std::optional<std::uint64_t> settings_fence_;
    std::optional<PlaybackToken> seek_token_;
    Milliseconds::rep seek_scale_ = 1;
    QLineEdit* limit_ = nullptr;
    QCheckBox* require_streaming_ = nullptr;
    std::unique_ptr<QWidget> transport_;
    QToolButton* play_pause_ = nullptr;
    QSlider* seek_ = nullptr;
    QLabel* time_ = nullptr;
    QCheckBox* loop_ = nullptr;
    QCheckBox* shuffle_ = nullptr;
    QComboBox* visibility_ = nullptr;
    QComboBox* reactivation_ = nullptr;
    QWidget* reactivation_label_ = nullptr;
    QCheckBox* hardware_ = nullptr;
    QCheckBox* close_inactive_ = nullptr;
    QCheckBox* refresh_playback_ = nullptr;
    QLineEdit* speed_ = nullptr;
    Snapshot snapshot_ = std::make_shared<const Playlist>();
    bool publishing_ = false;
    bool has_remote_ = false;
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

namespace playlist::qt {
std::unique_ptr<QWidget> make_playlist_window(std::shared_ptr<playback::RuntimeAccess> access,
                                              WindowOptions options) {
    if (!access || !access->connected())
        throw std::invalid_argument("Playlist editor requires a connected runtime");
    return std::make_unique<PlaylistWindow>(std::move(access), std::move(options));
}
std::unique_ptr<QWidget>
make_playlist_window(const std::shared_ptr<playback::ControllerRuntime>& runtime,
                     WindowOptions options) {
    return make_playlist_window(std::make_shared<playback::RuntimeAccess>(runtime),
                                std::move(options));
}
} // namespace playlist::qt
