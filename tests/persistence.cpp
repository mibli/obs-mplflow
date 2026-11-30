// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "application/persistence/configuration.hpp"
#include "support/mock_player.hpp"
#include "support/test_paths.hpp"
#ifdef PLAYLIST_HAVE_JSON
#include "adapters/persistence/json_codec.hpp"
#endif
#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

using namespace playlist;
using namespace playlist::playback;
using namespace playlist::persistence;
using namespace std::chrono_literals;
using playlist::playback::testing::MockPlayer;
namespace {
void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}
template <class F> void rejects(F action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("Expected invalid configuration rejection");
}

Configuration example() {
    Metadata tags;
    tags.title = "Not persisted";
    tags.duration = 9s;
    return {std::make_shared<const Playlist>(std::vector<Entry>{
                MediaItem{1, LocalFile{test::absolute_path(u8"music/Żar.mp3")}, tags},
                DirectoryEntry{2,
                               test::absolute_path(u8"music/sub"),
                               {{3, LocalFile{test::absolute_path(u8"music/sub/a.mp3")}, tags},
                                {4, LocalFile{test::absolute_path(u8"music/sub/b.mp3")}, tags}},
                               true},
                MediaItem{5, RemoteMedia{"https://example.invalid/a?x=1&y=2"}, tags},
                MediaItem{6, LocalFile{test::absolute_path(u8"music/Żar.mp3")}, tags}}),
            100,
            {true, true, 2},
            {VisibilityBehavior::pause_and_reactivate, ReactivationBehavior::current_item, true},
            {true, true, 150},
            {true},
            4};
}
void drain(PlaybackController& controller) {
    for (int i = 0; i < 100; ++i)
        if (!controller.step())
            return;
    throw std::runtime_error("Controller did not drain");
}
class ManualDiscovery final : public discovery::Discovery {
  public:
    discovery::Sink sink;
    std::vector<discovery::Request> requests;
    void set_sink(discovery::Sink value) override {
        sink = std::move(value);
    }
    void submit(discovery::Request request) override {
        requests.push_back(std::move(request));
    }
    void cancel(ItemId) override {
    }
    void shutdown() noexcept override {
        sink = {};
    }
    void scan(std::vector<std::filesystem::path> paths) {
        const auto it = std::find_if(requests.begin(), requests.end(), [](const auto& request) {
            return std::holds_alternative<discovery::Scan>(request.operation);
        });
        if (it == requests.end())
            throw std::runtime_error("No scan requested");
        sink({it->id, it->generation, std::move(paths)});
    }
};
void sequential_checkpoint_order() {
    // Contract: restoring a later checkpoint does not change sequential numbering.
    auto cfg = example();
    cfg.playback.shuffle = false;
    const std::vector<ItemId> expected{1, 3, 4, 5, 6};
    for (const auto restart :
         {ReactivationBehavior::first_item, ReactivationBehavior::current_item}) {
        cfg.lifecycle.reactivation = restart;
        auto backend = std::make_unique<MockPlayer>();
        auto controller = restore(cfg, std::move(backend));
        const auto initial = controller->snapshot();
        check(initial.current == 4 && initial.order == expected && !initial.token,
              "Restore retains selection without rewriting sequential order");
        controller->post(Start{});
        drain(*controller);
        const auto state = controller->snapshot();
        check(state.current == (restart == ReactivationBehavior::first_item ? 1 : 4) &&
                  state.order == expected,
              "Restart policy selects intended occurrence without renumbering");
    }
}

