// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/obs/obs_frontend.hpp"
#include "adapters/obs/editor_registry.hpp"
#include "adapters/qt/playlist_window.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <obs-frontend-api.h>
#include <set>
#include <stdexcept>

namespace playlist::obs {
namespace {
using Access = EditorRegistry::Access;
using SourceRef = std::unique_ptr<obs_source_t, decltype(&obs_source_release)>;

struct SceneChoice {
    QString uuid;
    QString name;
    bool operator==(const SceneChoice&) const = default;
};

// Only call on the frontend thread. List references belong to this short scope,
// never to a configuration rule or an open editor. Names are presentation only.
class SceneList final {
  public:
    SceneList() {
        obs_frontend_get_scenes(&list_);
    }
    ~SceneList() {
        obs_frontend_source_list_free(&list_);
    }
    SceneList(const SceneList&) = delete;
    SceneList& operator=(const SceneList&) = delete;

    [[nodiscard]] obs_source_t* find(std::string_view uuid) const {
        if (uuid.empty())
            return nullptr;
        for (size_t i = 0; i < list_.sources.num; ++i) {
            auto* scene = list_.sources.array[i];
            const auto* id = obs_source_get_uuid(scene);
            if (id && uuid == id && !obs_source_removed(scene))
                return scene;
        }
        return nullptr;
    }

    [[nodiscard]] std::set<std::string> ids() const {
        std::set<std::string> result;
        for (size_t i = 0; i < list_.sources.num; ++i) {
            auto* scene = list_.sources.array[i];
            const auto* id = obs_source_get_uuid(scene);
            if (id && *id && !obs_source_removed(scene))
                result.emplace(id);
        }
        return result;
    }

    [[nodiscard]] std::vector<SceneChoice> choices() const {
        std::vector<SceneChoice> result;
        for (size_t i = 0; i < list_.sources.num; ++i) {
            auto* scene = list_.sources.array[i];
            const auto* id = obs_source_get_uuid(scene);
            if (id && *id && !obs_source_removed(scene))
                result.push_back(
                    {QString::fromUtf8(id), QString::fromUtf8(obs_source_get_name(scene))});
        }
        return result;
    }

  private:
    obs_frontend_source_list list_{};
};

// Only frontend/UI state lives here. No strong OBS source references or owning
// references to ControllerRuntime, Player or ObsOutput cross into this object.
class Frontend final : public QObject {
  public:
    explicit Frontend(std::shared_ptr<EditorRegistry> registry) : registry_(std::move(registry)) {
    }

    ~Frontend() override {
        shutdown();
        // Module unload occurs after normal GUI event dispatch has stopped.
        // Normally the main window already destroyed its child dialogs.
        for (auto& window : windows_) {
            if (window.widget)
                delete window.widget.data();
        }
    }

    void start() {
        main_ = static_cast<QWidget*>(obs_frontend_get_main_window());
        if (!main_)
            throw std::runtime_error("OBS main window unavailable");
        action_ =
            static_cast<QAction*>(obs_frontend_add_tools_menu_qaction("MPLFlow: Edit playlist"));
        if (!action_)
            throw std::runtime_error("OBS Tools menu unavailable");
        menu_ = new QMenu(main_.data());
        action_->setMenu(menu_.data());
        connect(menu_.data(), &QMenu::aboutToShow, this,
                [this] { guarded([this] { populate(); }); });
        connect(&timer_, &QTimer::timeout, this, [this] { guarded([this] { poll(); }); });
        registry_->set_streaming(obs_frontend_streaming_active());
        obs_frontend_add_event_callback(event, this);
        registered_ = true;
        timer_.start(250);
    }

  private:
    struct Choice {
        QString name;
        Access access;
    };
    struct Enumeration {
        EditorRegistry& registry;
        std::vector<Choice> choices;
        std::exception_ptr error;
    };
    struct Window {
        Access access;
        QPointer<QWidget> widget;
    };

