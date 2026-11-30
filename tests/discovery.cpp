// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "adapters/discovery/worker.hpp"
#include "application/playback/playback_controller.hpp"
#include "support/mock_player.hpp"
#include "support/test_paths.hpp"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <unordered_set>

using namespace playlist;
using namespace playlist::playback;
using namespace playlist::discovery;
using playlist::playback::testing::MockPlayer;
using namespace std::chrono_literals;
namespace {
void check(bool value, const char* message) {
    if (!value)
        throw std::runtime_error(message);
}
class ManualDiscovery final : public Discovery {
  public:
    Sink sink;
    std::vector<Request> requests;
    std::vector<ItemId> cancelled;
    void set_sink(Sink value) override {
        sink = std::move(value);
    }
    void submit(Request request) override {
        requests.push_back(std::move(request));
    }
    void cancel(ItemId id) override {
        cancelled.push_back(id);
    }
    void shutdown() noexcept override {
        sink = {};
    }
    void deliver(Request request, Outcome outcome) {
        sink({request.id, request.generation, std::move(outcome)});
    }
};
struct Fixture {
    ManualDiscovery* discovery;
    MockPlayer* player;
    PlaybackController controller;
    Fixture(std::vector<Entry> entries = {DirectoryEntry{1, test::absolute_path("music"), {}},
                                          MediaItem{
                                              2, RemoteMedia{"https://example.invalid/audio"}, {}}})
        : Fixture(std::move(entries), std::make_unique<ManualDiscovery>(),
                  std::make_unique<MockPlayer>()) {
    }
    Fixture(std::vector<Entry> entries, std::unique_ptr<ManualDiscovery> work,
            std::unique_ptr<MockPlayer> backend)
        : discovery(work.get()), player(backend.get()),
          controller(std::make_shared<const Playlist>(std::move(entries)), std::move(backend), {},
                     {}, {}, {}, std::move(work)) {
    }
    Request latest_scan(ItemId id) const {
        const auto& requests = discovery->requests;
        const auto it =
            std::find_if(requests.rbegin(), requests.rend(), [id](const Request& request) {
                return request.id == id && std::holds_alternative<Scan>(request.operation);
            });
        if (it == requests.rend())
            throw std::runtime_error("Expected a directory scan");
        return *it;
    }
    std::size_t scan_count(ItemId id) const {
        return static_cast<std::size_t>(std::count_if(
            discovery->requests.begin(), discovery->requests.end(), [id](const Request& request) {
                return request.id == id && std::holds_alternative<Scan>(request.operation);
            }));
    }
    void drain() {
        for (int i = 0; i < 100; ++i)
            if (!controller.step())
                return;
        throw std::runtime_error("Queue never drained");
    }
    void command(Command command) {
        controller.post(std::move(command));
        drain();
    }
    void deliver(Request request, Outcome outcome) {
        discovery->deliver(request, std::move(outcome));
        drain();
    }
};
void configuration_save_revision() {
    // Contract: Only committed persistent changes advance the save revision;
    // metadata, identical scans, scan requests and failures do not dirty settings.
    using Paths = std::vector<std::filesystem::path>;
    Fixture f({DirectoryEntry{1, test::absolute_path("music"), {}, false}});
    auto revision = [&] { return f.controller.snapshot().configuration_revision; };
    check(revision() == 0, "Restored configuration starts clean");
    f.deliver(f.latest_scan(1), Paths{test::absolute_path("music/a.mp3")});
    check(revision() == 1, "Changed nonautomatic scan requests save");
    auto probe = f.discovery->requests.back();
    Metadata tags;
    tags.title = "Title";
    f.deliver(probe, tags);
    check(revision() == 1, "Metadata alone does not request save");
    f.command(RequestDirectoryScan{1});
    check(revision() == 1, "Scan request alone is not a committed change");
    f.deliver(f.latest_scan(1), Paths{test::absolute_path("music/a.mp3")});
    check(revision() == 1, "Identical manual scan stays clean");
    f.command(RequestDirectoryScan{1, true});
    check(revision() == 2, "Recursion edit requests save immediately");
    f.deliver(f.latest_scan(1), Failure{"Unavailable"});
    check(revision() == 2, "Failed scan does not request save");
    f.command(RequestDirectoryScan{1});
    f.deliver(f.latest_scan(1), Paths{test::absolute_path("music/b.mp3")});
    check(revision() == 3, "Changed manual scan requests another save");
}
void scans_and_metadata() {
    // Contract: superseded results cannot replace a newer directory revision;
    // a failed refresh retains children and a successful empty refresh removes them.
    Fixture f;
    check(f.discovery->requests.size() == 1, "Only directory scheduled, remote probe deferred");
    auto old = f.discovery->requests.back();
    f.command(RequestDirectoryScan{1, true});
    auto latest = f.discovery->requests.back();
    check(std::get<Scan>(latest.operation).recursive, "Recursive option forwarded");
    f.deliver(latest, std::vector<std::filesystem::path>{test::absolute_path("music/a.mp3")});
    auto probe = f.discovery->requests.back();
    check(std::holds_alternative<Probe>(probe.operation), "New child scheduled for probing");
    f.deliver(old, std::vector<std::filesystem::path>{});
    check(f.controller.snapshot().playlist->size() == 2, "Old empty scan ignored");
    Metadata tags;
    tags.title = "Discovered";
    tags.duration = 10s;
    f.deliver(probe, tags);
    check(f.controller.snapshot().playlist->at(0)->metadata.title == "Discovered",
          "Probe published");
    f.command(RequestDirectoryScan{1});
    check(std::get<Scan>(f.latest_scan(1).operation).recursive,
          "Manual refresh reuses configured recursion");
    f.deliver(f.discovery->requests.back(), Failure{"Unavailable"});
    check(f.controller.snapshot().discovery_errors.at(1) == "Unavailable",
          "Scan diagnostic retained");
    check(f.controller.snapshot().playlist->size() == 2, "Failed scan preserves contents");
    f.command(RequestDirectoryScan{1});
    f.deliver(f.discovery->requests.back(), std::vector<std::filesystem::path>{});
    check(f.controller.snapshot().playlist->size() == 1, "Successful empty scan clears contents");
    check(f.controller.snapshot().discovery_errors.empty(), "Successful scan clears diagnostic");
}
void stale_probe_and_removal() {
    // Contract: configuration replacements, explicit metadata and removals retire work.
    Fixture f({MediaItem{1, LocalFile{test::absolute_path("a.mp3")}, {}}});
    auto old = f.discovery->requests.back();
    f.command(EditCommand{ConfigureMedia{1, LocalFile{test::absolute_path("b.mp3")}}});
    auto fresh = f.discovery->requests.back();
    check(fresh.id != old.id, "Replacement has new ID");
    Metadata tags;
    tags.title = "Obsolete";
    f.deliver(old, tags);
    check(f.controller.snapshot().playlist->at(0)->metadata.title.empty(), "Old probe ignored");
    tags.title = "Explicit";
    f.command(EditCommand{UpdateMetadata{fresh.id, tags}});
    tags.title = "Late";
    f.deliver(fresh, tags);
    check(f.controller.snapshot().playlist->at(0)->metadata.title == "Explicit",
          "Explicit metadata wins");
    f.command(RequestMetadataProbe{fresh.id});
    auto removed = f.discovery->requests.back();
    f.command(EditCommand{RemoveEntry{fresh.id}});
    f.deliver(removed, Failure{"Late failure"});
    check(f.controller.snapshot().pending_discovery.empty() &&
              f.controller.snapshot().discovery_errors.empty(),
          "Removed work cannot resurrect state");
}
void activation_waits_and_probe_merges() {
    // Contract: automatic activation waits for initial directory resolution;
    // late probe fills gaps without overwriting backend metadata.
    Fixture f({DirectoryEntry{1, test::absolute_path("music"), {}}});
    f.command(SetSourceActive{true});
    check(!f.player->request() && f.controller.snapshot().waiting_for_discovery,
          "No premature load");
    f.deliver(f.discovery->requests.back(),
              std::vector<std::filesystem::path>{test::absolute_path("music/a.mp3")});
    check(f.player->request().has_value() && !f.controller.snapshot().waiting_for_discovery,
          "Activation released after discovery");
    auto probe = f.discovery->requests.back();
    Metadata backend;
    backend.title = "Playback title";
    f.player->discover_metadata(backend);
    f.drain();
    Metadata tags;
    tags.title = "Probe title";
    tags.license = "CC0";
    f.deliver(probe, tags);
    auto metadata = f.controller.snapshot().playlist->at(0)->metadata;
    check(metadata.title == "Playback title" && metadata.license == "CC0",
          "Probe fills missing tags");
}
using Paths = std::vector<std::filesystem::path>;

void boundary_reconciliation() {
    // Contract: automatic refresh stages results without touching active traversal;
    // the next forward boundary commits new membership before selecting the next item.
    Fixture f({DirectoryEntry{1, test::absolute_path("music"), {}, true}});
    check(std::get<Scan>(f.latest_scan(1).operation).recursive,
          "Restored recursion used initially");
    f.deliver(f.latest_scan(1),
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/b.mp3")});
    const auto initial = f.controller.snapshot();
    const auto a = initial.playlist->at(0)->id;
    const auto b = initial.playlist->at(1)->id;
    f.command(Start{});
    check(f.scan_count(1) == 1, "Automatic refresh disabled by default");
    f.player->ready(10s, true);
    f.drain();
    f.command(SetRefreshPolicy{{true}});
    const auto scan = f.latest_scan(1);
    const auto before = f.controller.snapshot();
    const auto count = f.discovery->requests.size();
    check(std::get<Scan>(scan.operation).recursive, "Automatic refresh uses configured recursion");
    f.deliver(scan,
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/nested/c.mp3")});
    auto staged = f.controller.snapshot();
    check(staged.playlist == before.playlist && staged.order == before.order &&
              staged.token == before.token && staged.current == a,
          "Staging does not change playlist, order, or playback");
    check(staged.staged_directory_refreshes == std::vector<ItemId>{1} &&
              !staged.pending_discovery.contains(1),
          "Staged result published independently");
    check(f.discovery->requests.size() == count, "No child probe until membership is committed");
    f.command(Previous{});
    f.command(Select{999});
    check(f.controller.snapshot().staged_directory_refreshes.size() == 1,
          "Invalid navigation is not a playback boundary");
    f.player->finish();
    f.drain();
    const auto after = f.controller.snapshot();
    check(after.configuration_revision == before.configuration_revision,
          "Automatic boundary refresh does not request a save");
    check(after.playlist->index_of(a) == 0 && !after.playlist->index_of(b),
          "Surviving identity preserved");
    check(after.current == after.playlist->at(1)->id && after.current != b &&
              after.token != before.token,
          "New child selected instead of removed pending item");
    check(after.order == std::vector<ItemId>{a, *after.current} && after.completed_items == 1,
          "Committed history and completion counter preserved");
    check(after.staged_directory_refreshes.empty() && f.scan_count(1) == 3,
          "Next load schedules one new refresh");
    check(std::any_of(f.discovery->requests.begin(), f.discovery->requests.end(),
                      [&](const auto& r) {
                          return r.id == *after.current &&
                                 std::holds_alternative<Probe>(r.operation);
                      }),
          "New child scheduled for metadata after commit");
    check(before.playlist->index_of(b).has_value(), "Old immutable snapshot remains unchanged");
}

void late_refresh_does_not_block() {
    // Contract: a slow scan never stalls EOF or creates another queued automatic scan.
    // If playback has already completed, the result updates membership without restarting.
    Fixture f({DirectoryEntry{1, test::absolute_path("music"), {}}});
    f.deliver(f.latest_scan(1),
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/b.mp3")});
    f.command(SetRefreshPolicy{{true}});
    f.command(Start{});
    const auto scan = f.latest_scan(1);
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().current == f.controller.snapshot().playlist->at(1)->id &&
              f.controller.snapshot().session == SessionState::active && f.scan_count(1) == 2,
          "Next track starts using current revision while scan remains pending");
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().session == SessionState::completed,
          "Last EOF does not wait for scan");
    f.deliver(scan, Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/b.mp3"),
                          test::absolute_path("music/c.mp3")});
    const auto after = f.controller.snapshot();
    check(after.playlist->size() == 3 && after.session == SessionState::completed && !after.token &&
              after.staged_directory_refreshes.empty(),
          "Late result updates idle membership without restarting");
}

void explicit_refresh_supersedes_staging() {
    // Contract: manual requests and explicit resolved edits take precedence over
    // prefetched results, including the empty-playlist stop path.
    Fixture f({DirectoryEntry{1, test::absolute_path("music"), {}}});
    f.deliver(f.latest_scan(1), Paths{test::absolute_path("music/a.mp3")});
    f.command(SetRefreshPolicy{{true}});
    f.command(Start{});
    const auto automatic = f.latest_scan(1);
    f.deliver(automatic,
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/obsolete.mp3")});
    const auto token = f.controller.snapshot().token;
    f.command(RequestDirectoryScan{1, true});
    const auto manual = f.latest_scan(1);
    check(f.controller.snapshot().staged_directory_refreshes.empty(),
          "Manual refresh retires staging");
    f.deliver(automatic, Paths{test::absolute_path("music/obsolete.mp3")});
    f.deliver(manual,
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/nested/b.mp3")});
    check(f.controller.snapshot().playlist->size() == 2 && f.controller.snapshot().token == token &&
              f.controller.snapshot().staged_directory_refreshes.empty(),
          "Manual result applied immediately");
    f.command(Next{});
    const auto next_scan = f.latest_scan(1);
    check(std::get<Scan>(next_scan.operation).recursive,
          "Manual recursive option persists to automatic scan");
    f.deliver(next_scan, Paths{test::absolute_path("music/nested/b.mp3"),
                               test::absolute_path("music/obsolete.mp3")});
    f.command(EditCommand{RefreshDirectory{1, {}}});
    const auto stopped = f.controller.snapshot();
    check(stopped.playlist->size() == 0 && stopped.session == SessionState::stopped &&
              !stopped.token && stopped.staged_directory_refreshes.empty(),
          "Explicit empty refresh cannot resurrect staged paths");
    f.deliver(next_scan, Paths{test::absolute_path("music/obsolete.mp3")});
    check(f.controller.snapshot().playlist->size() == 0,
          "Duplicate result cannot resurrect explicit removal");
}

void empty_boundary_and_failure() {
    // Contract: natural completion wins when staged refresh removes the last track;
    // staged discoveries cannot extend consecutive failure recovery.
    Fixture f({DirectoryEntry{1, test::absolute_path("music"), {}}});
    f.deliver(f.latest_scan(1), Paths{test::absolute_path("music/a.mp3")});
    f.command(SetRefreshPolicy{{true}});
    f.command(Start{});
    f.deliver(f.latest_scan(1), Paths{});
    f.player->ready(1s, true);
    f.player->finish();
    f.drain();
    auto empty = f.controller.snapshot();
    check(empty.playlist->size() == 0 && empty.session == SessionState::completed &&
              empty.completed_items == 1 && !empty.token,
          "Natural EOF remains completion when last child vanishes");

    Fixture g({DirectoryEntry{1, test::absolute_path("music"), {}}});
    g.deliver(g.latest_scan(1),
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/b.mp3")});
    g.command(SetPlaybackPolicy{{false, true, {}}});
    g.command(SetRefreshPolicy{{true}});
    g.command(Start{});
    g.deliver(g.latest_scan(1),
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/b.mp3"),
                    test::absolute_path("music/c.mp3")});
    g.player->fail("First failure");
    g.drain();
    check(g.controller.snapshot().playlist->size() == 2 && g.scan_count(1) == 2,
          "Failure advancement neither commits staged work nor starts new automatic scans");
    g.player->fail("Second failure");
    g.drain();
    auto failed = g.controller.snapshot();
    check(failed.session == SessionState::failed && failed.playlist->size() == 3 && !failed.token &&
              failed.failed_items.size() == 2 && failed.staged_directory_refreshes.empty(),
          "Failure exhausts original candidates before applying staged additions");
}

void cancel_refresh_and_remove_directory() {
    // Contract: disable retires only automatic work; removal retires staged work;
    // neither late callbacks nor automatic refreshes can resurrect a directory.
    Fixture f({DirectoryEntry{1, test::absolute_path("one"), {}},
               DirectoryEntry{2, test::absolute_path("two"), {}},
               DirectoryEntry{3, test::absolute_path("three"), {}}});
    f.deliver(f.latest_scan(1), Paths{test::absolute_path("one/a.mp3")});
    f.deliver(f.latest_scan(2), Paths{test::absolute_path("two/b.mp3")});
    f.deliver(f.latest_scan(3), Paths{test::absolute_path("three/c.mp3")});
    f.command(SetRefreshPolicy{{true}});
    f.command(Start{});
    const auto pending = f.latest_scan(1);
    const auto staged = f.latest_scan(2);
    f.deliver(staged, Paths{test::absolute_path("two/new.mp3")});
    f.command(RequestDirectoryScan{3});
    const auto manual = f.latest_scan(3);
    f.command(SetRefreshPolicy{{false}});
    auto disabled = f.controller.snapshot();
    check(!disabled.pending_discovery.contains(1) && disabled.pending_discovery.contains(3) &&
              disabled.staged_directory_refreshes.empty(),
          "Disable preserves independent manual request");
    f.deliver(pending, Paths{});
    f.deliver(staged, Paths{});
    f.deliver(manual,
              Paths{test::absolute_path("three/c.mp3"), test::absolute_path("three/d.mp3")});
    check(f.controller.snapshot().playlist->size() == 4,
          "Disabled automatic results ignored, manual result applied");
    f.command(SetRefreshPolicy{{true}});
    const auto removed_scan = f.latest_scan(2);
    f.deliver(removed_scan, Paths{test::absolute_path("two/new.mp3")});
    f.command(EditCommand{RemoveEntry{2}});
    check(f.controller.snapshot().staged_directory_refreshes.empty(),
          "Removing folder retires staged result");
    f.deliver(removed_scan, Paths{test::absolute_path("two/new.mp3")});
    f.command(Stop{});
    check(f.controller.snapshot().playlist->entries().size() == 2,
          "Removed directory cannot be restored by a late callback");
}

void batch_shuffle_at_boundary() {
    // Contract: completed automatic scans from several directories publish one
    // membership revision before the pending shuffled suffix is reconciled.
    Fixture f({DirectoryEntry{1, test::absolute_path("one"), {}},
               DirectoryEntry{2, test::absolute_path("two"), {}},
               MediaItem{3, RemoteMedia{"https://example.invalid/audio"}, {}}});
    f.deliver(f.latest_scan(1),
              Paths{test::absolute_path("one/a.mp3"), test::absolute_path("one/b.mp3")});
    f.deliver(f.latest_scan(2),
              Paths{test::absolute_path("two/c.mp3"), test::absolute_path("two/d.mp3")});
    f.command(SetPlaybackPolicy{{true, false, {}}});
    f.command(SetRefreshPolicy{{true}});
    f.command(Start{});
    const auto before = f.controller.snapshot();
    const auto current = *before.current;
    f.deliver(f.latest_scan(1),
              Paths{test::absolute_path("one/a.mp3"), test::absolute_path("one/new.mp3")});
    f.deliver(f.latest_scan(2),
              Paths{test::absolute_path("two/c.mp3"), test::absolute_path("two/new.mp3")});
    const auto staged = f.controller.snapshot();
    check(staged.order == before.order && staged.playlist == before.playlist &&
              staged.staged_directory_refreshes == std::vector<ItemId>{1, 2},
          "All ready scans held until boundary");
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    const auto after = f.controller.snapshot();
    check(after.order.front() == current && after.current != current && after.completed_items == 1,
          "Committed shuffled prefix survives batch reconciliation");
    std::unordered_set<ItemId> pending(after.order.begin() + 1, after.order.end());
    check(pending.size() == after.order.size() - 1,
          "Pending order contains no duplicate identities");
    for (std::size_t i = 0; i < after.playlist->size(); ++i) {
        const auto id = after.playlist->at(i)->id;
        check(id == current || pending.erase(id) == 1,
              "Every new surviving non-history item is represented");
    }
    check(pending.empty() && after.staged_directory_refreshes.empty(),
          "Removed pending identities excluded");
}

void disable_releases_waiting_activation() {
    // Contract: cancelling the last automatic scan releases an activation waiting on it.
    Fixture f({DirectoryEntry{1, test::absolute_path("music"), {}}});
    f.deliver(f.latest_scan(1), Paths{test::absolute_path("music/a.mp3")});
    f.command(SetRefreshPolicy{{true}});
    f.command(SetLifecyclePolicy{{VisibilityBehavior::stop_and_reactivate}});
    f.command(SetSourceActive{true});
    const auto auto_scan = f.latest_scan(1);
    f.command(SetSourceActive{false});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().waiting_for_discovery,
          "Activation waits for pending directory work");
    f.command(SetRefreshPolicy{{false}});
    check(!f.controller.snapshot().waiting_for_discovery &&
              f.controller.snapshot().session == SessionState::active,
          "Disabling refresh releases pending activation");
    f.deliver(auto_scan, Paths{});
    check(f.controller.snapshot().playlist->size() == 1,
          "Cancelled result has no effect after activation");
}

void failed_refresh_and_limit() {
    // Contract: failed automatic refresh keeps the current revision; a successful
    // later refresh cannot override the natural-completion budget.
    Fixture f({DirectoryEntry{1, test::absolute_path("music"), {}}});
    f.deliver(f.latest_scan(1),
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/b.mp3")});
    f.command(SetPlaybackPolicy{{false, true, 2}});
    f.command(SetRefreshPolicy{{true}});
    f.command(Start{});
    const auto first = f.controller.snapshot();
    f.deliver(f.latest_scan(1), Failure{"Storage unavailable"});
    auto failed_scan = f.controller.snapshot();
    check(failed_scan.playlist == first.playlist && failed_scan.token == first.token &&
              failed_scan.discovery_errors.at(1) == "Storage unavailable" &&
              failed_scan.staged_directory_refreshes.empty(),
          "Failed automatic refresh keeps cached membership");
    f.player->ready(1s, true);
    f.player->finish();
    f.drain();
    check(f.scan_count(1) == 3 && f.controller.snapshot().session == SessionState::active,
          "Later track may request a new refresh without a retry queue");
    f.deliver(f.latest_scan(1),
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/b.mp3"),
                    test::absolute_path("music/c.mp3")});
    f.player->ready(1s, true);
    f.player->finish();
    f.drain();
    const auto completed = f.controller.snapshot();
    check(completed.session == SessionState::completed && completed.completed_items == 2 &&
              completed.playlist->size() == 3 && !completed.token && f.scan_count(1) == 3,
          "Completion limit wins over newly discovered candidates and loop policy");
}

void manual_boundary_commits() {
    // Contract: explicit navigation sees newly committed membership; a selection
    // retired by the same boundary cannot load obsolete media.
    Fixture f({DirectoryEntry{1, test::absolute_path("music"), {}}});
    f.deliver(f.latest_scan(1),
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/b.mp3")});
    const auto b = f.controller.snapshot().playlist->at(1)->id;
    f.command(SetRefreshPolicy{{true}});
    f.command(Start{});
    const auto first = f.controller.snapshot();
    f.deliver(f.latest_scan(1),
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/c.mp3")});
    f.command(Select{b});
    const auto rejected = f.controller.snapshot();
    check(!rejected.playlist->index_of(b) && rejected.current == first.current &&
              rejected.token == first.token,
          "A selected occurrence removed at the boundary cannot load");
    f.command(Next{});
    const auto next = f.controller.snapshot();
    check(next.current == next.playlist->at(1)->id && next.completed_items == 0 &&
              next.token != first.token,
          "Manual next selects committed replacement without counting EOF");
    f.deliver(f.latest_scan(1),
              Paths{test::absolute_path("music/a.mp3"), test::absolute_path("music/c.mp3"),
                    test::absolute_path("music/d.mp3")});
    f.command(Previous{});
    const auto previous = f.controller.snapshot();
    check(previous.current == first.current && previous.playlist->size() == 3 &&
              previous.staged_directory_refreshes.empty(),
          "Previous commits ready scans and preserves history");
}

void directory_reconfiguration_options() {
    // Contract: changing the locator and recursion is one edit; the first scan
    // uses the new options. Same-locator edits retain identities and rescan.
    Fixture f;
    const auto old = f.latest_scan(1);
    f.command(EditCommand{ConfigureDirectory{1, test::absolute_path("new-music"), true}});
    const auto state = f.controller.snapshot();
    const auto directory = std::get<DirectoryEntry>(state.playlist->entries().front());
    check(directory.id != 1 && directory.path == test::absolute_path("new-music") &&
              directory.recursive,
          "Replacement identity and options committed together");
    const auto scan = f.latest_scan(directory.id);
    check(std::get<Scan>(scan.operation).recursive && f.scan_count(directory.id) == 1,
          "First replacement scan uses chosen recursion");
    f.deliver(old, Paths{test::absolute_path("music/obsolete.mp3")});
    f.deliver(scan, Paths{test::absolute_path("new-music/a.mp3")});
    const auto child = f.controller.snapshot().playlist->at(0)->id;
    f.command(
        EditCommand{ConfigureDirectory{directory.id, test::absolute_path("new-music"), false}});
    const auto updated =
        std::get<DirectoryEntry>(f.controller.snapshot().playlist->entries().front());
    check(updated.id == directory.id && !updated.recursive && updated.children.front().id == child,
          "Same locator preserves cached identity and membership until scan succeeds");
    check(!std::get<Scan>(f.latest_scan(directory.id).operation).recursive &&
              f.scan_count(directory.id) == 2,
          "Same-path configuration requests shallow scan");
}

void actual_worker() {
    // Contract: worker calls real resolver and publishes a result on its own thread.
    std::mutex mutex;
    std::condition_variable cv;
    std::optional<Result> result;
    auto worker = make_default_worker();
    worker->set_sink([&](Result value) {
        {
            std::lock_guard lock(mutex);
            result = std::move(value);
        }
        cv.notify_one();
    });
    worker->submit({1, 42, Scan{std::filesystem::path(u8"" PLAYLIST_FIXTURES), false}});
    {
        std::unique_lock lock(mutex);
        check(cv.wait_for(lock, 5s, [&] { return result.has_value(); }), "Worker did not deliver");
        check(result->generation == 42 &&
                  std::holds_alternative<std::vector<std::filesystem::path>>(result->outcome),
              "Real resolver result");
        check(std::get<std::vector<std::filesystem::path>>(result->outcome).size() == 2,
              "Fixture media discovered");
        result.reset();
    }
    worker->submit(
        {2, 43, Probe{LocalFile{std::filesystem::path(u8"" PLAYLIST_FIXTURES) / "tagged.flac"}}});
    {
        std::unique_lock lock(mutex);
        check(cv.wait_for(lock, 5s, [&] { return result.has_value(); }), "Probe did not deliver");
#ifdef PLAYLIST_HAVE_METADATA
        check(std::get<Metadata>(result->outcome).license == "CC0",
              "Actual FFmpeg metadata delivered");
#else
        check(std::holds_alternative<Deferred>(result->outcome), "Optional provider deferred");
#endif
    }
    worker->shutdown();
}
void worker_coalesces() {
    // Contract: a running request is not interrupted; superseded queued work never executes.
    std::mutex mutex;
    std::condition_variable cv;
    bool entered = false, release = false;
    std::vector<std::uint64_t> executed, delivered;
    auto worker = make_worker([&](const Request& request) -> Outcome {
        std::unique_lock lock(mutex);
        executed.push_back(request.generation);
        if (request.generation == 1) {
            entered = true;
            cv.notify_all();
            cv.wait(lock, [&] { return release; });
        }
        return Deferred{};
    });
    worker->set_sink([&](Result result) {
        {
            std::lock_guard lock(mutex);
            delivered.push_back(result.generation);
        }
        cv.notify_all();
    });
    worker->submit({1, 1, Scan{test::absolute_path("music")}});
    {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return entered; });
    }
    worker->submit({1, 2, Scan{test::absolute_path("music")}});
    worker->submit({1, 3, Scan{test::absolute_path("music")}});
    worker->submit({2, 4, Scan{test::absolute_path("other")}});
    worker->cancel(2);
    {
        std::lock_guard lock(mutex);
        release = true;
    }
    cv.notify_all();
    {
        std::unique_lock lock(mutex);
        check(cv.wait_for(lock, 5s, [&] { return delivered.size() >= 2; }),
              "Worker did not deliver replacement");
    }
    worker->shutdown();
    check(executed == std::vector<std::uint64_t>{1, 3},
          "Only current and latest queued work executed");
}
} // namespace
int main() {
    try {
        configuration_save_revision();
        scans_and_metadata();
        stale_probe_and_removal();
        activation_waits_and_probe_merges();
        boundary_reconciliation();
        late_refresh_does_not_block();
        explicit_refresh_supersedes_staging();
        empty_boundary_and_failure();
        cancel_refresh_and_remove_directory();
        batch_shuffle_at_boundary();
        disable_releases_waiting_activation();
        failed_refresh_and_limit();
        manual_boundary_commits();
        directory_reconfiguration_options();
        actual_worker();
        worker_coalesces();
        std::cout << "PASS: sixteen discovery contracts\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
