// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "application/playback/playback_controller.hpp"

#include "core/playlist_editor.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace playlist::playback {

PlaybackController::PlaybackController(Snapshot playlist, std::unique_ptr<Player> player,
                                       PlayerOptions options,
                                       std::optional<ItemId> restored_high_water_mark,
                                       PlaybackPolicy policy, LifecyclePolicy lifecycle,
                                       std::unique_ptr<discovery::Discovery> discovery,
                                       RefreshPolicy refresh_policy,
                                       std::optional<ItemId> restored_current,
                                       UnverifiedEndPolicy unverified_end_policy)
    : playlist_(std::move(playlist)), player_(std::move(player)), options_(options),
      policy_(policy), lifecycle_(lifecycle), refresh_policy_(refresh_policy),
      unverified_end_policy_(unverified_end_policy), discovery_(std::move(discovery)) {
    if (!playlist_ || !player_ || options_.speed_percent == 0) {
        throw std::invalid_argument("Controller requires playlist, player and nonzero speed");
    }
    if (policy_.item_limit == 0) {
        throw std::invalid_argument("Playback item limit must be positive");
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
    order_.reset(ids_, policy_.shuffle);
    if (restored_current && !order_.select(*restored_current)) {
        throw std::invalid_argument("Restored current identity is not playable");
    }
    // Constructor failure must also quiesce callbacks before members unwind.
    try {
        if (discovery_) {
            discovery_->set_sink([this](discovery::Result result) { enqueue(std::move(result)); });
            sync_discovery(nullptr);
        }
        player_->set_event_sink([this](PlayerEvent event) { enqueue(std::move(event)); });
    } catch (...) {
        if (discovery_)
            discovery_->shutdown();
        throw;
    }
}

PlaybackController::~PlaybackController() {
    if (discovery_)
        discovery_->shutdown();
    player_->set_event_sink({});
    player_->stop();
}

void PlaybackController::enqueue(Message message) {
    {
        std::lock_guard lock(ingress_mutex_);
        ingress_.push_back(std::move(message));
    }
    ingress_ready_.notify_one();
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

bool PlaybackController::wait_step(std::stop_token stop) {
    std::optional<Message> message;
    {
        std::unique_lock lock(ingress_mutex_);
        if (!ingress_ready_.wait(lock, stop, [this] { return !ingress_.empty(); }) ||
            stop.stop_requested()) {
            return false;
        }
        message.emplace(std::move(ingress_.front()));
        ingress_.pop_front();
    }
    std::visit([this](const auto& value) { handle(value); }, *message);
    return true;
}

ControllerSnapshot PlaybackController::snapshot() const {
    std::vector<ItemId> staged;
    staged.reserve(staged_scans_.size());
    for (const auto& [id, paths] : staged_scans_)
        staged.push_back(id);
    return {playlist_,
            policy_.shuffle ? order_.sequence() : ids_,
            order_.current(),
            token_,
            session_,
            status_,
            error_,
            edit_error_,
            allocator_.high_water_mark(),
            policy_,
            completed_items_,
            failed_items_,
            policy_error_,
            lifecycle_,
            source_active_,
            streaming_established_,
            activation_pending_ && lifecycle_.require_streaming && !streaming_established_,
            paused_by_visibility_,
            activation_pending_ && session_ != SessionState::active && has_pending_scan(),
            pending_discovery_,
            discovery_errors_,
            timing(),
            refresh_policy_,
            std::move(staged),
            options_,
            completed_fence_,
            unverified_end_policy_,
            unverified_completed_items_,
            configuration_revision_,
            last_completion_};
}

PlaybackTiming PlaybackController::timing() const {
    using Duration = std::optional<Milliseconds>;
    std::vector<Duration> suffix, cycle;
    if (session_ == SessionState::active) {
        // Index once rather than repeatedly scanning the playlist for each ID.
        std::unordered_map<ItemId, Duration> durations;
        durations.reserve(ids_.size());
        const auto append = [&](const MediaItem& media) {
            durations.emplace(media.id, media.metadata.duration);
            if (policy_.loop)
                cycle.push_back(media.metadata.duration);
        };
        for (const auto& entry : playlist_->entries()) {
            if (const auto* media = std::get_if<MediaItem>(&entry))
                append(*media);
            else {
                for (const auto& child : std::get<DirectoryEntry>(entry).children)
                    append(child);
            }
        }
        const auto current = order_.current();
        const auto start = current ? order_.position_of(*current).value() + 1 : 0;
        const auto& sequence = order_.sequence();
        for (auto i = start; i < sequence.size(); ++i) {
            if (const auto found = durations.find(sequence[i]); found != durations.end())
                suffix.push_back(found->second);
        }
    }
    auto remaining = policy_.item_limit;
    if (remaining)
        *remaining = *remaining > completed_items_ ? *remaining - completed_items_ : 0;
    return calculate_timing({session_ == SessionState::active, session_ == SessionState::completed,
                             status_, loaded_duration_, loaded_speed_percent_, suffix, cycle,
                             policy_.loop, policy_.shuffle, remaining, options_.speed_percent});
}

void PlaybackController::replace_playlist(Playlist playlist, bool defer_empty_stop) {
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
    const auto previous = playlist_;
    if (token_ && order_.current()) {
        if (const auto index = next->index_of(*order_.current()))
            loaded_duration_ = next->at(*index)->metadata.duration;
    }
    playlist_ = std::move(next);
    ids_ = std::move(ids);
    order_ = std::move(order);
    // Only the last result for surviving occurrences is retained.
    std::erase_if(failed_items_,
                  [this](const auto& entry) { return !playlist_->index_of(entry.first); });
    if (failure_candidates_) {
        std::erase_if(*failure_candidates_, [this](ItemId id) { return !playlist_->index_of(id); });
    }
    sync_discovery(previous.get());
    if (ids_.empty() && session_ == SessionState::active && !defer_empty_stop) {
        stop(SessionState::stopped);
    }
}

// Within one source, a locator replacement always allocates a fresh ID.
// Compare the persistent hierarchy by identity, order and directory recursion,
// excluding metadata (which changes independently of configuration).
static bool same_configuration(const Playlist& a, const Playlist& b) {
    const auto& left = a.entries();
    const auto& right = b.entries();
    if (left.size() != right.size())
        return false;
    for (size_t i = 0; i < left.size(); ++i) {
        if (left[i].index() != right[i].index())
            return false;
        if (const auto* media = std::get_if<MediaItem>(&left[i])) {
            if (media->id != std::get<MediaItem>(right[i]).id)
                return false;
        } else {
            const auto& x = std::get<DirectoryEntry>(left[i]);
            const auto& y = std::get<DirectoryEntry>(right[i]);
            if (x.id != y.id || x.recursive != y.recursive ||
                x.children.size() != y.children.size())
                return false;
            for (size_t j = 0; j < x.children.size(); ++j) {
                if (x.children[j].id != y.children[j].id)
                    return false;
            }
        }
    }
    return true;
}

void PlaybackController::commit_configuration_edit(Playlist playlist) {
    const bool changed = !same_configuration(*playlist_, playlist);
    replace_playlist(std::move(playlist));
    if (changed)
        ++configuration_revision_;
}

void PlaybackController::handle_edit(const EditCommand& command) {
    try {
        if (const auto* configure = std::get_if<ConfigureDirectory>(&command)) {
            for (const auto& entry : playlist_->entries()) {
                const auto* directory = std::get_if<DirectoryEntry>(&entry);
                if (directory && directory->id == configure->id &&
                    directory->path == configure->path) {
                    request_manual_scan({configure->id, configure->recursive});
                    return;
                }
            }
        }
        auto next = std::visit(
            [this](const auto& action) -> Playlist {
                using T = std::decay_t<decltype(action)>;
                if constexpr (std::is_same_v<T, InsertMedia>) {
                    return edit::insert(*playlist_,
                                        action.position.value_or(playlist_->entries().size()),
                                        MediaItem{allocator_.allocate(), action.location, {}});
                } else if constexpr (std::is_same_v<T, InsertDirectory>) {
                    return edit::insert(
                        *playlist_, action.position.value_or(playlist_->entries().size()),
                        DirectoryEntry{allocator_.allocate(), action.path, {}, action.recursive});
                } else if constexpr (std::is_same_v<T, RemoveEntry>) {
                    return edit::remove(*playlist_, action.id);
                } else if constexpr (std::is_same_v<T, MoveEntry>) {
                    return edit::move(*playlist_, action.id, action.position);
                } else if constexpr (std::is_same_v<T, ConfigureMedia>) {
                    return edit::configure_media(*playlist_, action.id, allocator_.allocate(),
                                                 action.location);
                } else if constexpr (std::is_same_v<T, ConfigureDirectory>) {
                    return edit::configure_directory(*playlist_, action.id, allocator_.allocate(),
                                                     action.path, action.recursive);
                } else if constexpr (std::is_same_v<T, RefreshDirectory>) {
                    return edit::refresh_directory(*playlist_, action.id, action.paths,
                                                   [this] { return allocator_.allocate(); });
                } else {
                    return edit::update_metadata(*playlist_, action.id, action.metadata);
                }
            },
            command);
        // Retire pending/staged results before committing an explicit refresh.
        // Committing an empty playlist may stop the session and flush staged scans.
        if (const auto* refresh = std::get_if<RefreshDirectory>(&command))
            cancel_discovery(refresh->id);
        if (const auto* metadata = std::get_if<UpdateMetadata>(&command))
            cancel_discovery(metadata->id);
        commit_configuration_edit(std::move(next));
        edit_error_.clear();
        reevaluate_activation();
    } catch (const std::invalid_argument& error) {
        edit_error_ = error.what();
    } catch (const std::out_of_range& error) {
        edit_error_ = error.what();
    } catch (const std::overflow_error& error) {
        edit_error_ = error.what();
    }
}

void PlaybackController::cancel_discovery(ItemId id) {
    if (discovery_)
        discovery_->cancel(id);
    pending_discovery_.erase(id);
    automatic_scans_.erase(id);
    staged_scans_.erase(id);
    discovery_errors_.erase(id);
}

void PlaybackController::submit_discovery(ItemId id,
                                          std::variant<discovery::Scan, discovery::Probe> operation,
                                          bool automatic) {
    if (!discovery_)
        return;
    if (discovery_generation_ == std::numeric_limits<std::uint64_t>::max()) {
        cancel_discovery(id);
        discovery_errors_[id] = "Discovery generation exhausted";
        return;
    }
    staged_scans_.erase(id);
    automatic_scans_.erase(id);
    if (automatic)
        automatic_scans_.insert(id);
    const auto generation = ++discovery_generation_;
    pending_discovery_[id] = generation;
    discovery_errors_.erase(id);
    try {
        discovery_->submit({id, generation, std::move(operation)});
    } catch (const std::exception& e) {
        pending_discovery_.erase(id);
        automatic_scans_.erase(id);
        discovery_errors_[id] = e.what();
    }
}

void PlaybackController::request_scan(const DirectoryEntry& directory, bool automatic) {
    submit_discovery(directory.id, discovery::Scan{directory.path, directory.recursive}, automatic);
}

void PlaybackController::request_manual_scan(const RequestDirectoryScan& request) {
    for (const auto& entry : playlist_->entries()) {
        const auto* directory = std::get_if<DirectoryEntry>(&entry);
        if (!directory || directory->id != request.id)
            continue;
        // Copy the operation before replacing the snapshot that owns the directory.
        discovery::Scan scan{directory->path, request.recursive.value_or(directory->recursive)};
        if (scan.recursive != directory->recursive) {
            auto next = edit::set_directory_recursive(*playlist_, request.id, scan.recursive);
            cancel_discovery(request.id);
            commit_configuration_edit(std::move(next));
        }
        submit_discovery(request.id, std::move(scan));
        edit_error_.clear();
        reevaluate_activation();
        return;
    }
    edit_error_ = "Expected a directory entry";
}

void PlaybackController::schedule_boundary_scans() {
    if (!discovery_ || !refresh_policy_.on_track_change || failure_candidates_)
        return;
    for (const auto& entry : playlist_->entries()) {
        if (const auto* directory = std::get_if<DirectoryEntry>(&entry);
            directory && !pending_discovery_.contains(directory->id) &&
            !staged_scans_.contains(directory->id)) {
            request_scan(*directory, true);
        }
    }
}

void PlaybackController::commit_boundary_scans(bool defer_empty_stop) {
    if (staged_scans_.empty())
        return;
    // Commit one coherent revision, not one shuffle reconciliation per directory.
    auto scans = std::exchange(staged_scans_, {});
    auto next = *playlist_;
    bool changed = false;
    for (const auto& [id, paths] : scans) {
        try {
            next =
                edit::refresh_directory(next, id, paths, [this] { return allocator_.allocate(); });
            changed = true;
        } catch (const std::invalid_argument& e) {
            discovery_errors_[id] = e.what();
        } catch (const std::overflow_error& e) {
            discovery_errors_[id] = e.what();
        }
    }
    if (changed)
        replace_playlist(std::move(next), defer_empty_stop);
}

void PlaybackController::set_refresh_policy(RefreshPolicy policy) {
    if (refresh_policy_.on_track_change == policy.on_track_change)
        return;
    refresh_policy_ = policy;
    ++configuration_revision_;
    if (!policy.on_track_change) {
        const auto pending = automatic_scans_;
        for (const auto id : pending)
            cancel_discovery(id);
        staged_scans_.clear();
    } else if (session_ == SessionState::active) {
        schedule_boundary_scans();
    }
    reevaluate_activation();
}

void PlaybackController::request_probe(ItemId id) {
    if (const auto index = playlist_->index_of(id)) {
        const auto& location = playlist_->at(*index)->location;
        if (std::holds_alternative<LocalFile>(location))
            submit_discovery(id, discovery::Probe{location});
    }
}

void PlaybackController::sync_discovery(const Playlist* previous) {
    if (!discovery_)
        return;
    const auto collect = [](const Playlist& playlist) {
        std::unordered_set<ItemId> ids;
        for (const auto& entry : playlist.entries()) {
            if (const auto* directory = std::get_if<DirectoryEntry>(&entry)) {
                ids.insert(directory->id);
                for (const auto& child : directory->children)
                    ids.insert(child.id);
            } else
                ids.insert(std::get<MediaItem>(entry).id);
        }
        return ids;
    };
    const auto old_ids = previous ? collect(*previous) : std::unordered_set<ItemId>{};
    const auto new_ids = collect(*playlist_);
    for (const auto id : old_ids)
        if (!new_ids.contains(id))
            cancel_discovery(id);
    // Schedule only new identities, never on a metadata-only revision.
    for (const auto& entry : playlist_->entries()) {
        if (const auto* directory = std::get_if<DirectoryEntry>(&entry);
            directory && !old_ids.contains(directory->id))
            request_scan(*directory);
    }
    for (const auto id : ids_) {
        if (!old_ids.contains(id))
            request_probe(id);
    }
}

void PlaybackController::handle(const discovery::Result& result) {
    const auto pending = pending_discovery_.find(result.id);
    if (pending == pending_discovery_.end() || pending->second != result.generation)
        return;
    pending_discovery_.erase(pending);
    const bool automatic = automatic_scans_.erase(result.id) != 0;
    if (const auto* failure = std::get_if<discovery::Failure>(&result.outcome)) {
        discovery_errors_[result.id] = failure->message;
        reevaluate_activation();
        return;
    }
    if (const auto* paths = std::get_if<std::vector<std::filesystem::path>>(&result.outcome)) {
        if (automatic && session_ == SessionState::active) {
            staged_scans_.insert_or_assign(result.id, *paths);
            return;
        }
        try {
            auto next = edit::refresh_directory(*playlist_, result.id, *paths,
                                                [this] { return allocator_.allocate(); });
            if (automatic)
                replace_playlist(std::move(next));
            else
                commit_configuration_edit(std::move(next));
        } catch (const std::exception& e) {
            discovery_errors_[result.id] = e.what();
        }
    } else if (const auto* incoming = std::get_if<Metadata>(&result.outcome)) {
        if (const auto index = playlist_->index_of(result.id)) {
            // Playback or explicit tags already present take precedence over a delayed probe.
            auto metadata = playlist_->at(*index)->metadata;
            if (metadata.title.empty())
                metadata.title = incoming->title;
            if (metadata.artist.empty())
                metadata.artist = incoming->artist;
            if (metadata.license.empty())
                metadata.license = incoming->license;
            if (metadata.copyright.empty())
                metadata.copyright = incoming->copyright;
            if (!metadata.duration)
                metadata.duration = incoming->duration;
            replace_playlist(edit::update_metadata(*playlist_, result.id, std::move(metadata)));
        }
    }
    reevaluate_activation();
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
    loaded_duration_ = playlist_->at(*index)->metadata.duration;
    error_.clear();
    loaded_speed_percent_ = options_.speed_percent;
    player_->load({*token_, playlist_->at(*index)->location, options_});
    // EOF or failure may already have been queued when deactivation paused us.
    // Any replacement load must inherit the outstanding pause intent.
    if (paused_by_visibility_ || transport_pause_) {
        player_->pause();
    }
    schedule_boundary_scans();
}

void PlaybackController::stop(SessionState state) {
    cancel_automatic_intent();
    // Invalidate before calling the backend: stop may synchronously emit events.
    token_.reset();
    failure_candidates_.reset();
    session_ = state;
    status_ = {};
    status_.state = PlayerState::stopped;
    error_.clear();
    player_->stop();
    commit_boundary_scans();
}

void PlaybackController::reset_session() {
    completed_items_ = 0;
    unverified_completed_items_ = 0;
    failure_candidates_.reset();
}

void PlaybackController::begin_manual_navigation() {
    cancel_automatic_intent();
    // An explicit successful navigation is a new failure-recovery boundary.
    if (session_ != SessionState::active) {
        reset_session();
    } else {
        failure_candidates_.reset();
    }
}

void PlaybackController::set_policy(PlaybackPolicy policy) {
    if (policy.item_limit == 0) {
        policy_error_ = "Playback item limit must be positive";
        return;
    }
    if (policy.shuffle != policy_.shuffle) {
        auto order = order_;
        order.set_shuffle(policy.shuffle);
        order_ = std::move(order);
    }
    if (policy_ != policy)
        ++configuration_revision_;
    policy_ = policy;
    policy_error_.clear();
}

void PlaybackController::complete(CompletionReason reason) {
    // Only advance after an accepted end calls this, while the final token is live.
    last_completion_ = SessionCompleted{token_.value(),   reason,
                                        completed_items_, unverified_completed_items_,
                                        source_active_,   streaming_established_};
    cancel_automatic_intent();
    token_.reset();
    failure_candidates_.reset();
    session_ = SessionState::completed;
    status_.seekable = false;
    commit_boundary_scans();
}

void PlaybackController::advance(AdvanceReason reason) {
    const bool completed = reason != AdvanceReason::manual;
    if (completed) {
        // Unverified ends reach this path only under explicit integration policy.
        // Readiness alone is not success: a decoder may fail just after opening.
        if (const auto id = order_.current()) {
            failed_items_.erase(*id);
        }
        failure_candidates_.reset();
        if (completed_items_ != std::numeric_limits<std::size_t>::max()) {
            ++completed_items_;
            if (reason == AdvanceReason::unverified_end)
                ++unverified_completed_items_;
        }
        if (policy_.item_limit && completed_items_ >= *policy_.item_limit) {
            complete(CompletionReason::item_limit);
            return;
        }
    }
    commit_boundary_scans(true);
    auto id = order_.next();
    if (!id && policy_.loop && !ids_.empty()) {
        // A loop starts a fresh traversal, not a fresh counted session.
        order_.reset(ids_, policy_.shuffle);
        id = order_.next();
    }
    if (id) {
        load(*id);
    } else if (completed) {
        complete(CompletionReason::traversal_exhausted);
    } else {
        stop(SessionState::stopped);
    }
}

std::optional<ItemId> PlaybackController::next_failure_candidate() {
    if (failure_candidates_->empty()) {
        return std::nullopt;
    }
    // Inspect the sequence without committing excluded identities as history.
    // select() promotes an eligible pending item to the committed frontier.
    const auto find_next = [this]() -> std::optional<ItemId> {
        const auto current = order_.current();
        const auto start = current ? order_.position_of(*current).value() + 1 : 0;
        const auto& sequence = order_.sequence();
        for (auto i = start; i < sequence.size(); ++i) {
            const auto id = sequence[i];
            if (failure_candidates_->contains(id) && order_.select(id)) {
                return id;
            }
        }
        return std::nullopt;
    };
    if (const auto next = find_next()) {
        return next;
    }
    if (policy_.loop) {
        order_.reset(ids_, policy_.shuffle);
        return find_next();
    }
    return std::nullopt;
}

void PlaybackController::handle_failure(std::string error) {
    const auto current = order_.current();
    if (current && playlist_->index_of(*current)) {
        failed_items_.insert_or_assign(*current, error);
    }
    if (!failure_candidates_) {
        failure_candidates_.emplace(ids_.begin(), ids_.end());
    }
    if (current) {
        failure_candidates_->erase(*current);
    }
    // Retire the token before advancing; a backend may send both an error
    // diagnostic and a terminal StateChanged for the same attempt.
    token_.reset();
    if (const auto next = next_failure_candidate()) {
        load(*next);
    } else {
        fail(std::move(error));
    }
}

void PlaybackController::fail(std::string error) {
    cancel_automatic_intent();
    token_.reset();
    failure_candidates_.reset();
    session_ = SessionState::failed;
    status_.state = PlayerState::failed;
    status_.seekable = false;
    error_ = std::move(error);
    player_->stop();
    commit_boundary_scans();
}

void PlaybackController::cancel_automatic_intent() {
    initial_start_available_ = false;
    activation_pending_ = false;
    paused_by_visibility_ = false;
    transport_pause_ = false;
}

void PlaybackController::start_from_selection() {
    // Initial/manual starts retain the saved selection for non-first policies.
    // Next is meaningful only on a real reactivation, not a fresh start.
    const auto current = order_.current();
    if (reactivates(lifecycle_.visibility) &&
        lifecycle_.reactivation != ReactivationBehavior::first_item && current &&
        playlist_->index_of(*current)) {
        load(*current);
        return;
    }
    order_.reset(ids_, policy_.shuffle);
    if (const auto id = order_.next()) {
        load(*id);
    } else {
        stop(SessionState::stopped);
    }
}

void PlaybackController::start_session() {
    if (session_ == SessionState::active)
        return;
    reset_session();
    start_from_selection();
}

void PlaybackController::release_visibility_pause() {
    if (paused_by_visibility_ && token_) {
        paused_by_visibility_ = false;
        player_->resume();
    }
}

void PlaybackController::reactivate_session() {
    if (lifecycle_.reactivation == ReactivationBehavior::resume_item &&
        (paused_by_visibility_ || transport_pause_) && token_) {
        // Unpause the exact same attempt: position, history and counters survive.
        paused_by_visibility_ = false;
        transport_pause_ = false;
        player_->resume();
        return;
    }
    paused_by_visibility_ = false;
    transport_pause_ = false;
    if (session_ != SessionState::active)
        reset_session();
    else
        failure_candidates_.reset();

    // Non-resume actions are navigation boundaries. A still-active session
    // retains completion accounting; a stopped/terminal one starts anew.
    // Reconcile discovery before deciding whether Next has a valid checkpoint.
    commit_boundary_scans(true);
    const auto current = order_.current();
    if (lifecycle_.reactivation == ReactivationBehavior::next_item && current &&
        playlist_->index_of(*current)) {
        advance(AdvanceReason::manual);
    } else {
        start_from_selection();
    }
}

bool PlaybackController::has_pending_scan() const {
    for (const auto& entry : playlist_->entries()) {
        if (const auto* directory = std::get_if<DirectoryEntry>(&entry);
            directory && pending_discovery_.contains(directory->id))
            return true;
    }
    return false;
}

void PlaybackController::reevaluate_activation() {
    if (!source_active_ || !activation_pending_ ||
        (lifecycle_.require_streaming && !streaming_established_)) {
        return;
    }
    if (session_ != SessionState::active && has_pending_scan())
        return;
    activation_pending_ = false;
    const bool initial = initial_start_available_;
    // An empty newly-created source has not used its initial start. A later
    // activation can start it after configuration, without autoplaying on edits.
    if (initial && ids_.empty())
        return;
    initial_start_available_ = false;
    if (initial)
        start_session();
    else
        reactivate_session();
}

void PlaybackController::apply_inactive_policy() {
    switch (lifecycle_.visibility) {
    case VisibilityBehavior::continue_playback:
        // Release only an automatic pause, without starting a stopped decoder.
        release_visibility_pause();
        break;
    case VisibilityBehavior::pause_and_reactivate:
        if (session_ == SessionState::active && token_ && !paused_by_visibility_ &&
            !transport_pause_) {
            paused_by_visibility_ = true;
            player_->pause();
        }
        break;
    case VisibilityBehavior::stop_and_reactivate:
    case VisibilityBehavior::stop_when_inactive:
        if (session_ == SessionState::active)
            stop(SessionState::stopped);
        break;
    }
}

void PlaybackController::set_lifecycle_policy(LifecyclePolicy policy) {
    if (lifecycle_ == policy)
        return;
    const bool visibility_changed = lifecycle_.visibility != policy.visibility;
    lifecycle_ = policy;
    ++configuration_revision_;
    if (visibility_changed) {
        if (!source_active_) {
            apply_inactive_policy();
        } else if (!reactivates(lifecycle_.visibility)) {
            // Cancel a gated reactivation when its visibility policy is removed.
            // Initial activation remains independent of the visibility policy.
            activation_pending_ = activation_pending_ && initial_start_available_;
            if (lifecycle_.visibility == VisibilityBehavior::continue_playback) {
                release_visibility_pause();
            } else if (paused_by_visibility_) {
                // Stop-only has no automatic resume. Keep a gated pause as a
                // manual hold while active; the next inactive edge will stop it.
                paused_by_visibility_ = false;
                transport_pause_ = true;
            }
        }
    }
    // Reactivation selection and gate edits affect an outstanding intent now,
    // never require another visibility cycle and never invent a new start.
    reevaluate_activation();
}

void PlaybackController::set_source_active(bool active) {
    if (source_active_ == active)
        return;
    source_active_ = active;
    if (active) {
        // Derive eligibility from the current policy on each real activation,
        // independent of how the preceding session stopped or paused.
        activation_pending_ = initial_start_available_ || reactivates(lifecycle_.visibility);
        reevaluate_activation();
        return;
    }
    activation_pending_ = false;
    apply_inactive_policy();
}

void PlaybackController::handle(const Command& command) {
    std::visit(
        [this](const auto& action) {
            using T = std::decay_t<decltype(action)>;
            if constexpr (std::is_same_v<T, EditCommand>) {
                handle_edit(action);
            } else if constexpr (std::is_same_v<T, RequestDirectoryScan>) {
                request_manual_scan(action);
            } else if constexpr (std::is_same_v<T, RequestMetadataProbe>) {
                request_probe(action.id);
            } else if constexpr (std::is_same_v<T, SetPlaybackPolicy>) {
                set_policy(action.policy);
            } else if constexpr (std::is_same_v<T, Synchronize>) {
                completed_fence_ = std::max(completed_fence_, action.id);
            } else if constexpr (std::is_same_v<T, SetPlayerOptions>) {
                if (action.options.speed_percent == 0) {
                    policy_error_ = "Playback speed must be positive";
                } else {
                    if (options_ != action.options)
                        ++configuration_revision_;
                    options_ = action.options;
                    policy_error_.clear();
                }
            } else if constexpr (std::is_same_v<T, SetRefreshPolicy>) {
                set_refresh_policy(action.policy);
            } else if constexpr (std::is_same_v<T, SetLifecyclePolicy>) {
                set_lifecycle_policy(action.policy);
            } else if constexpr (std::is_same_v<T, SetSourceActive>) {
                set_source_active(action.active);
            } else if constexpr (std::is_same_v<T, SetStreamingEstablished>) {
                streaming_established_ = action.established;
                reevaluate_activation();
            } else if constexpr (std::is_same_v<T, Start>) {
                if (session_ != SessionState::active) {
                    cancel_automatic_intent();
                    start_session();
                }
            } else if constexpr (std::is_same_v<T, Stop>) {
                stop(SessionState::stopped);
            } else if constexpr (std::is_same_v<T, Next>) {
                begin_manual_navigation();
                advance(AdvanceReason::manual);
            } else if constexpr (std::is_same_v<T, Previous>) {
                // No navigation boundary if there is no previous surviving occurrence.
                if (!staged_scans_.empty()) {
                    auto order = order_;
                    if (!order.previous())
                        return;
                    commit_boundary_scans();
                }
                if (const auto id = order_.previous()) {
                    begin_manual_navigation();
                    load(*id);
                }
            } else if constexpr (std::is_same_v<T, Select>) {
                if (!playlist_->index_of(action.id))
                    return;
                commit_boundary_scans();
                if (order_.jump(action.id)) {
                    begin_manual_navigation();
                    load(action.id);
                }
            } else if constexpr (std::is_same_v<T, Pause>) {
                if (token_) {
                    cancel_automatic_intent();
                    transport_pause_ = true;
                    player_->pause();
                }
            } else if constexpr (std::is_same_v<T, Resume>) {
                if (token_) {
                    cancel_automatic_intent();
                    player_->resume();
                }
            } else if constexpr (std::is_same_v<T, Seek>) {
                if (token_ && (!action.expected_token || action.expected_token == token_)) {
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
            advance(AdvanceReason::eof);
            break;
        case PlayerState::ended_unverified:
            if (unverified_end_policy_ == UnverifiedEndPolicy::accept)
                advance(AdvanceReason::unverified_end);
            else
                handle_failure("Playback ended without a distinguishable EOF/error reason");
            break;
        case PlayerState::failed:
            handle_failure("Playback failed");
            break;
        case PlayerState::stopped:
            cancel_automatic_intent();
            token_.reset();
            failure_candidates_.reset();
            session_ = SessionState::stopped;
            commit_boundary_scans();
            break;
        default:
            break;
        }
    } else if (const auto* failure = std::get_if<PlaybackFailed>(&event.data)) {
        handle_failure(failure->message);
    } else if (const auto* discovered = std::get_if<MetadataDiscovered>(&event.data)) {
        const auto id = order_.current();
        const auto index = id ? playlist_->index_of(*id) : std::nullopt;
        // The decoder may still be playing an occurrence removed from the list.
        // Retain its duration for timing, without resurrecting its metadata.
        if (discovered->metadata.duration)
            loaded_duration_ = discovered->metadata.duration;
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
