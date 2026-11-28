#pragma once

#include "application/playback/player.hpp"
#include "core/playback_order.hpp"

#include <deque>
#include <mutex>

namespace playlist::playback {

enum class SessionState { idle, active, stopped, completed, failed };
struct Start {};
struct Stop {};
struct Next {};
struct Previous {};
struct Select {
    ItemId id;
};
struct Pause {};
struct Resume {};
struct Seek {
    Milliseconds position;
};
using Command = std::variant<Start, Stop, Next, Previous, Select, Pause, Resume, Seek>;

struct ControllerSnapshot {
    Snapshot playlist;
    std::vector<ItemId> order;
    std::optional<ItemId> current;
    std::optional<PlaybackToken> token;
    SessionState session;
    PlayerStatus player;
    std::string error;
};

// One owner thread drains messages and reads state. Any producer may post commands.
// The backend sink only enqueues; no backend operation runs under the ingress lock.
// The owner must stop producers before destroying the controller.
class PlaybackController final {
  public:
    PlaybackController(Snapshot playlist, std::unique_ptr<Player> player,
                       PlayerOptions options = {});
    ~PlaybackController();
    PlaybackController(const PlaybackController&) = delete;
    PlaybackController& operator=(const PlaybackController&) = delete;

    void post(Command command);
    // Process at most one message, including any queued backend event.
    [[nodiscard]] bool step();
    [[nodiscard]] ControllerSnapshot snapshot() const;

  private:
    using Message = std::variant<Command, PlayerEvent>;
    void enqueue(Message message);
    void handle(const Command& command);
    void handle(const PlayerEvent& event);
    void load(ItemId id);
    void stop(SessionState state);
    void advance(bool natural);
    void fail(std::string error);

    Snapshot playlist_;
    std::unique_ptr<Player> player_;
    PlayerOptions options_;
    PlaybackOrder order_;
    std::vector<ItemId> ids_;
    PlaybackToken last_token_ = 0;
    std::optional<PlaybackToken> token_;
    SessionState session_ = SessionState::idle;
    PlayerStatus status_;
    std::string error_;
    std::mutex ingress_mutex_;
    std::deque<Message> ingress_;
};

} // namespace playlist::playback
