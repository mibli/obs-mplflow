#include "adapters/obs/obs_frontend.hpp"
#include "adapters/obs/editor_registry.hpp"
#include "adapters/qt/playlist_window.hpp"

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <algorithm>
#include <obs-frontend-api.h>
#include <stdexcept>

namespace playlist::obs {
namespace {
using Access = EditorRegistry::Access;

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
        action_ = static_cast<QAction*>(obs_frontend_add_tools_menu_qaction("Edit playlist"));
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
            blog(LOG_ERROR, "Playlist frontend: %s", e.what());
        } catch (...) {
            blog(LOG_ERROR, "Playlist frontend: unexpected exception");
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
            menu_->addAction("No playlist sources")->setEnabled(false);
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
        auto widget = qt::make_playlist_window(item.access, options);
        widget->setWindowTitle(QStringLiteral("Playlist — ") + item.name);
        windows_.push_back({item.access, QPointer<QWidget>(widget.get())});
        widget->setAttribute(Qt::WA_DeleteOnClose);
        widget.release()->show(); // Parent owns the dialog; QPointer observes it.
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
        if (registry_->take_save_request())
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
                self.close_editors();
                break;
            case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
            case OBS_FRONTEND_EVENT_FINISHED_LOADING:
                self.changing_ = false;
                self.registry_->set_streaming(obs_frontend_streaming_active());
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
        blog(LOG_ERROR, "Playlist frontend unavailable: %s", e.what());
    } catch (...) {
        blog(LOG_ERROR, "Playlist frontend unavailable");
    }
}

void uninstall_frontend() noexcept {
    frontend.reset();
}

} // namespace playlist::obs
