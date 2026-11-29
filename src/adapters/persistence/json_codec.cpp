// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/persistence/json_codec.hpp"

// Compile Boost.JSON once in this optional adapter; no Boost types escape it.
#include <boost/json/src.hpp>
#include <charconv>
#include <stdexcept>

namespace playlist::persistence::json {
namespace {
namespace bj = boost::json;
using namespace playback;

[[noreturn]] void invalid(const char* message) {
    throw std::invalid_argument(message);
}
const bj::object& object(const bj::value& value) {
    if (!value.is_object())
        invalid("Expected a JSON object");
    return value.as_object();
}
const bj::array& array(const bj::value& value) {
    if (!value.is_array())
        invalid("Expected a JSON array");
    return value.as_array();
}
const bj::value& field(const bj::value& value, const char* key) {
    const auto* found = object(value).if_contains(key);
    if (!found)
        throw std::invalid_argument(std::string("Missing field: ") + key);
    return *found;
}
std::string read_string(const bj::value& value) {
    if (!value.is_string())
        invalid("Expected a JSON string");
    return std::string(value.as_string().data(), value.as_string().size());
}
bool read_bool(const bj::value& value) {
    if (!value.is_bool())
        invalid("Expected a JSON boolean");
    return value.as_bool();
}
template <class T> T read_unsigned(std::string_view value) {
    T result{};
    if (value.empty())
        invalid("Empty unsigned integer");
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size())
        invalid("Invalid unsigned integer");
    return result;
}
template <class T> T read_number(const bj::value& value) {
    if (!value.is_int64() && !value.is_uint64())
        invalid("Expected a JSON integer");
    return read_unsigned<T>(bj::serialize(value));
}
ItemId read_id(const bj::value& value) {
    return read_unsigned<ItemId>(read_string(value));
}
std::filesystem::path read_path(const bj::value& value) {
    const auto text = read_string(value);
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
}
std::string path(const std::filesystem::path& value) {
    const auto text = value.u8string();
    return {text.begin(), text.end()};
}
const char* visibility_name(VisibilityBehavior value) {
    switch (value) {
    case VisibilityBehavior::continue_playback:
        return "continue";
    case VisibilityBehavior::pause_and_reactivate:
        return "pause";
    case VisibilityBehavior::stop_and_reactivate:
        return "stop";
    case VisibilityBehavior::stop_when_inactive:
        return "stop_only";
    }
    invalid("Invalid visibility policy");
}
VisibilityBehavior read_visibility(const bj::value& value) {
    const auto name = read_string(value);
    if (name == "continue")
        return VisibilityBehavior::continue_playback;
    if (name == "pause")
        return VisibilityBehavior::pause_and_reactivate;
    if (name == "stop")
        return VisibilityBehavior::stop_and_reactivate;
    if (name == "stop_only")
        return VisibilityBehavior::stop_when_inactive;
    invalid("Invalid visibility policy");
}
ReactivationBehavior read_reactivation(const bj::value& value) {
    const auto name = read_string(value);
    if (name == "first")
        return ReactivationBehavior::first_item;
    if (name == "current")
        return ReactivationBehavior::current_item;
    if (name == "next")
        return ReactivationBehavior::next_item;
    if (name == "resume")
        return ReactivationBehavior::resume_item;
    invalid("Invalid reactivation policy");
}
const char* reactivation_name(ReactivationBehavior value) {
    switch (value) {
    case ReactivationBehavior::first_item:
        return "first";
    case ReactivationBehavior::current_item:
        return "current";
    case ReactivationBehavior::next_item:
        return "next";
    case ReactivationBehavior::resume_item:
        return "resume";
    }
    invalid("Invalid reactivation policy");
}
bj::object media(const MediaItem& item) {
    bj::object result{{"id", std::to_string(item.id)}};
    if (const auto* local = std::get_if<LocalFile>(&item.location)) {
        result["type"] = "file";
        result["path"] = path(local->path);
    } else {
        result["type"] = "url";
        result["url"] = std::get<RemoteMedia>(item.location).url;
    }
    return result;
}
MediaItem read_media(const bj::value& value) {
    const auto id = read_id(field(value, "id"));
    const auto type = read_string(field(value, "type"));
    if (type == "file")
        return {id, LocalFile{read_path(field(value, "path"))}, {}};
    if (type == "url")
        return {id, RemoteMedia{read_string(field(value, "url"))}, {}};
    invalid("Invalid media type");
}
bj::object entry(const Entry& value) {
    if (const auto* item = std::get_if<MediaItem>(&value))
        return media(*item);
    const auto& directory = std::get<DirectoryEntry>(value);
    bj::array children;
    for (const auto& child : directory.children)
        children.emplace_back(media(child));
    return {{"id", std::to_string(directory.id)},
            {"type", "directory"},
            {"path", path(directory.path)},
            {"recursive", directory.recursive},
            {"children", std::move(children)}};
}
Entry read_entry(const bj::value& value) {
    if (read_string(field(value, "type")) != "directory")
        return read_media(value);
    DirectoryEntry directory{read_id(field(value, "id")),
                             read_path(field(value, "path")),
                             {},
                             read_bool(field(value, "recursive"))};
    for (const auto& child : array(field(value, "children")))
        directory.children.push_back(read_media(child));
    return directory;
}
// Parsing is strict UTF-8 JSON. Use the error-code overload to keep format
// errors distinct from allocation failures.
bj::value parse(std::string_view document) {
    boost::system::error_code error;
    auto result = bj::parse(bj::string_view(document.data(), document.size()), error);
    if (error)
        throw std::invalid_argument("Invalid JSON configuration: " + error.message());
    return result;
}
} // namespace

