#include "adapters/discovery/worker.hpp"
#include "application/playback/playback_controller.hpp"
#include "support/mock_player.hpp"
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>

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
    Fixture(std::vector<Entry> entries = {DirectoryEntry{1, "/music", {}},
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
void scans_and_metadata() {
    // Contract: superseded results cannot replace a newer directory revision;
    // a failed refresh retains children and a successful empty refresh removes them.
    Fixture f;
    check(f.discovery->requests.size() == 1, "Only directory scheduled, remote probe deferred");
    auto old = f.discovery->requests.back();
    f.command(RequestDirectoryScan{1, true});
    auto latest = f.discovery->requests.back();
    check(std::get<Scan>(latest.operation).recursive, "Recursive option forwarded");
    f.deliver(latest, std::vector<std::filesystem::path>{"/music/a.mp3"});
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
    Fixture f({MediaItem{1, LocalFile{"/a.mp3"}, {}}});
    auto old = f.discovery->requests.back();
    f.command(EditCommand{ConfigureMedia{1, LocalFile{"/b.mp3"}}});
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
    Fixture f({DirectoryEntry{1, "/music", {}}});
    f.command(SetSourceActive{true});
    check(!f.player->request() && f.controller.snapshot().waiting_for_discovery,
          "No premature load");
    f.deliver(f.discovery->requests.back(), std::vector<std::filesystem::path>{"/music/a.mp3"});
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
    worker->submit({1, 42, Scan{std::filesystem::path(PLAYLIST_FIXTURES), false}});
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
        {2, 43, Probe{LocalFile{std::filesystem::path(PLAYLIST_FIXTURES) / "tagged.flac"}}});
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
    worker->submit({1, 1, Scan{"/music"}});
    {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return entered; });
    }
    worker->submit({1, 2, Scan{"/music"}});
    worker->submit({1, 3, Scan{"/music"}});
    worker->submit({2, 4, Scan{"/other"}});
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
        scans_and_metadata();
        stale_probe_and_removal();
        activation_waits_and_probe_merges();
        actual_worker();
        worker_coalesces();
        std::cout << "PASS: five discovery contracts\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
