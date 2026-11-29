// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "core/playlist.hpp"
#include <cstdint>
#include <functional>

namespace playlist::discovery {
struct Scan {
    std::filesystem::path path;
    bool recursive = false;
};
struct Probe {
    Location location;
};
struct Request {
    ItemId id;
    std::uint64_t generation;
    std::variant<Scan, Probe> operation;
};
struct Failure {
    std::string message;
};
struct Deferred {};
using Outcome = std::variant<std::vector<std::filesystem::path>, Metadata, Failure, Deferred>;
struct Result {
    ItemId id;
    std::uint64_t generation;
    Outcome outcome;
};
using Sink = std::function<void(Result)>;

// Owner-thread submissions; results may arrive synchronously or on worker threads.
// A replacement request supersedes queued work for the same ID. Cancel need not
// interrupt running I/O. Shutdown discards queued work and quiesces callbacks.
class Discovery {
  public:
    virtual ~Discovery() = default;
    virtual void set_sink(Sink sink) = 0;
    virtual void submit(Request request) = 0;
    virtual void cancel(ItemId id) = 0;
    virtual void shutdown() noexcept = 0;
};
} // namespace playlist::discovery