std::string serialize(const Configuration& configuration) {
    validate(configuration);
    bj::array entries;
    for (const auto& value : configuration.playlist->entries())
        entries.emplace_back(entry(value));
    const bj::object root{
        {"schema_version", schema_version},
        {"identity_high_water_mark", std::to_string(configuration.identity_high_water_mark)},
        {"last_item", configuration.last_item ? bj::value(std::to_string(*configuration.last_item))
                                              : bj::value{}},
        {"entries", std::move(entries)},
        {"playback", bj::object{{"shuffle", configuration.playback.shuffle},
                                {"loop", configuration.playback.loop},
                                {"item_limit",
                                 configuration.playback.item_limit
                                     ? bj::value(std::to_string(*configuration.playback.item_limit))
                                     : bj::value{}}}},
        {"lifecycle",
         bj::object{{"visibility", visibility_name(configuration.lifecycle.visibility)},
                    // Retain the schema-1 wire key to keep existing playlists readable.
                    {"restart", reactivation_name(configuration.lifecycle.reactivation)},
                    {"require_streaming", configuration.lifecycle.require_streaming}}},
        {"player", bj::object{{"hardware_decoding", configuration.player.hardware_decoding},
                              {"close_when_inactive", configuration.player.close_when_inactive},
                              {"speed_percent", configuration.player.speed_percent}}},
        {"refresh", bj::object{{"on_track_change", configuration.refresh.on_track_change}}}};
    auto document = bj::serialize(root);
    // POSIX filenames may contain arbitrary non-UTF-8 bytes. Reject them rather
    // than emitting a document that cannot be read back. No filesystem I/O.
    (void)parse(document);
    return document;
}

Configuration deserialize(std::string_view document) {
    const auto root = parse(document);
    if (read_number<unsigned>(field(root, "schema_version")) != schema_version)
        invalid("Unsupported configuration schema version");
    Configuration configuration;
    configuration.identity_high_water_mark = read_id(field(root, "identity_high_water_mark"));
    const auto& last = field(root, "last_item");
    if (!last.is_null())
        configuration.last_item = read_id(last);
    std::vector<Entry> values;
    for (const auto& value : array(field(root, "entries")))
        values.push_back(read_entry(value));
    configuration.playlist = std::make_shared<const Playlist>(std::move(values));
    const auto& playback = field(root, "playback");
    configuration.playback.shuffle = read_bool(field(playback, "shuffle"));
    configuration.playback.loop = read_bool(field(playback, "loop"));
    const auto& limit = field(playback, "item_limit");
    if (!limit.is_null())
        configuration.playback.item_limit = read_unsigned<std::size_t>(read_string(limit));
    const auto& lifecycle = field(root, "lifecycle");
    configuration.lifecycle = {read_visibility(field(lifecycle, "visibility")),
                               read_reactivation(field(lifecycle, "restart")),
                               read_bool(field(lifecycle, "require_streaming"))};
    const auto& player = field(root, "player");
    configuration.player = {read_bool(field(player, "hardware_decoding")),
                            read_bool(field(player, "close_when_inactive")),
                            read_number<unsigned>(field(player, "speed_percent"))};
    configuration.refresh.on_track_change =
        read_bool(field(field(root, "refresh"), "on_track_change"));
    validate(configuration);
    return configuration;
}
} // namespace playlist::persistence::json
