// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "application/discovery/discovery.hpp"
#include "application/playback/player.hpp"
#include "application/playback/timing.hpp"
#include "core/item_id_allocator.hpp"
#include "core/playback_order.hpp"

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <stop_token>
#include <unordered_set>

namespace playlist::playback {

enum class SessionState { idle, active, stopped, completed, failed };
// A discrete terminal fact, not a duration estimate or an automation command.
// The final attempt token identifies this completion within one runtime lifetime.
enum class CompletionReason { item_limit, traversal_exhausted };
struct SessionCompleted {
    PlaybackToken final_token;
    CompletionReason reason;
    std::size_t completed_items;
    std::size_t unverified_completed_items;
    bool source_active;
    bool streaming_established;
    bool operator==(const SessionCompleted&) const = default;
};
// Integration-time choice, deliberately not a persisted playlist preference.
// Strict is the default; accepting ambiguous ends can count decoder failures.
enum class UnverifiedEndPolicy { reject, accept };
// Session policies are independent of decoder configuration.
struct PlaybackPolicy {
    bool shuffle = false;
    bool loop = false;
    // Number of accepted completions per session. Strict mode counts only EOF.
    // nullopt is unlimited; zero is invalid.
    std::optional<std::size_t> item_limit;
    bool operator==(const PlaybackPolicy&) const = default;
};
struct RefreshPolicy {
    bool on_track_change = false;
    bool operator==(const RefreshPolicy&) const = default;
};
struct SetRefreshPolicy {
    RefreshPolicy policy;
};
struct SetPlayerOptions {
    PlayerOptions options;
};
struct SetPlaybackPolicy {
    PlaybackPolicy policy;
};
// Environmental policies apply to automatic playback, not explicit transport.
enum class VisibilityBehavior {
    stop_and_reactivate,
    pause_and_reactivate,
    continue_playback,
    stop_when_inactive
};
enum class ReactivationBehavior { first_item, current_item, next_item, resume_item };
[[nodiscard]] constexpr bool reactivates(VisibilityBehavior visibility) noexcept {
    return visibility == VisibilityBehavior::stop_and_reactivate ||
           visibility == VisibilityBehavior::pause_and_reactivate;
}
struct LifecyclePolicy {
    VisibilityBehavior visibility = VisibilityBehavior::continue_playback;
    ReactivationBehavior reactivation = ReactivationBehavior::first_item;
    bool require_streaming = false;
    bool operator==(const LifecyclePolicy&) const = default;
};
struct SetLifecyclePolicy {
    LifecyclePolicy policy;
};
struct SetSourceActive {
    bool active;
};
struct SetStreamingEstablished {
    bool established;
};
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
    // Optional attempt guard for delayed UI gestures.
    std::optional<PlaybackToken> expected_token = std::nullopt;
};
// An ingress fence acknowledges preceding messages, not unfinished I/O.
struct Synchronize {
    std::uint64_t id;
};
// Commands carry locators, not caller-assigned occurrence identities.
struct InsertMedia {
    // nullopt appends at execution time.
    std::optional<std::size_t> position;
    Location location;
};
struct InsertDirectory {
    std::optional<std::size_t> position;
    std::filesystem::path path;
    bool recursive = false;
};
struct RemoveEntry {
    ItemId id;
};
struct MoveEntry {
    ItemId id;
    std::size_t position;
};
struct ConfigureMedia {
    ItemId id;
    Location location;
};
struct ConfigureDirectory {
    ItemId id;
    std::filesystem::path path;
    std::optional<bool> recursive = std::nullopt;
};
// Explicit, already-resolved edit. Supersedes any pending asynchronous scan.
struct RefreshDirectory {
    ItemId id;
    std::vector<std::filesystem::path> paths;
};
struct RequestDirectoryScan {
    ItemId id;
    // Omitted: reuse configured recursion. Supplied: update configuration and scan.
    std::optional<bool> recursive;
};
struct RequestMetadataProbe {
    ItemId id;
};
struct UpdateMetadata {
    ItemId id;
    Metadata metadata;
};
using EditCommand =
    std::variant<InsertMedia, InsertDirectory, RemoveEntry, MoveEntry, ConfigureMedia,
                 ConfigureDirectory, RefreshDirectory, UpdateMetadata>;