void capture_and_restore() {
    // Contract: restore configuration and selection, never an old session or decoder.
    auto cfg = example();
    auto backend = std::make_unique<MockPlayer>();
    auto* player = backend.get();
    auto controller = restore(cfg, std::move(backend));
    auto initial = controller->snapshot();
    check(initial.session == SessionState::idle && !initial.token && !player->request(),
          "Restore is not playback");
    check(initial.current == 4 && initial.completed_items == 0 && !initial.source_active &&
              !initial.streaming_established,
          "Only selection restored");
    check(initial.playlist->at(0)->metadata.title.empty(), "Direct restore discards metadata");
    controller->post(Start{});
    drain(*controller);
    check(controller->snapshot().current == 4, "Current-item restart honors saved selection");
    player->ready(9s, true);
    player->advance(3s);
    drain(*controller);
    Metadata tags;
    tags.title = "New tags";
    tags.duration = 9s;
    player->discover_metadata(tags);
    drain(*controller);
    auto saved = capture(controller->snapshot());
    check(saved.last_item == 4 && saved.identity_high_water_mark == 100,
          "Checkpoint and allocator captured");
    check(saved.player.speed_percent == 150 && saved.player.hardware_decoding &&
              saved.player.close_when_inactive,
          "Decoder options captured");
    check(saved.playlist->at(2)->metadata.title.empty() &&
              !saved.playlist->at(2)->metadata.duration,
          "No metadata in checkpoint");
    check(controller->snapshot().playlist->at(2)->metadata.title == "New tags",
          "Capture leaves live snapshot unchanged");
    auto next = restore(saved, std::make_unique<MockPlayer>());
    next->post(EditCommand{InsertMedia{0, LocalFile{test::absolute_path(u8"new.mp3")}}});
    drain(*next);
    check(next->snapshot().playlist->at(0)->id == 101,
          "IDs continue beyond deleted historical identities");
    controller->post(EditCommand{RemoveEntry{2}});
    drain(*controller);
    check(!capture(controller->snapshot()).last_item,
          "Detached playing media is not a restorable checkpoint");
}
void refreshed_checkpoint() {
    // Contract: cached child identities survive only if the new scan finds them.
    for (bool survives : {true, false}) {
        auto cfg = example();
        cfg.playback.shuffle = false;
        cfg.refresh.on_track_change = false;
        auto backend = std::make_unique<MockPlayer>();
        auto* player = backend.get();
        auto work = std::make_unique<ManualDiscovery>();
        auto* discovery = work.get();
        auto controller = restore(cfg, std::move(backend), std::move(work));
        check(discovery->requests.size() == 5, "Initial directory and local probes scheduled");
        controller->post(SetStreamingEstablished{true});
        controller->post(SetSourceActive{true});
        drain(*controller);
        check(!player->request() && controller->snapshot().waiting_for_discovery,
              "Automatic activation waits for fresh scan");
        std::vector<std::filesystem::path> paths{test::absolute_path(u8"music/sub/a.mp3"),
                                                 test::absolute_path(u8"music/sub/new.mp3")};
        if (survives)
            paths.push_back(test::absolute_path(u8"music/sub/b.mp3"));
        discovery->scan(std::move(paths));
        drain(*controller);
        const auto state = controller->snapshot();
        check(state.current == (survives ? 4 : 1),
              "Surviving checkpoint resumes, missing checkpoint starts fresh");
        check(state.playlist->index_of(3).has_value(), "Existing child ID preserved");
        check(state.playlist->index_of(4).has_value() == survives, "Disappeared child removed");
        check(state.playlist->index_of(101).has_value(), "New child receives fresh ID");
    }
}
void validation() {
    // Contract: Configuration validation rejects impossible identity, checkpoint,
    // policy and locator values without performing filesystem I/O.
    auto cfg = example();
    validate(cfg);
    auto bad = cfg;
    bad.identity_high_water_mark = 5;
    rejects([&] { validate(bad); });
    bad = cfg;
    bad.last_item = 2;
    rejects([&] { validate(bad); });
    bad = cfg;
    bad.playback.item_limit = 0;
    rejects([&] { validate(bad); });
    bad = cfg;
    bad.player.speed_percent = 0;
    rejects([&] { validate(bad); });
    for (const auto* path : {"../music.mp3", "~/music.mp3", ""}) {
        bad = cfg;
        bad.last_item.reset();
        bad.playlist =
            std::make_shared<const Playlist>(std::vector<Entry>{MediaItem{1, LocalFile{path}, {}}});
        rejects([&] { validate(bad); });
    }
    bad = cfg;
    bad.last_item.reset();
    bad.playlist = std::make_shared<const Playlist>(
        std::vector<Entry>{MediaItem{1, LocalFile{test::absolute_path(u8"music/../a.mp3")}, {}}});
    validate(bad);
}
void native_path_validation() {
    // Contract: synthetic paths are native absolute paths. Validation is
    // lexical: it rejects relative locators without requiring media to exist.
    const auto root = test::absolute_path("music");
    const auto file = root / std::filesystem::path(u8"żar.mp3");
    check(root.is_absolute() && file.is_absolute() && file.parent_path() == root,
          "Portable fixture root and composed path are absolute");
    rejects([&] { (void)test::absolute_path(root); });
    auto cfg = example();
    cfg.last_item.reset();
    const auto set_path = [&](const std::filesystem::path& path) {
        cfg.playlist =
            std::make_shared<const Playlist>(std::vector<Entry>{MediaItem{1, LocalFile{path}, {}}});
    };
    set_path(file);
    validate(cfg);
#ifdef _WIN32
    // A drive-relative path and a root-relative path are not fully qualified.
    for (const auto* path : {"C:music/a.mp3", "/music/a.mp3"}) {
        set_path(path);
        rejects([&] { validate(cfg); });
    }
    const std::filesystem::path unc(u8"//server/share/music/\u017bar.mp3");
    set_path(unc);
    validate(cfg);
#ifdef PLAYLIST_HAVE_JSON
    const auto restored = json::deserialize(json::serialize(cfg));
    check(std::get<LocalFile>(restored.playlist->at(0)->location).path == unc,
          "UNC locator round trips without network access");
#endif
#endif
}
#ifdef PLAYLIST_HAVE_JSON
void roundtrip() {
    // Contract: JSON round trips stable identities, Unicode paths, policies and
    // directory caches, but excludes runtime metadata and preserves null options.
    auto cfg = example();
    cfg.identity_high_water_mark = std::numeric_limits<ItemId>::max();
    const auto text = json::serialize(cfg);
    const auto loaded = json::deserialize(text);
    check(json::serialize(loaded) == text, "Canonical round trip preserves all fields");
    check(loaded.identity_high_water_mark == cfg.identity_high_water_mark,
          "64-bit ID survives JSON");
    check(loaded.playlist->size() == 5 && loaded.last_item == 4,
          "Cached child identities and duplicate locators survive");
    check(std::get<LocalFile>(loaded.playlist->at(0)->location).path ==
              test::absolute_path(u8"music/Żar.mp3"),
          "Unicode path survives");
    check(loaded.playlist->at(0)->metadata.title.empty(), "Metadata excluded from JSON");
    check(std::get<RemoteMedia>(loaded.playlist->at(3)->location).url ==
                  "https://example.invalid/a?x=1&y=2" &&
              loaded.playlist->at(3)->id == 5,
          "URL query and occurrence identity survive without reinterpretation");
    check(std::get<DirectoryEntry>(loaded.playlist->entries()[1]).recursive,
          "Recursive configuration survives");
    check(loaded.playback.shuffle && loaded.playback.loop && loaded.playback.item_limit == 2 &&
              loaded.lifecycle.require_streaming && loaded.refresh.on_track_change &&
              loaded.player.speed_percent == 150,
          "All policy families survive");
    Configuration empty;
    empty.playlist = std::make_shared<const Playlist>();
    const auto restored = json::deserialize(json::serialize(empty));
    check(!restored.last_item && !restored.playback.item_limit && restored.playlist->size() == 0,
          "Empty state and null options roundtrip");
}
void lifecycle_policy_roundtrip() {
    // Contract: all independent lifecycle choices round-trip, including the
    // remembered disabled selector; OBS's speed advice does not constrain JSON.
    auto cfg = example();
    cfg.player.speed_percent = 400;
    for (const auto visibility :
         {VisibilityBehavior::stop_and_reactivate, VisibilityBehavior::pause_and_reactivate,
          VisibilityBehavior::continue_playback, VisibilityBehavior::stop_when_inactive}) {
        for (const auto behavior :
             {ReactivationBehavior::first_item, ReactivationBehavior::current_item,
              ReactivationBehavior::next_item, ReactivationBehavior::resume_item}) {
            cfg.lifecycle = {visibility, behavior, true};
            const auto loaded = json::deserialize(json::serialize(cfg));
            check(loaded.lifecycle == cfg.lifecycle && loaded.player.speed_percent == 400 &&
                      loaded.last_item == cfg.last_item,
                  "All choices, checkpoint and positive out-of-range speed are preserved");
        }
    }
}
void malformed() {
    // Contract: Reject malformed, unsupported-schema or invalid configurations
    // instead of interpreting them as a valid empty or partially restored playlist.
    const auto text = json::serialize(example());
    for (const auto* bad : {"", "{}", "null", "[]", "{bad"})
        rejects([&] { (void)json::deserialize(bad); });
    rejects([&] { (void)json::deserialize(text + "{}\n"); });
    rejects([&] { (void)json::deserialize(text + "\xff"); });
    auto change = [&](std::string_view from, std::string_view to) {
        auto bad = text;
        auto pos = bad.find(from);
        check(pos != std::string::npos, "Test mutation target exists");
        bad.replace(pos, from.size(), to);
        rejects([&] { (void)json::deserialize(bad); });
    };
    change("\"schema_version\":1", "\"schema_version\":2");
    change("\"last_item\":\"4\"", "\"last_item\":\"99\"");
    change("\"id\":\"6\"", "\"id\":\"1\"");
    change("\"id\":\"6\"", "\"id\":\"0\"");
    change("\"identity_high_water_mark\":\"100\"",
           "\"identity_high_water_mark\":\"18446744073709551616\"");
    change("\"speed_percent\":150", "\"speed_percent\":-1");
    change("\"item_limit\":\"2\"", "\"item_limit\":\"18446744073709551616\"");
    change("\"shuffle\":true", "\"shuffle\":1");
    change("\"visibility\":\"pause\"", "\"visibility\":\"unexpected\"");
    change("\"restart\":\"current\"", "\"restart\":\"unexpected\"");
}
#endif
} // namespace
int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {
        {"Sequential restored checkpoint preserves configured order", sequential_checkpoint_order},
        {"Capture and restore only configuration and selection", capture_and_restore},
        {"Fresh startup discovery validates cached checkpoint", refreshed_checkpoint},
        {"Configuration validation and absolute path policy", validation},
        {"Native absolute path semantics and synthetic fixtures", native_path_validation},
#ifdef PLAYLIST_HAVE_JSON
        {"Versioned JSON round trip and lossless 64-bit IDs", roundtrip},
        {"All lifecycle policy combinations and out-of-range speed round trip",
         lifecycle_policy_roundtrip},
        {"Invalid documents and versions are rejected", malformed},
#endif
    };
    int failures = 0;
    for (const auto& test : tests) {
        try {
            test.run();
            std::cout << "PASS: " << test.name << '\n';
        } catch (const std::exception& e) {
            ++failures;
            std::cerr << "FAIL: " << test.name << ": " << e.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
