// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/discovery/worker.hpp"
#include "adapters/qt/playlist_window.hpp"
#include "application/persistence/configuration.hpp"
#include "simulated_player.hpp"
#ifdef PLAYLIST_HAVE_JSON
#include "adapters/persistence/json_codec.hpp"
#include <QFile>
#include <QSaveFile>
#endif
#include <QApplication>
#include <QMessageBox>
#include <stdexcept>
#include <utility>

using namespace playlist;
using namespace playlist::playback;

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    try {
        persistence::Configuration config;
        config.playlist = std::make_shared<const Playlist>();
#ifdef PLAYLIST_HAVE_JSON
        if (app.arguments().size() > 2)
            throw std::invalid_argument("Expected at most one configuration file");
        if (app.arguments().size() > 1) {
            QFile file(app.arguments().at(1));
            if (!file.open(QIODevice::ReadOnly))
                throw std::runtime_error("Cannot open configuration");
            const auto bytes = file.readAll();
            config = persistence::json::deserialize(
                std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
        }
#else
        if (app.arguments().size() > 1)
            throw std::invalid_argument("JSON configuration support is disabled");
#endif
        auto controller = persistence::restore(config, std::make_unique<preview::SimulatedPlayer>(),
                                               discovery::make_default_worker());
        auto runtime = std::make_shared<ControllerRuntime>(std::move(controller));
        qt::WindowOptions options;
        options.simulate_environment = true;
#ifdef PLAYLIST_HAVE_JSON
        options.export_configuration = [](const QString& path, PublishedState published) {
            const auto json = persistence::json::serialize(persistence::capture(published->state));
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) ||
                file.write(json.data(), static_cast<qint64>(json.size())) !=
                    static_cast<qint64>(json.size()) ||
                !file.commit())
                throw std::runtime_error("Cannot write configuration");
        };
#endif
        auto window = qt::make_playlist_window(runtime, std::move(options));
        window->show();
        return app.exec();
    } catch (const std::exception& e) {
        QMessageBox::critical(nullptr, "Startup failed", QString::fromUtf8(e.what()));
        return 1;
    }
}
