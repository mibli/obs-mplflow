#pragma once

#include "application/playback/runtime_access.hpp"
#include <map>
#include <obs.h>

namespace playlist::obs {

// Source-type infrastructure, not playback state. OBS owns one registry handle
// through source_info.type_data. The GUI holds another. Entries are non-owning;
// a source unregisters and detaches its access before destroying its runtime.
class EditorRegistry final {
  public:
    using Access = std::shared_ptr<playback::RuntimeAccess>;

    void add(obs_source_t* source, const Access& access) {
        std::lock_guard lock(mutex_);
        // Serialize the initial frontend fact with subsequent broadcasts.
        if (streaming_)
            (void)access->post(playback::SetStreamingEstablished{true});
        entries_.insert_or_assign(source, Entry{access});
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
                if (revision != entry.requested_revision) {
                    entry.requested_revision = revision;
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
    };
    mutable std::mutex mutex_;
    std::map<obs_source_t*, Entry> entries_;
    bool streaming_ = false;
};

} // namespace playlist::obs
