// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "application/discovery/discovery.hpp"
#include <memory>

namespace playlist::discovery {
using Execute = std::function<Outcome(const Request&)>;
// One worker per instance. The executor performs synchronous I/O outside locks.
[[nodiscard]] std::unique_ptr<Discovery> make_worker(Execute execute);
// Uses the filesystem adapter and, when built, the FFmpeg adapter.
[[nodiscard]] std::unique_ptr<Discovery> make_default_worker();
} // namespace playlist::discovery