    template <class F> static void guarded(F&& f) noexcept {
        try {
            f();
        } catch (const std::exception& e) {
            blog(LOG_ERROR, "[obs-mplflow] Frontend: %s", e.what());
        } catch (...) {
            blog(LOG_ERROR, "[obs-mplflow] Frontend: unexpected exception");
        }
    }

    static bool enumerate(void* data, obs_source_t* source) noexcept {
        auto& e = *static_cast<Enumeration*>(data);
        try {
            if (!obs_source_removed(source)) {
                if (auto access = e.registry.find(source)) {
                    e.choices.push_back(
                        {QString::fromUtf8(obs_source_get_name(source)), std::move(access)});
                }
            }
            return true;
        } catch (...) {
            e.error = std::current_exception();
            return false;
        }
    }

    std::vector<Choice> choices() {
        Enumeration e{*registry_, {}, {}};
        // Borrow sources only for the enumeration callback. A stale selection
        // keeps a detachable access object, never a source reference.
        obs_enum_sources(enumerate, &e);
        if (e.error)
            std::rethrow_exception(e.error);
        std::sort(e.choices.begin(), e.choices.end(),
                  [](const Choice& a, const Choice& b) { return a.name < b.name; });
        return std::move(e.choices);
    }

    void populate() {
        menu_->clear();
        if (changing_ || exiting_)
            return;
        const auto available = choices();
        for (const auto& item : available) {
            auto name = item.name;
            name.replace('&', "&&");
            auto* action = menu_->addAction(name);
            connect(action, &QAction::triggered, this,
                    [this, item] { guarded([&] { open(item); }); });
        }
        if (available.empty())
            menu_->addAction("No MPLFlow sources")->setEnabled(false);
    }

    void open(const Choice& item) {
        if (changing_ || exiting_ || !main_ || !item.access->connected())
            return;
        for (auto& window : windows_) {
            if (window.access == item.access && window.widget) {
                window.widget->show();
                window.widget->raise();
                window.widget->activateWindow();
                return;
            }
        }
        qt::WindowOptions options;
        options.embedded_transport = true;
        options.allow_remote = false; // Native player currently rejects remote input.
        options.parent = main_.data();
        options.edit_completion_action = [this, access = item.access](QWidget* parent) {
            guarded([&] { edit_completion_action(access, parent); });
        };
        options.reset_completion_action = [this, access = item.access] {
            guarded([&] { (void)registry_->set_completion_action(access, {}); });
        };
        auto widget = qt::make_playlist_window(item.access, options);
        widget->setWindowTitle(QStringLiteral("MPLFlow — ") + item.name);
        windows_.push_back({item.access, QPointer<QWidget>(widget.get())});
        widget->setAttribute(Qt::WA_DeleteOnClose);
        widget.release()->show(); // Parent owns the dialog; QPointer observes it.
    }

