#include "application/playback/playback_controller.hpp"

#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace playlist::playback {

PlaybackController::PlaybackController(Snapshot playlist, std::unique_ptr<Player> player,
                                       PlayerOptions options)
    : playlist_(std::move(playlist)), player_(std::move(player)), options_(options) {
    if (!playlist_ || !player_ || options_.speed_percent == 0) {
        throw std::invalid_argument("Controller requires playlist, player and nonzero speed");
    }
    for (std::size_t i = 0; i < playlist_->size(); ++i) {
        ids_.push_back(playlist_->at(i)->id);
    }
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
    return {playlist_, order_.sequence(), order_.current(), token_, session_, status_, error_};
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
            if constexpr (std::is_same_v<T, Start>) {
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
    }
    // Metadata events are intentionally deferred until playlist mutation integration.
}

} // namespace playlist::playback
