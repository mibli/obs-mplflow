// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

namespace playlist::obs {
class EditorRegistry;
// GUI-thread only. Failure leaves the source usable via its serialized settings.
void install_frontend(std::shared_ptr<EditorRegistry> registry) noexcept;
void uninstall_frontend() noexcept;
} // namespace playlist::obs