using Command = std::variant<Start, Stop, Next, Previous, Select, Pause, Resume, Seek, EditCommand,
                             SetPlaybackPolicy, SetLifecyclePolicy, SetSourceActive,
                             SetStreamingEstablished, RequestDirectoryScan, RequestMetadataProbe,
                             SetRefreshPolicy, SetPlayerOptions, Synchronize>;

struct ControllerSnapshot {
    Snapshot playlist;
    // Sequential numbering follows configuration; shuffled numbering follows traversal.
    std::vector<ItemId> order;
    std::optional<ItemId> current;
    std::optional<PlaybackToken> token;
    SessionState session;
    PlayerStatus player;
    std::string error;
    std::string edit_error;
    ItemId identity_high_water_mark;
    PlaybackPolicy policy;
    std::size_t completed_items;
    // Last observed failure for surviving occurrences; not an availability guarantee.
    std::map<ItemId, std::string> failed_items;
    std::string policy_error;
    LifecyclePolicy lifecycle;
    bool source_active;
    bool streaming_established;
    bool waiting_for_stream;
    bool paused_by_visibility;
    bool waiting_for_discovery;
    std::map<ItemId, std::uint64_t> pending_discovery;
    std::map<ItemId, std::string> discovery_errors;
    PlaybackTiming timing;
    RefreshPolicy refresh_policy;
    std::vector<ItemId> staged_directory_refreshes;
    PlayerOptions player_options;
    std::uint64_t completed_fence = 0;
    UnverifiedEndPolicy unverified_end_policy = UnverifiedEndPolicy::reject;
    // Subset of completed_items; never includes rejected ends, skips or failures.
    std::size_t unverified_completed_items = 0;
    // Advances on committed user configuration changes and changed nonautomatic scans.
    // Not persisted; hosts may coalesce save requests independently of playback updates.
    std::uint64_t configuration_revision = 0;
    // Last terminal fact, retained across later publications and sessions; not persisted.
    std::optional<SessionCompleted> last_completion;
};

// One owner thread drains messages and reads state. Any producer may post commands.
// The backend sink only enqueues; no backend operation runs under the ingress lock.
// The owner must stop producers before destroying the controller.
class PlaybackController final {
  public:
    PlaybackController(Snapshot playlist, std::unique_ptr<Player> player,
                       PlayerOptions options = {},
                       std::optional<ItemId> restored_high_water_mark = std::nullopt,
                       PlaybackPolicy policy = {}, LifecyclePolicy lifecycle = {},
                       std::unique_ptr<discovery::Discovery> discovery = {},
                       RefreshPolicy refresh_policy = {},
                       std::optional<ItemId> restored_current = std::nullopt,
                       UnverifiedEndPolicy unverified_end_policy = UnverifiedEndPolicy::reject);
    ~PlaybackController();
    PlaybackController(const PlaybackController&) = delete;
    PlaybackController& operator=(const PlaybackController&) = delete;

    void post(Command command);
    // Process at most one message, including any queued backend event.
    [[nodiscard]] bool step();
    // Owner-thread blocking variant; cancellation takes precedence over queued work.
    [[nodiscard]] bool wait_step(std::stop_token stop);
    [[nodiscard]] ControllerSnapshot snapshot() const;