    void edit_completion_action(const Access& access, QWidget* parent) {
        if (!collection_ready_ || changing_ || exiting_ || !access->connected())
            return;
        // Refresh from the actual current collection, not an earlier editor snapshot.
        registry_->reconcile_scenes(SceneList{}.ids());
        const auto initial = registry_->completion_action(access);
        if (!initial)
            return;

        QDialog dialog(parent);
        dialog.setWindowTitle("Session completion action");
        auto* form = new QFormLayout(&dialog);
        auto* enabled = new QCheckBox("Switch scene on session completion", &dialog);
        auto* target = new QComboBox(&dialog);
        auto* unverified = new QCheckBox("Allow accepted unverified completions", &dialog);
        auto* explanation =
            new QLabel("Switch only if this playlist is active in the current program scene. "
                       "Manual stops, skips and failed sessions do not trigger this action. "
                       "Unverified ends may be accepted by the OBS player but require separate "
                       "permission here.",
                       &dialog);
        explanation->setWordWrap(true);
        auto* buttons =
            new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
        form->addRow(explanation);
        form->addRow(enabled);
        form->addRow("Destination scene", target);
        form->addRow(unverified);
        form->addRow(buttons);
        enabled->setChecked(initial->enabled());
        unverified->setChecked(initial->accept_unverified);

        const auto update_enabled = [&] {
            const bool on = enabled->isChecked();
            target->setEnabled(on);
            unverified->setEnabled(on);
            const auto to = target->currentData().toString();
            buttons->button(QDialogButtonBox::Ok)->setEnabled(!on || !to.isEmpty());
        };
        std::vector<SceneChoice> previous;
        const auto refill = [&](const std::vector<SceneChoice>& choices, const QString& to) {
            const QSignalBlocker block_target(target);
            target->clear();
            target->addItem("Select scene…", QString{});
            for (const auto& scene : choices)
                target->addItem(scene.name, scene.uuid);
            const int index = target->findData(to);
            if (!to.isEmpty() && index < 0) {
                // A missing UUID invalidates the entire draft, not just its name.
                enabled->setChecked(false);
                unverified->setChecked(false);
            }
            target->setCurrentIndex(std::max(index, 0));
            previous = choices;
            update_enabled();
        };
        refill(SceneList{}.choices(), QString::fromStdString(initial->target_scene));
        connect(enabled, &QCheckBox::toggled, &dialog, update_enabled);
        connect(target, &QComboBox::currentIndexChanged, &dialog, update_enabled);
        connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

        // The manager's ModalScope keeps it alive if OBS removes the source or
        // changes collection during this nested event loop. Names update in place;
        // an unchanged list never disrupts a combo's open popup.
        QTimer refresh;
        connect(&refresh, &QTimer::timeout, &dialog, [&] {
            guarded([&] {
                if (!collection_ready_ || changing_ || exiting_ || !access->connected()) {
                    dialog.reject();
                    return;
                }
                const auto choices = SceneList{}.choices();
                if (choices != previous)
                    refill(choices, target->currentData().toString());
            });
        });
        refresh.start(250);
        dialog.resize(500, dialog.sizeHint().height());
        if (dialog.exec() != QDialog::Accepted || !collection_ready_ || changing_ || exiting_ ||
            !access->connected())
            return;

        // Validate again before committing, including deletion without a callback.
        const SceneList live;
        registry_->reconcile_scenes(live.ids());
        CompletionAction action;
        if (enabled->isChecked()) {
            action = {target->currentData().toString().toStdString(), unverified->isChecked()};
            if (!action.enabled() || !live.find(action.target_scene))
                return;
        }
        (void)registry_->set_completion_action(access, std::move(action));
    }

    struct ActiveSources {
        EditorRegistry& registry;
        std::vector<Access> sources;
        std::exception_ptr error;
    };

    static void active_source(obs_source_t*, obs_source_t* child, void* data) noexcept {
        auto& found = *static_cast<ActiveSources*>(data);
        try {
            if (!obs_source_removed(child) && obs_source_active(child)) {
                if (auto access = found.registry.find(child))
                    found.sources.push_back(std::move(access));
            }
        } catch (...) {
            found.error = std::current_exception();
        }
    }

    void apply_completion_actions(const SceneList& scenes) {
        const auto notices = registry_->take_completion_actions();
        if (notices.empty())
            return;
        const SourceRef program{obs_frontend_get_current_scene(), obs_source_release};
        if (!program || obs_source_removed(program.get()))
            return;
        const auto* uuid = obs_source_get_uuid(program.get());
        if (!uuid || !scenes.find(uuid))
            return;
        ActiveSources active{*registry_, {}, {}};
        obs_source_enum_active_tree(program.get(), active_source, &active);
        if (active.error)
            std::rethrow_exception(active.error);

        std::set<std::string> targets;
        for (const auto& notice : notices) {
            if (std::find(active.sources.begin(), active.sources.end(), notice.access) ==
                    active.sources.end() ||
                !notice.access->connected() || notice.access->failure() ||
                registry_->completion_action(notice.access) != notice.action)
                continue;
            if (should_switch_scene(notice.action, notice.event, notice.access->snapshot()->state,
                                    uuid) &&
                scenes.find(notice.action.target_scene))
                targets.insert(notice.action.target_scene);
        }
        // Conflicting simultaneous requests are ambiguous. Never choose by pointer
        // ordering or chain multiple automatic transitions in one frontend poll.
        if (targets.size() > 1) {
            blog(LOG_WARNING,
                 "[obs-mplflow] Scene switching: conflicting completion actions ignored");
            return;
        }
        if (targets.size() == 1) {
            if (auto* target = scenes.find(*targets.begin()))
                obs_frontend_set_current_scene(target);
        }
    }

