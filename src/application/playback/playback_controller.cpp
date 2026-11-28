#include "application/playback/playback_controller.hpp"

#include "core/playlist_editor.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace playlist::playback {

PlaybackController::PlaybackController(Snapshot playlist, std::unique_ptr<Player> player,
                                       PlayerOptions options,
                                       std::optional<ItemId> restored_high_water_mark)
    : playlist_(std::move(playlist)), player_(std::move(player)), options_(options) {
    if (!playlist_ || !player_ || options_.speed_percent == 0) {
        throw std::invalid_argument("Controller requires playlist, player and nonzero speed");
    }
    ItemId maximum = 0;
    for (const auto& entry : playlist_->entries()) {
        maximum = std::max(maximum, std::visit([](const auto& value) { return value.id; }, entry));
    }
    for (std::size_t i = 0; i < playlist_->size(); ++i) {
        maximum = std::max(maximum, playlist_->at(i)->id);
        ids_.push_back(playlist_->at(i)->id);
    }
    if (restored_high_water_mark && *restored_high_water_mark < maximum) {
        throw std::invalid_argument("Restored identity high-water mark is below existing IDs");
    }
    allocator_ = ItemIdAllocator(restored_high_water_mark.value_or(maximum));
    order_.reset(ids_);
    player_->set_event_sink([this](PlayerEvent event) { enqueue(std::move(event)); });
}

PlaybackController::~PlaybackController() {
    player_->set_event_sink({});
    player_->stop();
}

void PlaybackController::enqueue(Message message) {
    std::lock_guard lock(ingress_mutex_);
    ingress_.push_back(std::move(message));
}

void PlaybackController::post(Command command) {
    enqueue(std::move(command));
}

bool PlaybackController::step() {
    std::optional<Message> message;
    {
        std::lock_guard lock(ingress_mutex_);
        if (ingress_.empty()) {
            return false;
        }
        message.emplace(std::move(ingress_.front()));
        ingress_.pop_front();
    }
    std::visit([this](const auto& value) { handle(value); }, *message);
    return true;
}

ControllerSnapshot PlaybackController::snapshot() const {
    return {playlist_, order_.sequence(), order_.current(),
            token_,    session_,          status_,
            error_,    edit_error_,       allocator_.high_water_mark()};
}

void PlaybackController::replace_playlist(Playlist playlist) {
    // Prepare everything before committing. A reader on the owner thread sees
    // either the old coherent state or the new one, never a partial revision.
    auto next = std::make_shared<const Playlist>(std::move(playlist));
    std::vector<ItemId> ids;
    ids.reserve(next->size());
    for (std::size_t i = 0; i < next->size(); ++i) {
        ids.push_back(next->at(i)->id);
    }
    auto order = order_;
    if (ids != ids_) {
        order.reconcile(ids);
    }
    playlist_ = std::move(next);
    ids_ = std::move(ids);
    order_ = std::move(order);
    if (ids_.empty() && session_ == SessionState::active) {
        stop(SessionState::stopped);
    }
}

void PlaybackController::handle_edit(const EditCommand& command) {
    try {
        auto next = std::visit(
            [this](const auto& action) -> Playlist {
                using T = std::decay_t<decltype(action)>;
                if constexpr (std::is_same_v<T, InsertMedia>) {
                    return edit::insert(*playlist_, action.position,
                                        MediaItem{allocator_.allocate(), action.location, {}});
                } else if constexpr (std::is_same_v<T, InsertDirectory>) {
                    return edit::insert(*playlist_, action.position,
                                        DirectoryEntry{allocator_.allocate(), action.path, {}});
                } else if constexpr (std::is_same_v<T, RemoveEntry>) {
                    return edit::remove(*playlist_, action.id);
                } else if constexpr (std::is_same_v<T, MoveEntry>) {
                    return edit::move(*playlist_, action.id, action.position);
                } else if constexpr (std::is_same_v<T, ConfigureMedia>) {
                    return edit::configure_media(*playlist_, action.id, allocator_.allocate(),
                                                 action.location);
                } else if constexpr (std::is_same_v<T, ConfigureDirectory>) {
                    return edit::configure_directory(*playlist_, action.id, allocator_.allocate(),
                                                     action.path);
                } else if constexpr (std::is_same_v<T, RefreshDirectory>) {
                    return edit::refresh_directory(*playlist_, action.id, action.paths,
                                                   [this] { return allocator_.allocate(); });
                } else {
                    return edit::update_metadata(*playlist_, action.id, action.metadata);
                }
            },
            command);
        replace_playlist(std::move(next));
        edit_error_.clear();
    } catch (const std::invalid_argument& error) {
        edit_error_ = error.what();
    } catch (const std::out_of_range& error) {
        edit_error_ = error.what();
    } catch (const std::overflow_error& error) {
        edit_error_ = error.what();
    }
}

