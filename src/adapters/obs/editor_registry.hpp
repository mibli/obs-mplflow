// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "adapters/obs/completion_action.hpp"
#include "application/playback/runtime_access.hpp"
#include <algorithm>
#include <map>
#include <obs.h>
#include <set>

namespace playlist::obs {

// Source-type infrastructure, not playback state. OBS owns one registry handle
// through source_info.type_data. The GUI holds another. Entries are non-owning;
// a source unregisters and detaches its access before destroying its runtime.
class EditorRegistry final {
  public:
    using Access = std::shared_ptr<playback::RuntimeAccess>;

    struct CompletionNotice {
        Access access;
        CompletionAction action;
        playback::SessionCompleted event;
    };

    void add(obs_source_t* source, const Access& access, CompletionAction action = {}) {
        std::lock_guard lock(mutex_);
        // Serialize the initial frontend fact with subsequent broadcasts.
        if (streaming_)
            (void)access->post(playback::SetStreamingEstablished{true});
        entries_.insert_or_assign(source, Entry{access, 0, std::move(action)});
    }

    void remove(obs_source_t* source) {
        std::lock_guard lock(mutex_);
        entries_.erase(source);
    }

    [[nodiscard]] Access find(obs_source_t* source) const {
        std::lock_guard lock(mutex_);
        const auto it = entries_.find(source);
        return it == entries_.end() ? nullptr : it->second.access.lock();
    }

    [[nodiscard]] CompletionAction completion_action(obs_source_t* source) const {
        std::lock_guard lock(mutex_);
        const auto it = entries_.find(source);
        return it == entries_.end() ? CompletionAction{} : it->second.action;
    }

    [[nodiscard]] std::optional<CompletionAction> completion_action(const Access& access) const {
        std::lock_guard lock(mutex_);
        for (const auto& [source, entry] : entries_)
            if (entry.access.lock() == access)
                return entry.action;
        return std::nullopt;
    }

    // GUI edits never retain a source ref or touch the controller. Changing a
    // rule cancels an already queued automatic action, not the public event.
    [[nodiscard]] bool set_completion_action(const Access& access, CompletionAction action) {
        std::lock_guard lock(mutex_);
        if (!action.enabled())
            action = {};
        for (auto& [source, entry] : entries_) {
            if (entry.access.lock() != access || !access->connected())
                continue;
            if (entry.action != action) {
                entry.action = std::move(action);
                discard(entry);
                entry.action_dirty = true;
            }
            return true;
        }
        return false;
    }

    // Only a fully loaded collection is authoritative. Reconcile from its live
    // UUIDs, not names or possibly missed scene-list notifications. Clearing a
    // missing destination disables the entire rule and requests a project save.
    void reconcile_scenes(const std::set<std::string>& scene_ids) {
        std::lock_guard lock(mutex_);
        if (!automation_ready_)
            return;
        for (auto& [source, entry] : entries_) {
            if (entry.action == CompletionAction{})
                continue;
            if (!entry.action.enabled() || !scene_ids.contains(entry.action.target_scene)) {
                entry.action = {};
                discard(entry);
                entry.action_dirty = true;
            }
        }
    }

    // Source tick produces events; only the latest still-current completion
    // can trigger an action. Unlike the public signal, this is a coalesced
    // mailbox, not a historical event stream. No unbounded queue without GUI.
    void publish_completion(obs_source_t* source, const playback::SessionCompleted& event) {
        std::lock_guard lock(mutex_);
        if (const auto it = entries_.find(source); it != entries_.end()) {
            auto& entry = it->second;
            if (event.final_token <= entry.observed_completion)
                return;
            entry.observed_completion = event.final_token;
            if (automation_ready_ && entry.action.enabled())
                entry.pending = event;
        }
    }

    [[nodiscard]] std::vector<CompletionNotice> take_completion_actions() {
        std::lock_guard lock(mutex_);
        std::vector<CompletionNotice> result;
        if (!automation_ready_)
            return result;
        for (auto& [source, entry] : entries_) {
            if (entry.pending) {
                if (auto access = entry.access.lock())
                    result.push_back({std::move(access), entry.action, *entry.pending});
                entry.pending.reset();
            }
        }
        return result;
    }

    void set_automation_ready(bool ready) {
        std::lock_guard lock(mutex_);
        if (automation_ready_ == ready)
            return;
        automation_ready_ = ready;
        for (auto& [source, entry] : entries_)
            discard(entry);
    }

    // A program scene change invalidates pending actions. Also reject an event
    // already committed by the runtime but not yet delivered by the source tick.
    void discard_completion_actions() {
        std::lock_guard lock(mutex_);
        for (auto& [source, entry] : entries_)
            discard(entry);
    }

    void set_streaming(bool streaming) {
        std::lock_guard lock(mutex_);
        streaming_ = streaming;
        for (const auto& [source, entry] : entries_) {
            if (const auto access = entry.access.lock())
                (void)access->post(playback::SetStreamingEstablished{streaming});
        }
    }

    // Called on the frontend thread. Coalesce all committed configuration
    // changes into one host save request; no serialization or host calls here.
    [[nodiscard]] bool take_save_request() {
        std::lock_guard lock(mutex_);
        bool dirty = false;
        for (auto& [source, entry] : entries_) {
            if (const auto access = entry.access.lock()) {
                const auto revision = access->snapshot()->state.configuration_revision;
                if (revision != entry.requested_revision || entry.action_dirty) {
                    entry.requested_revision = revision;
                    entry.action_dirty = false;
                    dirty = true;
                }
            }
        }
        return dirty;
    }

  private:
    struct Entry {
        std::weak_ptr<playback::RuntimeAccess> access;
        std::uint64_t requested_revision = 0;
        CompletionAction action;
        std::optional<playback::SessionCompleted> pending;
        playback::PlaybackToken observed_completion = 0;
        bool action_dirty = false;
    };

    static void discard(Entry& entry) {
        entry.pending.reset();
        if (const auto access = entry.access.lock()) {
            const auto completion = access->snapshot()->state.last_completion;
            if (completion)
                entry.observed_completion =
                    std::max(entry.observed_completion, completion->final_token);
        }
    }

    mutable std::mutex mutex_;
    std::map<obs_source_t*, Entry> entries_;
    bool streaming_ = false;
    bool automation_ready_ = false;
};

} // namespace playlist::obs