  private:
    using Message = std::variant<Command, PlayerEvent, discovery::Result>;
    [[nodiscard]] PlaybackTiming timing() const;
    void enqueue(Message message);
    void handle(const Command& command);
    void handle(const PlayerEvent& event);
    void handle(const discovery::Result& result);
    void sync_discovery(const Playlist* previous);
    void request_scan(const DirectoryEntry& directory, bool automatic = false);
    void request_manual_scan(const RequestDirectoryScan& request);
    void schedule_boundary_scans();
    void commit_boundary_scans(bool defer_empty_stop = false);
    void set_refresh_policy(RefreshPolicy policy);
    void request_probe(ItemId id);
    void submit_discovery(ItemId id, std::variant<discovery::Scan, discovery::Probe> operation,
                          bool automatic = false);
    void cancel_discovery(ItemId id);
    void handle_edit(const EditCommand& command);
    void replace_playlist(Playlist playlist, bool defer_empty_stop = false);
    void commit_configuration_edit(Playlist playlist);
    void load(ItemId id);
    void stop(SessionState state);
    enum class AdvanceReason { manual, eof, unverified_end };
    void advance(AdvanceReason reason);
    void fail(std::string error);
    void handle_failure(std::string error);
    void complete(CompletionReason reason);
    void begin_manual_navigation();
    void reset_session();
    void set_policy(PlaybackPolicy policy);
    void start_session();
    void start_from_selection();
    void reactivate_session();
    void set_lifecycle_policy(LifecyclePolicy policy);
    void apply_inactive_policy();
    void release_visibility_pause();
    void set_source_active(bool active);
    void reevaluate_activation();
    [[nodiscard]] bool has_pending_scan() const;
    void cancel_automatic_intent();
    [[nodiscard]] std::optional<ItemId> next_failure_candidate();

    Snapshot playlist_;
    std::unique_ptr<Player> player_;
    PlayerOptions options_;
    unsigned loaded_speed_percent_ = 100;
    std::uint64_t completed_fence_ = 0;
    PlaybackPolicy policy_;
    LifecyclePolicy lifecycle_;
    RefreshPolicy refresh_policy_;
    bool source_active_ = false;
    bool streaming_established_ = false;
    // First automatic start is separate from reactivation of an existing session.
    // Manual transport cancels the current pending start, not the next visibility edge.
    bool initial_start_available_ = true;
    bool activation_pending_ = false;
    bool paused_by_visibility_ = false;
    // Local pause intent for replacement loads; never suppresses a visibility edge.
    bool transport_pause_ = false;
    PlaybackOrder order_;
    ItemIdAllocator allocator_;
    std::vector<ItemId> ids_;
    PlaybackToken last_token_ = 0;
    std::optional<PlaybackToken> token_;
    SessionState session_ = SessionState::idle;
    PlayerStatus status_;
    // Metadata fallback for the loaded occurrence, even after its removal.
    std::optional<Milliseconds> loaded_duration_;
    std::string error_;
    std::string edit_error_;
    std::string policy_error_;
    std::size_t completed_items_ = 0;
    std::size_t unverified_completed_items_ = 0;
    std::uint64_t configuration_revision_ = 0;
    std::optional<SessionCompleted> last_completion_;
    const UnverifiedEndPolicy unverified_end_policy_;
    std::map<ItemId, std::string> failed_items_;
    // Frozen candidate set for one consecutive failure episode. New discoveries
    // cannot extend it; accepted completion or manual navigation resets it.
    std::optional<std::unordered_set<ItemId>> failure_candidates_;
    std::unique_ptr<discovery::Discovery> discovery_;
    std::uint64_t discovery_generation_ = 0;
    std::map<ItemId, std::uint64_t> pending_discovery_;
    std::map<ItemId, std::string> discovery_errors_;
    // Automatic scans are prefetched during playback and committed at a boundary.
    std::unordered_set<ItemId> automatic_scans_;
    std::map<ItemId, std::vector<std::filesystem::path>> staged_scans_;
    std::mutex ingress_mutex_;
    std::condition_variable_any ingress_ready_;
    std::deque<Message> ingress_;
};

} // namespace playlist::playback