void PlaybackController::load(ItemId id) {
    const auto index = playlist_->index_of(id);
    if (!index) {
        throw std::logic_error("Traversal references missing media");
    }
    if (last_token_ == std::numeric_limits<PlaybackToken>::max()) {
        fail("Playback token space exhausted");
        return;
    }
    token_ = ++last_token_;
    session_ = SessionState::active;
    status_ = {};
    status_.state = PlayerState::loading;
    error_.clear();
    player_->load({*token_, playlist_->at(*index)->location, options_});
}

void PlaybackController::stop(SessionState state) {
    // Invalidate before calling the backend: stop may synchronously emit events.
    token_.reset();
    session_ = state;
    status_ = {};
    status_.state = PlayerState::stopped;
    error_.clear();
    player_->stop();
}

void PlaybackController::advance(bool natural) {
    if (const auto id = order_.next()) {
        load(*id);
    } else if (natural) {
        token_.reset();
        session_ = SessionState::completed;
    } else {
        stop(SessionState::stopped);
    }
}

void PlaybackController::fail(std::string error) {
    token_.reset();
    session_ = SessionState::failed;
    status_.state = PlayerState::failed;
    status_.seekable = false;
    error_ = std::move(error);
    player_->stop();
}

void PlaybackController::handle(const Command& command) {
    std::visit(
        [this](const auto& action) {
            using T = std::decay_t<decltype(action)>;
            if constexpr (std::is_same_v<T, EditCommand>) {
                handle_edit(action);
            } else if constexpr (std::is_same_v<T, Start>) {
                if (session_ == SessionState::active) {
                    return;
                }
                order_.reset(ids_);
                if (const auto id = order_.next()) {
                    load(*id);
                } else {
                    stop(SessionState::stopped);
                }
            } else if constexpr (std::is_same_v<T, Stop>) {
                stop(SessionState::stopped);
            } else if constexpr (std::is_same_v<T, Next>) {
                advance(false);
            } else if constexpr (std::is_same_v<T, Previous>) {
                if (const auto id = order_.previous()) {
                    load(*id);
                }
            } else if constexpr (std::is_same_v<T, Select>) {
                if (order_.select(action.id)) {
                    load(action.id);
                }
            } else if constexpr (std::is_same_v<T, Pause>) {
                if (token_) {
                    player_->pause();
                }
            } else if constexpr (std::is_same_v<T, Resume>) {
                if (token_) {
                    player_->resume();
                }
            } else if constexpr (std::is_same_v<T, Seek>) {
                if (token_) {
                    player_->seek(action.position);
                }
            }
        },
        command);
}

void PlaybackController::handle(const PlayerEvent& event) {
    if (!token_ || event.token != *token_) {
        return;
    }
    if (const auto* changed = std::get_if<StateChanged>(&event.data)) {
        status_ = changed->status;
        switch (status_.state) {
        case PlayerState::ended:
            advance(true);
            break;
        case PlayerState::failed:
            fail("Playback failed");
            break;
        case PlayerState::stopped:
            token_.reset();
            session_ = SessionState::stopped;
            break;
        default:
            break;
        }
    } else if (const auto* failure = std::get_if<PlaybackFailed>(&event.data)) {
        // First increment: fail closed; skipping failed candidates comes with policy work.
        fail(failure->message);
    } else if (const auto* discovered = std::get_if<MetadataDiscovered>(&event.data)) {
        const auto id = order_.current();
        const auto index = id ? playlist_->index_of(*id) : std::nullopt;
        if (index) {
            // Partial backend tags must not erase already discovered information.
            auto metadata = playlist_->at(*index)->metadata;
            const auto& incoming = discovered->metadata;
            if (!incoming.title.empty())
                metadata.title = incoming.title;
            if (!incoming.artist.empty())
                metadata.artist = incoming.artist;
            if (!incoming.license.empty())
                metadata.license = incoming.license;
            if (!incoming.copyright.empty())
                metadata.copyright = incoming.copyright;
            if (incoming.duration)
                metadata.duration = incoming.duration;
            replace_playlist(edit::update_metadata(*playlist_, *id, std::move(metadata)));
        }
    }
}

} // namespace playlist::playback