    void poll() {
        std::erase_if(windows_, [](const Window& window) { return !window.widget; });
        if (changing_ || exiting_)
            return;
        if (!windows_.empty()) {
            const auto available = choices();
            for (auto& window : windows_) {
                if (std::none_of(available.begin(), available.end(), [&](const Choice& item) {
                        return item.access == window.access;
                    })) {
                    window.widget->close();
                }
            }
        }
        if (collection_ready_) {
            const SceneList scenes;
            // OBS can suppress scene-list events during save-disabled phases.
            // Reconcile on every ready poll, even when no editor is open.
            registry_->reconcile_scenes(scenes.ids());
            apply_completion_actions(scenes);
        }
        if (!changing_ && !exiting_ && registry_->take_save_request())
            obs_frontend_save();
    }

    void close_editors() {
        for (auto& window : windows_) {
            if (window.widget)
                window.widget->close();
        }
        if (menu_) {
            menu_->close();
            menu_->clear();
        }
    }

    void shutdown() {
        timer_.stop();
        exiting_ = true;
        collection_ready_ = false;
        registry_->set_automation_ready(false);
        if (registered_) {
            obs_frontend_remove_event_callback(event, this);
            registered_ = false;
        }
        close_editors();
        if (action_) {
            action_->setMenu(nullptr);
            delete action_.data();
        }
        if (menu_)
            delete menu_.data();
    }

    static void event(obs_frontend_event event, void* data) noexcept {
        auto& self = *static_cast<Frontend*>(data);
        guarded([&] {
            switch (event) {
            case OBS_FRONTEND_EVENT_STREAMING_STARTED:
                self.registry_->set_streaming(true);
                break;
            case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
                self.registry_->set_streaming(false);
                break;
            case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
            case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
                self.changing_ = true;
                self.collection_ready_ = false;
                self.registry_->set_automation_ready(false);
                self.close_editors();
                break;
            case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
            case OBS_FRONTEND_EVENT_FINISHED_LOADING:
                self.changing_ = false;
                self.collection_ready_ = true;
                self.registry_->set_automation_ready(true);
                self.registry_->set_streaming(obs_frontend_streaming_active());
                break;
            case OBS_FRONTEND_EVENT_SCENE_CHANGED:
                self.registry_->discard_completion_actions();
                break;
            case OBS_FRONTEND_EVENT_EXIT:
                // Last supported opportunity to call the frontend API.
                self.shutdown();
                break;
            default:
                break;
            }
        });
    }

    std::shared_ptr<EditorRegistry> registry_;
    QPointer<QWidget> main_;
    QPointer<QAction> action_;
    QPointer<QMenu> menu_;
    QTimer timer_;
    std::vector<Window> windows_;
    bool registered_ = false;
    bool collection_ready_ = false;
    bool changing_ = false;
    bool exiting_ = false;
};

// OBS module lifecycle handle only; all playlist state stays per source.
std::unique_ptr<Frontend> frontend;
} // namespace

void install_frontend(std::shared_ptr<EditorRegistry> registry) noexcept {
    try {
        if (!qApp || QThread::currentThread() != qApp->thread())
            throw std::runtime_error("Playlist frontend requires the OBS GUI thread");
        auto instance = std::make_unique<Frontend>(std::move(registry));
        instance->start();
        frontend = std::move(instance);
    } catch (const std::exception& e) {
        blog(LOG_ERROR, "[obs-mplflow] Frontend unavailable: %s", e.what());
    } catch (...) {
        blog(LOG_ERROR, "[obs-mplflow] Frontend unavailable");
    }
}

void uninstall_frontend() noexcept {
    frontend.reset();
}

} // namespace playlist::obs
