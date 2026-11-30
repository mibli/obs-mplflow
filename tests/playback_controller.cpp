// SPDX-FileCopyrightText: 2026 [mibli@github]
// SPDX-License-Identifier: GPL-3.0-or-later

#include "application/playback/playback_controller.hpp"
#include "support/mock_player.hpp"
#include "support/test_paths.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

using namespace playlist;
using namespace playlist::playback;
using playlist::playback::testing::MockPlayer;
using namespace std::chrono_literals;

namespace {
void check(bool condition, std::string_view description) {
    if (!condition) {
        throw std::runtime_error(std::string(description));
    }
}

struct Fixture {
    MockPlayer* player;
    PlaybackController controller;

    explicit Fixture(bool empty = false,
                     UnverifiedEndPolicy unverified_end_policy = UnverifiedEndPolicy::reject)
        : Fixture(std::make_unique<MockPlayer>(), empty, unverified_end_policy) {
    }

    Fixture(std::unique_ptr<MockPlayer> backend, bool empty,
            UnverifiedEndPolicy unverified_end_policy = UnverifiedEndPolicy::reject)
        : player(backend.get()),
          controller(
              std::make_shared<const Playlist>(
                  empty
                      ? std::vector<Entry>{}
                      : std::vector<Entry>{MediaItem{1,
                                                     LocalFile{test::absolute_path("music/a.mp3")},
                                                     {}},
                                           MediaItem{2,
                                                     LocalFile{test::absolute_path("music/b.mp3")},
                                                     {}}}),
              std::move(backend), {}, {}, {}, {}, {}, {}, {}, unverified_end_policy) {
    }

    void drain() {
        for (int i = 0; i < 100; ++i) {
            if (!controller.step()) {
                return;
            }
        }
        throw std::runtime_error("Queue failed to become idle");
    }

    void command(Command command) {
        controller.post(std::move(command));
        drain();
    }

    void start() {
        command(Start{});
        player->ready(10s, true);
        drain();
    }
};

void committed_configuration_revisions() {
    // Contract: Each changed persistent policy or committed edit advances the
    // configuration revision; rejected edits, metadata and transport never do.
    Fixture f;
    auto revision = [&] { return f.controller.snapshot().configuration_revision; };
    check(revision() == 0, "Initial configuration is clean");
    f.command(SetPlaybackPolicy{{true, true, 2}});
    check(revision() == 1, "Changed playback policy requests save");
    f.command(SetPlaybackPolicy{{true, true, 2}});
    f.command(SetPlaybackPolicy{{false, false, 0}});
    check(revision() == 1, "Repeated and invalid policy do not request save");
    f.command(SetPlayerOptions{{true, false, 120}});
    f.command(SetLifecyclePolicy{{VisibilityBehavior::pause_and_reactivate}});
    f.command(SetRefreshPolicy{{true}});
    check(revision() == 4, "Each changed persisted policy requests save");
    f.command(EditCommand{MoveEntry{2, 0}});
    check(revision() == 5, "Committed order change requests save");
    f.command(EditCommand{UpdateMetadata{1, Metadata{}}});
    f.command(EditCommand{RemoveEntry{999}});
    f.start();
    f.player->advance(1s);
    f.drain();
    check(revision() == 5, "Metadata, rejected edit and playback do not request save");
}

void start_and_natural_completion() {
    // Contract: starting loads configured order; only natural final EOF completes a session.
    Fixture f;
    f.controller.post(Start{});
    check(!f.player->request(), "Posting is not execution");
    f.drain();
    check(f.controller.snapshot().current == 1, "First occurrence selected");
    check(std::get<LocalFile>(f.player->request()->location).path ==
              test::absolute_path("music/a.mp3"),
          "Correct file loaded");
    const auto first_token = f.player->request()->token;
    f.player->ready(10s, true);
    f.player->advance(10s);
    f.drain();
    check(f.controller.snapshot().current == 1, "Final position is not EOF");
    f.player->finish();
    f.player->deliver_delayed({first_token, StateChanged{PlayerStatus{PlayerState::ended}}});
    f.drain();
    check(f.controller.snapshot().current == 2, "Duplicate EOF advances only once");
    check(f.player->request()->token != first_token, "New attempt receives new token");
    check(f.controller.snapshot().session == SessionState::active, "Second item active");
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().session == SessionState::completed,
          "Final EOF completes session");
    check(!f.controller.snapshot().token, "Completed attempt retired");
    f.command(Start{});
    check(f.controller.snapshot().current == 1, "New session starts from first item");
}

void completion_notification_contract() {
    // Contract: publish one immutable completion fact per accepted terminal
    // session, with the final token, reason, counts and environmental facts.
    // Intermediate EOF, timing estimates, manual navigation and failure do not
    // produce a completion. Later sessions never overwrite a historical fact
    // until another actual completion occurs.
    Fixture f{false, UnverifiedEndPolicy::accept};
    f.command(SetStreamingEstablished{true});
    f.command(SetSourceActive{true});
    f.player->ready(10s, true);
    f.player->advance(10s);
    f.drain();
    check(!f.controller.snapshot().last_completion, "Final position is not a completion event");
    f.player->finish();
    f.drain();
    check(!f.controller.snapshot().last_completion,
          "An intermediate EOF is not session completion");
    const auto token = *f.controller.snapshot().token;
    f.player->ready(10s, true);
    f.player->deliver_delayed({token, StateChanged{PlayerStatus{PlayerState::ended_unverified}}});
    f.player->deliver_delayed({token, StateChanged{PlayerStatus{PlayerState::ended_unverified}}});
    f.drain();
    const SessionCompleted exhausted{token, CompletionReason::traversal_exhausted, 2, 1, true,
                                     true};
    check(f.controller.snapshot().last_completion == exhausted,
          "Exhaustion records exact final token and full provenance once");

    f.command(Stop{});
    f.command(SetSourceActive{false});
    f.command(SetStreamingEstablished{false});
    f.command(SetPlaybackPolicy{{false, true, 1}});
    f.start();
    const auto restarted = *f.controller.snapshot().token;
    check(f.controller.snapshot().last_completion == exhausted,
          "A new session retains the old fact for readers without replaying it");
    f.player->deliver_delayed({token, StateChanged{PlayerStatus{PlayerState::ended}}});
    f.drain();
    check(f.controller.snapshot().last_completion == exhausted,
          "Obsolete EOF does not replace fact");
    f.player->finish();
    f.drain();
    const SessionCompleted limited{restarted, CompletionReason::item_limit, 1, 0, false, false};
    check(f.controller.snapshot().last_completion == limited,
          "New limit completion has a new token and captures off-scene facts");

    Fixture noncompletion;
    noncompletion.start();
    noncompletion.command(Next{});
    noncompletion.command(Next{});
    check(!noncompletion.controller.snapshot().last_completion,
          "Manual exhaustion is not completion");
    noncompletion.start();
    noncompletion.player->fail("first failure");
    noncompletion.drain();
    noncompletion.player->fail("last failure");
    noncompletion.drain();
    check(noncompletion.controller.snapshot().session == SessionState::failed &&
              !noncompletion.controller.snapshot().last_completion,
          "Failure exhaustion produces no completion event");
    noncompletion.start();
    noncompletion.command(Stop{});
    check(!noncompletion.controller.snapshot().last_completion, "Explicit stop does not complete");
}

void stop_and_stale_events() {
    // Contract: stopping retires the token before backend calls; late EOF cannot advance.
    Fixture f;
    f.start();
    const auto token = f.player->request()->token;
    f.controller.post(Stop{});
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().session == SessionState::stopped,
          "Queued stop wins over later EOF");
    check(f.controller.snapshot().current == 1, "Stopped cursor remains unchanged");
    f.start();
    f.player->deliver_delayed({token, StateChanged{PlayerStatus{PlayerState::ended}}});
    f.drain();
    check(f.controller.snapshot().current == 1, "Old EOF cannot advance replay of same item");
    check(f.controller.snapshot().player.state == PlayerState::playing, "Current status intact");
}

void unverified_completion_provenance() {
    // Contract: verified and unverified completions are distinct. Acceptance
    // is an integration-time choice; both count only under that explicit mode.
    Fixture f{false, UnverifiedEndPolicy::accept};
    f.command(SetPlaybackPolicy{{false, true, 3}});
    f.start();
    f.player->finish();
    f.drain();
    auto state = f.controller.snapshot();
    check(state.current == 2 && state.completed_items == 1 && state.unverified_completed_items == 0,
          "Confirmed EOF counts without increasing the unverified subset");
    const auto second = *state.token;
    f.player->ready(std::nullopt, false);
    f.player->deliver_delayed({second, StateChanged{PlayerStatus{PlayerState::ended_unverified}}});
    f.player->deliver_delayed({second, StateChanged{PlayerStatus{PlayerState::ended_unverified}}});
    f.drain();
    state = f.controller.snapshot();
    check(state.current == 1 && state.completed_items == 2 &&
              state.unverified_completed_items == 1 && state.token != second,
          "Accepted unverified end advances and counts exactly once, including across loop");
    const auto third = *state.token;
    f.command(Next{});
    f.player->deliver_delayed({third, StateChanged{PlayerStatus{PlayerState::ended_unverified}}});
    f.drain();
    state = f.controller.snapshot();
    check(state.current == 2 && state.completed_items == 2 && state.unverified_completed_items == 1,
          "Manual skip and obsolete end do not change either counter");
    f.player->ready(10s, true);
    f.player->fail("Explicit failure");
    f.drain();
    state = f.controller.snapshot();
    check(state.current == 1 && state.completed_items == 2 &&
              state.unverified_completed_items == 1 && state.failed_items.contains(2),
          "Explicit failures remain failures even under acceptance policy");
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    state = f.controller.snapshot();
    check(state.session == SessionState::completed && state.completed_items == 3 &&
              state.unverified_completed_items == 1 && state.player.state == PlayerState::ended &&
              state.unverified_end_policy == UnverifiedEndPolicy::accept,
          "Final confirmed EOF retains the earlier unverified provenance");
    f.command(Start{});
    state = f.controller.snapshot();
    check(state.completed_items == 0 && state.unverified_completed_items == 0 &&
              state.unverified_end_policy == UnverifiedEndPolicy::accept,
          "New session resets both counters, not the integration policy");
    const auto restarted = *state.token;
    f.controller.post(Stop{});
    f.player->deliver_delayed(
        {restarted, StateChanged{PlayerStatus{PlayerState::ended_unverified}}});
    f.drain();
    state = f.controller.snapshot();
    check(state.session == SessionState::stopped && state.completed_items == 0 &&
              state.unverified_completed_items == 0,
          "Queued manual stop wins over later unverified end");
}

void rejected_unverified_ends_are_bounded_failures() {
    // Contract: strict handling is the default even when looping with an item
    // limit. Readiness plus repeated ambiguous ends must not create a retry loop.
    Fixture f;
    f.command(SetPlaybackPolicy{{false, true, 1}});
    f.start();
    for (ItemId expected : {ItemId{1}, ItemId{2}}) {
        const auto state = f.controller.snapshot();
        check(state.current == expected && state.completed_items == 0 &&
                  state.unverified_completed_items == 0,
              "Only an untried failure candidate may be loaded");
        f.player->ready(10s, true);
        f.player->deliver_delayed(
            {*state.token, StateChanged{PlayerStatus{PlayerState::ended_unverified}}});
        f.drain();
    }
    const auto state = f.controller.snapshot();
    check(state.session == SessionState::failed && !state.token && state.completed_items == 0 &&
              state.unverified_completed_items == 0 && state.failed_items.size() == 2 &&
              state.unverified_end_policy == UnverifiedEndPolicy::reject,
          "All unverified ends remain bounded failures in the default policy");
}

void selection_and_transport() {
    // Contract: selection loads a fresh attempt, previous uses history, and transport does not
    // change order.
    Fixture f;
    f.start();
    f.command(Select{2});
    f.player->ready(20s, true);
    f.drain();
    f.command(Pause{});
    f.command(Seek{5s});
    check(f.controller.snapshot().player.state == PlayerState::paused, "Pause propagated");
    check(f.controller.snapshot().player.position == 5s, "Seek propagated");
    f.command(Resume{});
    check(f.controller.snapshot().player.state == PlayerState::playing, "Resume propagated");
    f.command(Previous{});
    check(f.controller.snapshot().current == 1, "Previous follows history");
    f.command(Next{});
    check(f.controller.snapshot().current == 2, "Next follows history");
    f.command(Next{});
    check(f.controller.snapshot().session == SessionState::stopped,
          "Manual exhaustion is not natural completion");
}

void failure_and_duplicate_terminal_events() {
    // Contract: one terminal error advances once; obsolete errors do not affect a fresh attempt.
    Fixture f;
    f.start();
    const auto token = f.player->request()->token;
    f.player->fail("Decoder error");
    f.drain();
    auto state = f.controller.snapshot();
    check(state.session == SessionState::active && state.current == 2,
          "Failure advances exactly once despite duplicate terminal event");
    check(state.failed_items.at(1) == "Decoder error", "Skipped occurrence retains diagnostic");
    f.player->deliver_delayed({token, PlaybackFailed{"Obsolete error"}});
    f.drain();
    check(f.controller.snapshot().current == 2, "Obsolete failure ignored");
    f.player->fail("Second decoder error");
    f.drain();
    state = f.controller.snapshot();
    check(state.session == SessionState::failed && !state.token, "Exhausted session fails");
    check(state.error == "Second decoder error", "Final diagnostic survives duplicate event");
    f.command(Select{1});
    f.player->ready(10s, true);
    f.drain();
    check(f.controller.snapshot().session == SessionState::active, "Manual retry permitted");
    check(f.controller.snapshot().error.empty(), "New attempt clears terminal error");
    f.player->finish();
    f.drain();
    check(!f.controller.snapshot().failed_items.contains(1), "Successful EOF clears item failure");
}

void shuffle_policy_and_live_edits() {
    // Contract: shuffled edits preserve history; mode changes discard it while retaining
    // the active decoder. No test depends on a particular random permutation.
    Fixture f;
    f.command(EditCommand{InsertMedia{2, LocalFile{test::absolute_path("music/c.mp3")}}});
    f.command(EditCommand{InsertMedia{3, LocalFile{test::absolute_path("music/d.mp3")}}});
    f.command(SetPlaybackPolicy{PlaybackPolicy{true, false, std::nullopt}});
    f.start();
    const auto original = f.controller.snapshot();
    auto sorted = original.order;
    std::sort(sorted.begin(), sorted.end());
    check(sorted == std::vector<ItemId>{1, 2, 3, 4}, "Shuffle is a complete permutation");
    check(original.playlist->at(0)->id == 1, "Configuration unaffected by shuffle");
    f.player->finish();
    f.drain();
    const auto before = f.controller.snapshot();
    f.command(EditCommand{InsertMedia{0, LocalFile{test::absolute_path("music/e.mp3")}}});
    auto after = f.controller.snapshot();
    check(after.order[0] == before.order[0] && after.order[1] == before.order[1],
          "Insertion retains committed prefix");
    check(after.token == before.token, "Insertion does not reload decoder");
    f.command(SetPlaybackPolicy{PlaybackPolicy{false, false, std::nullopt}});
    after = f.controller.snapshot();
    const std::vector<ItemId> expected{5, 1, 2, 3, 4};
    check(after.order == expected, "Disabling shuffle restores entire configured order");
    check(after.current == before.current, "Mode change leaves current identity untouched");
    check(after.token == before.token, "Mode change leaves current attempt untouched");
    f.command(SetPlaybackPolicy{PlaybackPolicy{true, false, 0}});
    after = f.controller.snapshot();
    check(!after.policy.shuffle && !after.policy_error.empty() && after.order == expected,
          "Invalid limit rejects entire policy change");
}

void sequential_selection_limit_and_mode_changes() {
    // Contract: a selected later item never changes sequential numbering; changing modes
    // preserves the decoder, position, and completion count. Manual skip recalculates timing.
    Fixture f;
    f.command(EditCommand{InsertMedia{2, LocalFile{test::absolute_path("music/c.mp3")}}});
    f.command(EditCommand{InsertMedia{3, LocalFile{test::absolute_path("music/d.mp3")}}});
    for (ItemId id = 1; id <= 4; ++id) {
        Metadata metadata;
        metadata.duration = Milliseconds{static_cast<long long>(id) * 10000};
        f.command(EditCommand{UpdateMetadata{id, metadata}});
    }
    f.command(SetPlaybackPolicy{{false, false, 2}});
    f.command(Select{2});
    f.player->ready(20s, true);
    f.command(Seek{5s});
    const auto before = f.controller.snapshot();
    check(before.order == std::vector<ItemId>{1, 2, 3, 4} && before.current == 2,
          "Later selection preserves configured numbering");
    check(before.timing.session_remaining.value == 45s, "Two completions estimated from cursor");
    f.command(SetPlaybackPolicy{{true, false, 2}});
    auto state = f.controller.snapshot();
    check(state.order.front() == 2 && state.token == before.token && state.player.position == 5s,
          "Enable shuffle preserves attempt and starts fresh permutation at current item");
    f.command(SetPlaybackPolicy{{false, false, 2}});
    state = f.controller.snapshot();
    check(state.order == before.order && state.token == before.token && state.player.position == 5s,
          "Disable shuffle restores configured order without seeking or loading");
    f.command(Next{});
    state = f.controller.snapshot();
    check(state.current == 3 && state.completed_items == 0 &&
              state.timing.session_remaining.value == 70s,
          "Manual skip replaces the remaining completion candidates");
    f.player->ready(30s, true);
    f.player->finish();
    f.drain();
    state = f.controller.snapshot();
    check(state.current == 4 && state.completed_items == 1 &&
              state.timing.session_remaining.value == 40s,
          "First EOF after skip does not finish a two-completion session");
    f.player->ready(40s, true);
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().session == SessionState::completed &&
              f.controller.snapshot().completed_items == 2,
          "Second natural completion ends session");
}

void loop_and_completion_limit() {
    // Contract: looping creates a new traversal, not a new counted session. Natural EOFs count;
    // a finite limit wins over looping and duplicate callbacks cannot increment it twice.
    Fixture f;
    f.command(SetPlaybackPolicy{PlaybackPolicy{false, true, 3}});
    f.start();
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().current == 2, "Second item selected");
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    auto state = f.controller.snapshot();
    check(state.current == 1 && state.completed_items == 2, "Loop preserves completion count");
    const auto token = *state.token;
    f.player->ready(10s, true);
    f.player->finish();
    f.player->deliver_delayed({token, StateChanged{PlayerStatus{PlayerState::ended}}});
    f.drain();
    state = f.controller.snapshot();
    check(state.session == SessionState::completed && state.completed_items == 3 && !state.token,
          "Limit completes session despite loop; duplicate EOF ignored");
    f.command(Start{});
    check(f.controller.snapshot().completed_items == 0, "New session resets counter");
}

void shuffled_limit_and_manual_navigation() {
    // Contract: a limit counts naturally completed attempts, not load/skip events;
    // a shuffled intro can complete after two distinct tracks without altering membership.
    Fixture f;
    f.command(EditCommand{InsertMedia{2, LocalFile{test::absolute_path("music/c.mp3")}}});
    f.command(EditCommand{InsertMedia{3, LocalFile{test::absolute_path("music/d.mp3")}}});
    f.command(SetPlaybackPolicy{PlaybackPolicy{true, false, 2}});
    f.start();
    const auto skipped = f.controller.snapshot().current;
    f.command(Next{});
    check(f.controller.snapshot().completed_items == 0, "Manual skip does not count");
    const auto first = f.controller.snapshot().current;
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    const auto second = f.controller.snapshot().current;
    check(first != second && first != skipped && second != skipped, "Distinct traversal items");
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    const auto state = f.controller.snapshot();
    check(state.session == SessionState::completed && state.completed_items == 2,
          "Two successful EOFs end session");
    check(state.playlist->size() == 4 && state.order.size() == 4,
          "Limit does not truncate configured playlist or permutation");
    f.command(Select{*first});
    check(f.controller.snapshot().completed_items == 0, "Manual selection starts new session");
}

void failure_exhaustion_with_loop_and_refresh() {
    // Contract: failure recovery is bounded by the candidate set at the first failure;
    // readiness does not reset it and new discoveries cannot extend it indefinitely.
    Fixture f;
    f.command(SetPlaybackPolicy{PlaybackPolicy{true, true, std::nullopt}});
    f.start();
    const auto first = *f.controller.snapshot().current;
    f.player->fail("First failed");
    f.drain();
    const auto second = *f.controller.snapshot().current;
    check(second != first, "Distinct candidate selected");
    f.command(EditCommand{InsertDirectory{2, test::absolute_path("music/ambient")}});
    f.command(EditCommand{RefreshDirectory{3, {test::absolute_path("music/ambient/new.mp3")}}});
    f.command(EditCommand{RefreshDirectory{3, {test::absolute_path("music/ambient/newer.mp3")}}});
    f.player->ready(10s, true);
    f.player->fail("Second failed after readiness");
    f.drain();
    auto state = f.controller.snapshot();
    check(state.session == SessionState::failed && !state.token && state.completed_items == 0,
          "All original candidates exhausted despite loop and addition");
    check(state.failed_items.size() == 2 && !state.failed_items.contains(4) &&
              !state.failed_items.contains(5),
          "No attempt on newly added item during bounded recovery");
    f.command(EditCommand{RemoveEntry{first}});
    check(!f.controller.snapshot().failed_items.contains(first), "Removed failure record pruned");
    f.command(Select{5});
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().session == SessionState::active, "Manual recovery resumes loop");
}

void recovery_wraps_once_and_eof_resets_episode() {
    // Contract: a successful EOF resets failure recovery; loop can try an earlier item once,
    // but terminal failures after that exhaust the frozen candidate set without retries.
    Fixture f;
    f.command(SetPlaybackPolicy{PlaybackPolicy{false, true, std::nullopt}});
    f.start();
    f.player->finish();
    f.drain();
    f.player->fail("B failed");
    f.drain();
    check(f.controller.snapshot().current == 1, "Recovery wraps to earlier eligible item");
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().current == 2, "Successful EOF allows a new cycle attempt");
    f.player->fail("B failed again");
    f.drain();
    f.player->fail("A failed");
    f.drain();
    const auto state = f.controller.snapshot();
    check(state.session == SessionState::failed && state.completed_items == 2,
          "Consecutive failures exhaust candidates despite earlier successes");
}

void live_limit_and_failure_accounting() {
    // Contract: lowering a limit does not interrupt playback; failed items do not consume it.
    Fixture f;
    f.command(EditCommand{InsertMedia{2, LocalFile{test::absolute_path("music/c.mp3")}}});
    f.start();
    f.player->fail("A failed");
    f.drain();
    check(f.controller.snapshot().completed_items == 0, "Failure is not completion");
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    const auto token = f.controller.snapshot().token;
    f.command(SetPlaybackPolicy{PlaybackPolicy{false, true, 1}});
    check(f.controller.snapshot().token == token, "Limit update does not interrupt current track");
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().session == SessionState::completed &&
              f.controller.snapshot().completed_items == 2,
          "Updated limit is applied at next natural boundary");
}

void terminal_outcomes_after_mixed_results() {
    // Contract: a natural final EOF completes even after a skipped failure; a final
    // failure without another candidate never masquerades as natural completion.
    Fixture recovered;
    recovered.start();
    recovered.player->fail("First failed");
    recovered.drain();
    recovered.player->ready(10s, true);
    recovered.player->finish();
    recovered.drain();
    auto state = recovered.controller.snapshot();
    check(state.session == SessionState::completed && state.completed_items == 1,
          "Final EOF completes after earlier failure");
    check(state.failed_items.contains(1), "Earlier failure remains visible");

    Fixture failed;
    failed.start();
    failed.player->finish();
    failed.drain();
    failed.player->fail("Last failed");
    failed.drain();
    state = failed.controller.snapshot();
    check(state.session == SessionState::failed && state.completed_items == 1,
          "Terminal failure cannot trigger natural-completion automation");
}

void manual_retry_and_removed_candidates() {
    // Contract: explicit retry resets only the failure episode during an active session;
    // deleting a candidate removes it from recovery and never reuses its identity.
    Fixture f;
    f.command(EditCommand{InsertMedia{2, LocalFile{test::absolute_path("music/c.mp3")}}});
    f.command(SetPlaybackPolicy{PlaybackPolicy{false, true, std::nullopt}});
    f.start();
    f.player->fail("A failed");
    f.drain();
    const auto old_token = *f.controller.snapshot().token;
    f.command(Select{1});
    check(f.controller.snapshot().current == 1 && f.controller.snapshot().token != old_token,
          "Explicit retry receives fresh attempt");
    f.player->fail("A failed again");
    f.drain();
    check(f.controller.snapshot().current == 2, "Retry resets candidate set");
    f.command(EditCommand{RemoveEntry{3}});
    f.command(EditCommand{InsertMedia{2, LocalFile{test::absolute_path("music/d.mp3")}}});
    f.player->fail("B failed");
    f.drain();
    check(f.controller.snapshot().session == SessionState::failed,
          "Removed candidate is not replaced in bounded recovery by new identity");
}

void empty_and_isolation() {
    // Contract: empty sessions never load; independent source instances may reuse IDs and tokens.
    Fixture empty(true);
    empty.command(Start{});
    check(!empty.player->request(), "Empty playlist never loads");
    check(empty.controller.snapshot().session == SessionState::stopped,
          "Empty is not natural completion");
    Fixture a, b;
    a.start();
    b.start();
    a.player->finish();
    a.drain();
    check(a.controller.snapshot().current == 2, "First source advances");
    check(b.controller.snapshot().current == 1, "Second source unaffected");
}
void loading_and_ingress() {
    // Contract: a producer can submit commands without executing them; loading transport
    // is serialized by the owner, and cancelled readiness cannot resurrect a stopped session.
    Fixture f;
    std::thread producer([&] {
        f.controller.post(Start{});
        f.controller.post(Pause{});
    });
    producer.join();
    check(!f.player->request(), "Producer cannot invoke backend directly");
    f.drain();
    f.player->ready(10s, true);
    f.drain();
    check(f.controller.snapshot().player.state == PlayerState::paused,
          "Pause intent honored on readiness");
    f.command(Select{2});
    const auto token = f.player->request()->token;
    f.command(Stop{});
    f.player->deliver_delayed({token, StateChanged{PlayerStatus{PlayerState::playing}}});
    f.drain();
    check(f.controller.snapshot().session == SessionState::stopped, "Cancelled load cannot resume");
    check(f.controller.snapshot().player.state == PlayerState::stopped, "Late readiness ignored");
}
void edits_preserve_active_attempt() {
    // Contract: edits publish a coherent playlist and traversal without restarting the decoder.
    Fixture f;
    f.start();
    const auto old = f.controller.snapshot();
    f.command(EditCommand{InsertMedia{1, LocalFile{test::absolute_path("music/c.mp3")}}});
    auto state = f.controller.snapshot();
    check(state.order == std::vector<ItemId>{1, 3, 2}, "Pending order reflects insertion");
    check(state.token == old.token, "Insertion preserves token");
    check(old.playlist->size() == 2, "Old snapshot unchanged");
    f.command(EditCommand{MoveEntry{2, 1}});
    check(f.controller.snapshot().order == std::vector<ItemId>{1, 2, 3}, "Pending reorder");
    f.command(EditCommand{RemoveEntry{1}});
    state = f.controller.snapshot();
    check(state.current == 1 && state.token == old.token, "Removed current finishes");
    check(state.order == std::vector<ItemId>{2, 3},
          "Sequential publication has no historical slots");
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().current == 2, "EOF advances to surviving item");
}

void replacement_and_metadata() {
    // Contract: replacing a locator retires its identity, not the current decoder attempt;
    // delayed metadata must never be applied to the replacement.
    Fixture f;
    f.start();
    const auto token = *f.controller.snapshot().token;
    f.command(EditCommand{ConfigureMedia{1, LocalFile{test::absolute_path("music/new.mp3")}}});
    check(f.controller.snapshot().playlist->at(0)->id == 3, "Replacement has fresh ID");
    f.player->discover_metadata(Metadata{"Old title"});
    f.drain();
    check(f.controller.snapshot().playlist->at(0)->metadata.title.empty(), "Old metadata ignored");
    f.command(Select{3});
    f.player->deliver_delayed({token, MetadataDiscovered{Metadata{"Stale title"}}});
    f.player->discover_metadata(Metadata{"New title"});
    f.drain();
    check(f.controller.snapshot().playlist->at(0)->metadata.title == "New title",
          "Current metadata applied");
    f.command(EditCommand{UpdateMetadata{3, Metadata{"Title", "Artist", "CC0"}}});
    f.player->discover_metadata(Metadata{"Updated title"});
    f.drain();
    check(f.controller.snapshot().playlist->at(0)->metadata.license == "CC0",
          "Partial backend tags preserve license");
}

void refresh_and_invalid_edits() {
    // Contract: refresh preserves retained IDs; invalid edits leave playback and snapshots intact.
    Fixture f;
    f.start();
    f.command(EditCommand{InsertDirectory{2, test::absolute_path("music/ambient")}});
    f.command(EditCommand{RefreshDirectory{
        3,
        {test::absolute_path("music/ambient/a.mp3"), test::absolute_path("music/ambient/b.mp3")}}});
    f.command(EditCommand{RefreshDirectory{
        3,
        {test::absolute_path("music/ambient/b.mp3"), test::absolute_path("music/ambient/c.mp3")}}});
    const auto before = f.controller.snapshot();
    check(before.order == std::vector<ItemId>{1, 2, 5, 6}, "Retained child ID preserved");
    f.command(EditCommand{RemoveEntry{5}});
    auto after = f.controller.snapshot();
    check(!after.edit_error.empty(), "Invalid child edit reported");
    check(after.playlist == before.playlist && after.token == before.token,
          "Rejected edit leaves active state intact");
    f.command(EditCommand{RemoveEntry{3}});
    f.command(EditCommand{RemoveEntry{2}});
    f.command(EditCommand{RemoveEntry{1}});
    after = f.controller.snapshot();
    check(after.session == SessionState::stopped && !after.token,
          "Empty playlist stops and retires token");
    check(after.edit_error.empty(), "Successful edit clears diagnostic");
    f.command(EditCommand{InsertMedia{0, LocalFile{test::absolute_path("music/other.mp3")}}});
    check(f.controller.snapshot().playlist->at(0)->id == 7, "Removed IDs never reused");
}

void restored_allocator() {
    // Contract: the allocator resumes above the persisted high-water mark, including deleted IDs.
    auto list = std::make_shared<const Playlist>(
        std::vector<Entry>{DirectoryEntry{8, test::absolute_path("music"), {}}});
    PlaybackController controller(list, std::make_unique<MockPlayer>(), {}, 42);
    controller.post(EditCommand{InsertMedia{1, LocalFile{test::absolute_path("music/a.mp3")}}});
    while (controller.step()) {
    }
    check(controller.snapshot().playlist->at(0)->id == 43,
          "Restored allocation continues above watermark");
    check(controller.snapshot().identity_high_water_mark == 43,
          "Watermark exposed for serialization");
    bool rejected = false;
    try {
        PlaybackController invalid(list, std::make_unique<MockPlayer>(), {}, 7);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "Restored watermark below directory ID rejected");
}
void activation_continue_and_gate() {
    // Contract: stream establishment releases a pending active-source start exactly once;
    // losing the stream is not a stop command, and continue mode preserves the attempt.
    Fixture f;
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::continue_playback, ReactivationBehavior::first_item, true}});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().waiting_for_stream && !f.player->request(),
          "Active source waits without loading");
    f.command(SetStreamingEstablished{false});
    check(!f.player->request(), "Stream request is not establishment");
    f.command(SetStreamingEstablished{true});
    const auto token = f.player->request()->token;
    check(!f.controller.snapshot().waiting_for_stream, "Gate released");
    f.player->ready(10s, true);
    f.player->advance(3s);
    f.drain();
    f.command(SetStreamingEstablished{true});
    f.command(SetSourceActive{false});
    f.command(SetStreamingEstablished{false});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().token == token && f.player->status().position == 3s,
          "Continue mode and streaming loss preserve current playback");
}

void activation_cancellation_and_manual_transport() {
    // Contract: deactivation and explicit stop cancel waiting; manual commands bypass the gate.
    Fixture f;
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_and_reactivate, ReactivationBehavior::first_item, true}});
    f.command(SetSourceActive{true});
    f.command(SetSourceActive{false});
    f.command(SetStreamingEstablished{true});
    check(!f.player->request(), "Inactive source cannot start on stream establishment");
    f.command(SetStreamingEstablished{false});
    f.command(SetSourceActive{true});
    f.command(Stop{});
    f.command(SetStreamingEstablished{true});
    check(!f.player->request(), "Manual stop cancels pending automatic start");
    f.command(SetStreamingEstablished{false});
    f.command(Select{2});
    const auto token = f.player->request()->token;
    f.command(SetStreamingEstablished{true});
    check(f.controller.snapshot().current == 2 && f.controller.snapshot().token == token,
          "Manual offline selection is not restarted by streaming");
}

void visibility_pause_resume() {
    // Contract: automatic pause retains the decoder and position; the next visibility cycle
    // also resumes a manually paused attempt.
    Fixture f;
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::pause_and_reactivate, ReactivationBehavior::resume_item}});
    f.command(SetSourceActive{true});
    f.player->ready(10s, true);
    f.player->advance(4s);
    f.drain();
    const auto token = f.player->request()->token;
    f.command(SetSourceActive{false});
    check(f.controller.snapshot().paused_by_visibility &&
              f.player->status().state == PlayerState::paused,
          "Deactivation pauses");
    f.command(SetSourceActive{true});
    check(f.player->status().state == PlayerState::playing && f.player->status().position == 4s &&
              f.controller.snapshot().token == token,
          "Activation resumes same attempt at same position");
    f.controller.post(Pause{});
    f.controller.post(SetSourceActive{false});
    f.controller.post(SetSourceActive{true});
    f.drain();
    check(f.player->status().state == PlayerState::playing &&
              f.controller.snapshot().token == token && f.player->status().position == 4s &&
              !f.controller.snapshot().paused_by_visibility,
          "Visibility policy resumes manual pause, even with queued callbacks");
}

void visibility_loading_and_gated_resume() {
    // Contract: pause during loading is honored; automatic resume waits for streaming.
    Fixture f;
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::pause_and_reactivate, ReactivationBehavior::resume_item, true}});
    f.command(SetStreamingEstablished{true});
    f.command(SetSourceActive{true});
    const auto token = f.player->request()->token;
    f.command(SetSourceActive{false});
    f.player->ready(10s, true);
    f.drain();
    check(f.player->status().state == PlayerState::paused, "Readiness honors visibility pause");
    f.command(SetStreamingEstablished{false});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().waiting_for_stream, "Resume waits for established stream");
    f.command(SetStreamingEstablished{true});
    check(f.player->status().state == PlayerState::playing &&
              f.controller.snapshot().token == token,
          "Resume does not reload");
}

void visibility_stop_and_restart() {
    // Contract: stop-on-inactive retires the token; restart current retains traversal,
    // while restart first constructs a fresh traversal and resets session accounting.
    Fixture f;
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_and_reactivate, ReactivationBehavior::current_item}});
    f.command(SetSourceActive{true});
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    const auto old = f.player->request()->token;
    f.command(SetSourceActive{false});
    check(!f.controller.snapshot().token &&
              f.controller.snapshot().session == SessionState::stopped,
          "Deactivation stops and retires attempt");
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().current == 2 && f.controller.snapshot().token != old &&
              f.controller.snapshot().completed_items == 0,
          "Restart current begins fresh attempt and session");
    f.player->deliver_delayed({old, StateChanged{PlayerStatus{PlayerState::ended}}});
    f.drain();
    check(f.controller.snapshot().current == 2, "Late EOF cannot advance restarted item");
    f.command(SetSourceActive{false});
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_and_reactivate, ReactivationBehavior::first_item}});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().current == 1, "First-item restart begins new traversal");
}

void restart_removed_and_policy_change() {
    // Contract: a removed current occurrence falls back to fresh traversal; disabling
    // a streaming gate releases only a pending activation, not an arbitrary stopped source.
    Fixture f;
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_and_reactivate, ReactivationBehavior::current_item, true}});
    f.command(SetSourceActive{true});
    f.command(Select{2});              // Manual selection bypasses the closed gate.
    f.command(SetSourceActive{false}); // Automatic stop arms reactivation.
    f.command(EditCommand{RemoveEntry{2}});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().waiting_for_stream, "Reactivation is gated");
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_and_reactivate, ReactivationBehavior::current_item, false}});
    check(f.controller.snapshot().current == 1 && f.controller.snapshot().token,
          "Removed selection falls back to first available item");
    f.command(Stop{});
    f.command(SetSourceActive{false});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().token && f.controller.snapshot().current == 1,
          "A later visibility cycle reactivates after manual stop");
    f.command(Stop{});
    f.command(SetLifecyclePolicy{{}});
    check(!f.controller.snapshot().token, "Policy edits while active do not start playback");
}

void visibility_pending_eof() {
    // Contract: EOF queued after deactivation must not leak playback into an inactive
    // source; a replacement load inherits the automatic pause intent.
    Fixture f;
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::pause_and_reactivate, ReactivationBehavior::resume_item}});
    f.command(SetSourceActive{true});
    f.player->ready(10s, true);
    f.drain();
    f.controller.post(SetSourceActive{false});
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().current == 2, "Queued natural EOF advances");
    f.player->ready(10s, true);
    f.drain();
    check(f.player->status().state == PlayerState::paused, "Replacement inherits pause intent");
    f.command(SetSourceActive{true});
    check(f.player->status().state == PlayerState::playing, "Activation resumes replacement");
}

void visibility_reactivation_matrix() {
    // Contract: all sixteen combinations have independent hide/show actions.
    // A paused session retains completion accounting; an automatic stop opens a
    // fresh session. Only Resume retains the paused token and position. Disabled
    // reactivation policies have no effect, even though their choices are retained.
    for (const auto visibility :
         {VisibilityBehavior::stop_and_reactivate, VisibilityBehavior::pause_and_reactivate,
          VisibilityBehavior::continue_playback, VisibilityBehavior::stop_when_inactive}) {
        for (const auto reactivation :
             {ReactivationBehavior::first_item, ReactivationBehavior::current_item,
              ReactivationBehavior::next_item, ReactivationBehavior::resume_item}) {
            Fixture f;
            f.command(EditCommand{
                InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/c.mp3")}}});
            f.command(SetLifecyclePolicy{{visibility, reactivation}});
            f.command(SetSourceActive{true});
            check(f.controller.snapshot().current == 1, "Initial start never skips first item");
            f.player->ready(10s, true);
            f.player->finish();
            f.drain();
            f.player->ready(10s, true);
            f.player->advance(4s);
            f.drain();
            const auto before = f.controller.snapshot();
            check(before.current == 2 && before.completed_items == 1, "Setup second track");

            f.command(SetSourceActive{false});
            f.command(SetSourceActive{false});
            const auto hidden = f.controller.snapshot();
            const bool stops = visibility == VisibilityBehavior::stop_and_reactivate ||
                               visibility == VisibilityBehavior::stop_when_inactive;
            const bool pauses = visibility == VisibilityBehavior::pause_and_reactivate;
            check(hidden.completed_items == 1 && hidden.current == 2,
                  "Hide does not navigate or count a completion");
            check(hidden.token == (stops ? std::nullopt : before.token),
                  "Only stop modes retire the attempt on hide");
            check(hidden.paused_by_visibility == pauses, "Only pause mode owns a visibility hold");
            check(hidden.player.state == (stops    ? PlayerState::stopped
                                          : pauses ? PlayerState::paused
                                                   : PlayerState::playing),
                  "Hide applies selected visibility behavior");

            f.command(SetSourceActive{true});
            const auto shown = f.controller.snapshot();
            f.command(SetSourceActive{true});
            check(f.controller.snapshot().token == shown.token, "Duplicate activation is inert");
            if (!reactivates(visibility)) {
                check(shown.token == hidden.token && shown.current == hidden.current &&
                          shown.completed_items == 1 && shown.player.state == hidden.player.state,
                      "Disabled reactivation does not change hidden state");
            } else {
                const auto expected = reactivation == ReactivationBehavior::first_item  ? 1u
                                      : reactivation == ReactivationBehavior::next_item ? 3u
                                                                                        : 2u;
                const bool resume = pauses && reactivation == ReactivationBehavior::resume_item;
                check(shown.current == expected && shown.token &&
                          (shown.token == before.token) == resume && !shown.paused_by_visibility,
                      "Show applies the selected action with correct token ownership");
                check(shown.completed_items == (stops ? 0u : 1u),
                      "Reactivation never counts a skipped attempt");
                if (!resume)
                    f.player->ready(10s, true);
                f.drain();
                check(f.player->status().state == PlayerState::playing &&
                          f.player->status().position == (resume ? 4s : 0s),
                      "Only actual unpause retains media position");
            }
        }
    }
}

void inactive_policy_reconciliation() {
    // Contract: a changed visibility policy reconciles an already inactive
    // attempt immediately. Switching to Continue releases only our own pause;
    // reactivation edits are consumed on the very next activation, not a second edge.
    Fixture f;
    f.command(SetSourceActive{true});
    f.command(Select{2});
    f.player->ready(10s, true);
    f.player->advance(4s);
    f.drain();
    const auto token = f.controller.snapshot().token;
    f.command(SetSourceActive{false});
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::pause_and_reactivate, ReactivationBehavior::resume_item}});
    check(f.controller.snapshot().paused_by_visibility &&
              f.player->status().state == PlayerState::paused,
          "Changing Continue to Pause while inactive pauses immediately");
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::continue_playback, ReactivationBehavior::resume_item}});
    check(f.controller.snapshot().token == token && f.player->status().position == 4s &&
              f.player->status().state == PlayerState::playing,
          "Changing to Continue releases existing automatic pause without reload");
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_and_reactivate, ReactivationBehavior::current_item}});
    check(!f.controller.snapshot().token, "Changing Continue to Stop while inactive stops now");
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_and_reactivate, ReactivationBehavior::first_item}});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().current == 1 && f.controller.snapshot().token != token,
          "Changed first-item policy applies on the next activation");
    f.command(SetSourceActive{false});
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_when_inactive, ReactivationBehavior::first_item}});
    f.command(SetSourceActive{true});
    check(!f.controller.snapshot().token, "Changing to Stop-only removes the next reactivation");
}

void manual_transport_and_visibility_cycles() {
    // Contract: transport takes effect now, but each new activation applies the
    // selected visibility policy. Resume preserves the token of a paused decoder;
    // stop retires it, so subsequent reactivation is a new attempt.
    for (const auto visibility :
         {VisibilityBehavior::stop_and_reactivate, VisibilityBehavior::pause_and_reactivate,
          VisibilityBehavior::continue_playback, VisibilityBehavior::stop_when_inactive}) {
        for (const auto behavior :
             {ReactivationBehavior::first_item, ReactivationBehavior::current_item,
              ReactivationBehavior::next_item, ReactivationBehavior::resume_item}) {
            Fixture f;
            f.command(SetLifecyclePolicy{{visibility, behavior}});
            f.command(SetSourceActive{true});
            f.player->ready(10s, true);
            f.player->advance(4s);
            f.drain();
            const auto token = f.controller.snapshot().token;
            f.command(Pause{});
            check(f.player->status().state == PlayerState::paused &&
                      f.controller.snapshot().token == token,
                  "Manual pause takes effect while active");
            f.command(SetSourceActive{false});
            f.command(SetSourceActive{true});

            if (reactivates(visibility)) {
                const bool resume = visibility == VisibilityBehavior::pause_and_reactivate &&
                                    behavior == ReactivationBehavior::resume_item;
                check(f.controller.snapshot().token &&
                          (f.controller.snapshot().token == token) == resume &&
                          f.controller.snapshot().current ==
                              (behavior == ReactivationBehavior::next_item ? 2u : 1u),
                      "Reactivation policy supersedes earlier manual pause");
                if (resume)
                    check(f.player->status().position == 4s &&
                              f.player->status().state == PlayerState::playing,
                          "Resume retains paused decoder and position");
            } else if (visibility == VisibilityBehavior::continue_playback) {
                check(f.controller.snapshot().token == token &&
                          f.player->status().state == PlayerState::paused,
                      "Continue leaves manual pause intact");
            } else {
                check(!f.controller.snapshot().token, "Stop-only stops a manually paused item");
            }

            // Use a known checkpoint so Next has a surviving successor.
            f.command(Select{1});
            const auto selected = f.controller.snapshot().token;
            f.command(Stop{});
            check(!f.controller.snapshot().token, "Manual stop takes effect while active");
            f.command(SetSourceActive{false});
            f.command(SetSourceActive{true});
            if (reactivates(visibility)) {
                check(f.controller.snapshot().token && f.controller.snapshot().token != selected &&
                          f.controller.snapshot().current ==
                              (behavior == ReactivationBehavior::next_item ? 2u : 1u),
                      "Visibility cycle starts a fresh attempt after manual stop");
            } else {
                check(!f.controller.snapshot().token, "Nonreactivating modes leave stop intact");
            }
            check(f.controller.snapshot().completed_items == 0,
                  "Transport and visibility never count a skip as EOF");
        }
    }
}

void inactive_reactivation_and_missing_checkpoint() {
    // Contract: stop-only -> either reactivating policy while hidden does not
    // start playback early. Every action can recover a missing selection, including
    // a detached cursor, but ordinary Next exhaustion is tested separately.
    for (const auto visibility :
         {VisibilityBehavior::stop_and_reactivate, VisibilityBehavior::pause_and_reactivate}) {
        for (const auto behavior :
             {ReactivationBehavior::first_item, ReactivationBehavior::current_item,
              ReactivationBehavior::next_item, ReactivationBehavior::resume_item}) {
            for (const bool remove_checkpoint : {false, true}) {
                Fixture f;
                f.command(SetLifecyclePolicy{{VisibilityBehavior::stop_when_inactive, behavior}});
                f.command(SetSourceActive{true});
                // Remove the final occurrence, not the first: advancing from a
                // detached cursor would exhaust rather than find the earlier file.
                f.command(Select{remove_checkpoint ? 2u : 1u});
                f.command(SetSourceActive{false});
                check(!f.controller.snapshot().token, "Stop-only retires the decoder");
                if (remove_checkpoint)
                    f.command(EditCommand{RemoveEntry{2}});
                f.command(SetLifecyclePolicy{{visibility, behavior}});
                check(!f.controller.snapshot().token, "Hidden policy edit does not load");
                f.command(SetSourceActive{true});
                check(f.controller.snapshot().token &&
                          f.controller.snapshot().current ==
                              (!remove_checkpoint && behavior == ReactivationBehavior::next_item
                                   ? 2u
                                   : 1u),
                      "Next activation uses latest policy or starts first surviving item");
            }

            Fixture empty(true);
            empty.command(SetLifecyclePolicy{{VisibilityBehavior::stop_when_inactive, behavior}});
            empty.command(SetSourceActive{true});
            empty.command(Stop{}); // No playback checkpoint and no initial-start eligibility.
            empty.command(SetSourceActive{false});
            empty.command(SetLifecyclePolicy{{visibility, behavior}});
            empty.command(SetSourceActive{true});
            check(!empty.controller.snapshot().token, "Empty reactivation is safe");
            empty.command(SetSourceActive{false});
            empty.command(EditCommand{
                InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/a.mp3")}}});
            empty.command(EditCommand{
                InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/b.mp3")}}});
            empty.command(SetSourceActive{true});
            check(empty.controller.snapshot().token && empty.controller.snapshot().current == 1,
                  "A missing checkpoint falls back to fresh traversal, not the second item");
        }
    }
}

void hidden_transport_and_gate_reactivation() {
    // Contract: manual actions while hidden remain effective until activation.
    // A gate blocks automatic reactivation; manual stop cancels this pending edge,
    // not future edges. Duplicate facts do not restart a manually stopped source.
    Fixture f;
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::pause_and_reactivate, ReactivationBehavior::next_item, true}});
    f.command(SetStreamingEstablished{true});
    f.command(SetSourceActive{true});
    f.command(SetSourceActive{false});
    f.command(Select{1});
    const auto selected = f.controller.snapshot().token;
    f.command(SetStreamingEstablished{false});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().token == selected && f.controller.snapshot().waiting_for_stream,
          "Reactivation after off-scene navigation is gated");
    f.command(Stop{});
    f.command(SetStreamingEstablished{true});
    f.command(SetSourceActive{true});
    check(!f.controller.snapshot().token, "Stop cancels only the current pending activation");
    f.command(SetSourceActive{false});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().token && f.controller.snapshot().current == 2,
          "A new activation uses Next after the stopped checkpoint");

    f.command(SetSourceActive{false});
    f.command(Select{1});
    f.command(Pause{});
    const auto paused = f.controller.snapshot().token;
    f.player->ready(10s, true);
    f.drain();
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::pause_and_reactivate, ReactivationBehavior::resume_item, true}});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().token == paused &&
              f.player->status().state == PlayerState::playing,
          "Resume honors a manually paused off-scene attempt");
}

void reactivation_next_traversal() {
    // Contract: Next uses committed shuffle history and ordinary loop/exhaustion
    // rules. A visibility skip is never EOF, including when it exhausts traversal.
    Fixture f;
    f.command(
        EditCommand{InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/c.mp3")}}});
    f.command(SetPlaybackPolicy{{true, false, 1}});
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::pause_and_reactivate, ReactivationBehavior::next_item}});
    f.command(SetSourceActive{true});
    const auto order = f.controller.snapshot().order;
    for (auto expected : {order[1], order[2]}) {
        f.command(SetSourceActive{false});
        f.command(SetSourceActive{true});
        check(f.controller.snapshot().current == expected &&
                  f.controller.snapshot().order == order &&
                  f.controller.snapshot().completed_items == 0,
              "Visibility Next follows shuffled sequence without consuming limit");
    }
    f.command(SetSourceActive{false});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().session == SessionState::stopped &&
              f.controller.snapshot().completed_items == 0 && !f.controller.snapshot().token,
          "Nonlooping visibility Next at end stops rather than completes");

    Fixture loop;
    loop.command(SetPlaybackPolicy{{false, true, 1}});
    loop.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_and_reactivate, ReactivationBehavior::next_item}});
    loop.command(SetSourceActive{true});
    loop.command(Select{2});
    loop.command(SetSourceActive{false});
    loop.command(SetSourceActive{true});
    check(loop.controller.snapshot().current == 1 && loop.controller.snapshot().token &&
              loop.controller.snapshot().completed_items == 0,
          "Looping visibility Next wraps without consuming limit");
}

void gated_reactivation_uses_latest_policy() {
    // Contract: a paused reactivation waits for an established stream; changes
    // to its action while gated are used once, and disabling reactivation cancels it.
    Fixture f;
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::pause_and_reactivate, ReactivationBehavior::resume_item, true}});
    f.command(SetStreamingEstablished{true});
    f.command(SetSourceActive{true});
    f.player->ready(10s, true);
    f.drain();
    const auto token = f.controller.snapshot().token;
    f.command(SetSourceActive{false});
    f.command(SetStreamingEstablished{false});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().waiting_for_stream, "Reactivation waits for stream");
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::pause_and_reactivate, ReactivationBehavior::next_item, true}});
    check(f.controller.snapshot().token == token && f.controller.snapshot().waiting_for_stream,
          "Reactivation edit does not bypass stream gate");
    f.command(SetSourceActive{false});
    f.command(SetStreamingEstablished{true});
    check(f.controller.snapshot().token == token && f.controller.snapshot().paused_by_visibility,
          "Stream while hidden cannot consume reactivation");
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().current == 2 && f.controller.snapshot().token != token,
          "Latest gated action is applied exactly once");
    f.command(SetSourceActive{false});
    f.command(SetStreamingEstablished{false});
    f.command(SetSourceActive{true});
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_when_inactive, ReactivationBehavior::next_item, true}});
    f.command(SetStreamingEstablished{true});
    check(!f.controller.snapshot().waiting_for_stream && f.controller.snapshot().current == 2 &&
              !f.controller.snapshot().paused_by_visibility,
          "Disabling reactivation cancels pending next and relinquishes automatic pause");
}

void initial_and_terminal_activation() {
    // Contract: an empty source retains its first-start eligibility until it has
    // playable media; Continue still auto-starts once. Subsequent reactivation is
    // determined by the policy on a new rising edge, never by natural EOF itself.
    Fixture empty(true);
    empty.command(SetSourceActive{true});
    empty.command(
        EditCommand{InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/a.mp3")}}});
    check(!empty.controller.snapshot().token, "Editing an empty active source does not autoplay");
    empty.command(SetSourceActive{false});
    empty.command(SetSourceActive{true});
    check(empty.controller.snapshot().current == 1 && empty.controller.snapshot().token,
          "First configured activation starts even in Continue mode");
    empty.player->ready(10s, true);
    empty.player->finish();
    empty.drain();
    empty.command(SetSourceActive{false});
    empty.command(SetSourceActive{true});
    check(empty.controller.snapshot().session == SessionState::completed,
          "Continue mode does not resurrect completed sessions on show");

    Fixture f;
    f.command(SetPlaybackPolicy{{false, false, 1}});
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::stop_and_reactivate, ReactivationBehavior::first_item}});
    f.command(SetSourceActive{true});
    f.player->ready(10s, true);
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().session == SessionState::completed, "Limit reached naturally");
    f.command(SetSourceActive{false});
    f.command(SetSourceActive{true});
    check(f.controller.snapshot().current == 1 && f.controller.snapshot().token &&
              f.controller.snapshot().completed_items == 0,
          "A later visibility cycle starts fresh after visible natural completion");
}

void timing_seek_and_edits() {
    // Contract: decoder timeline wins over tags; seeking, pausing and removing
    // the active occurrence do not invalidate its remaining time.
    Fixture f;
    Metadata a, b;
    a.duration = 12s;
    b.duration = 20s;
    f.command(EditCommand{UpdateMetadata{1, a}});
    f.command(EditCommand{UpdateMetadata{2, b}});
    f.command(Start{});
    check(f.controller.snapshot().timing.session_remaining.value == 32s, "Loading estimate");
    f.player->ready(10s, true);
    f.drain();
    f.command(Seek{4s});
    auto t = f.controller.snapshot().timing;
    check(t.elapsed == 4s && t.duration == 10s && t.track_remaining.value == 6s &&
              t.session_remaining.value == 26s,
          "Seek changes both estimates");
    f.command(Pause{});
    f.player->advance(2s);
    f.drain();
    check(f.controller.snapshot().timing.session_remaining.value == 26s, "Pause freezes estimate");
    f.command(EditCommand{RemoveEntry{1}});
    check(f.controller.snapshot().timing.session_remaining.value == 26s,
          "Removed active track still counts");
    f.command(Resume{});
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().timing.session_remaining.value == 20s, "Next load uses tags");
    f.player->ready(20s, true);
    f.player->finish();
    f.drain();
    check(f.controller.snapshot().timing.session_remaining.value == 0ms, "Completed is zero");
    f.command(Stop{});
    check(f.controller.snapshot().timing.session_remaining.kind == EstimateKind::unavailable,
          "Stopped is unavailable");
}

void timing_live_limit_and_stale_seek() {
    // Contract: Live limits change the planned suffix immediately; stale
    // old-token position notifications cannot affect the current track or estimates.
    Fixture f;
    Metadata b;
    b.duration = 20s;
    f.command(EditCommand{UpdateMetadata{2, b}});
    f.start();
    const auto old = f.player->request()->token;
    f.command(SetPlaybackPolicy{{false, false, 1}});
    check(f.controller.snapshot().timing.session_remaining.value == 10s,
          "Live limit truncates suffix");
    f.command(Next{});
    f.player->ready(20s, true);
    f.drain();
    f.player->deliver_delayed({old, StateChanged{{PlayerState::playing, 9s, 10s, true}}});
    f.drain();
    check(f.controller.snapshot().timing.elapsed == 0ms &&
              f.controller.snapshot().timing.session_remaining.value == 20s,
          "Old seek status cannot change current time");
}

void explicit_shuffle_jump() {
    // Contract: double-clicking history releases the suffix without resetting the
    // active session completion budget; Previous still follows established history.
    Fixture f;
    for (ItemId id = 3; id <= 7; ++id)
        f.command(EditCommand{
            InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/extra.mp3")}}});
    f.command(SetPlaybackPolicy{{true, false, 5}});
    f.start();
    f.player->finish();
    f.drain();
    f.command(Next{});
    f.command(Next{});
    const auto before = f.controller.snapshot();
    const auto favorite = before.order[1];
    f.command(Select{favorite});
    const auto after = f.controller.snapshot();
    check(after.current == favorite && after.token != before.token && after.completed_items == 1,
          "Explicit selection loads a fresh attempt and preserves completion count");
    check(after.order[0] == before.order[0] && after.order[1] == favorite,
          "Prefix through favorite retained");
    auto sorted = after.order;
    std::sort(sorted.begin(), sorted.end());
    check(sorted == std::vector<ItemId>{1, 2, 3, 4, 5, 6, 7}, "No candidates lost or duplicated");
    f.command(Previous{});
    check(f.controller.snapshot().current == before.order[0], "Previous retains prefix");
    f.command(Next{});
    check(f.controller.snapshot().current == favorite, "Next follows retained prefix");
}

void timing_shuffle_and_history() {
    // Contract: use actual traversal, not configured order; moving backwards
    // includes surviving historical successors, but never removed identities.
    Fixture f;
    f.command(EditCommand{InsertMedia{2, LocalFile{test::absolute_path("music/c.mp3")}}});
    const auto duration = [](ItemId id) {
        return Milliseconds{static_cast<long long>(id) * 11000};
    };
    for (ItemId id = 1; id <= 3; ++id) {
        Metadata metadata;
        metadata.duration = duration(id);
        f.command(EditCommand{UpdateMetadata{id, metadata}});
    }
    f.command(SetPlaybackPolicy{{true, false, 2}});
    f.command(Start{});
    const auto start = f.controller.snapshot();
    check(start.timing.session_remaining.value ==
              duration(start.order[0]) + duration(start.order[1]),
          "Limit follows actual shuffle order");
    f.command(Next{});
    f.command(SetPlaybackPolicy{{true, false, std::nullopt}});
    f.command(Previous{});
    check(f.controller.snapshot().timing.session_remaining.value == 66s,
          "History successors count after moving backwards");
    f.command(EditCommand{RemoveEntry{start.order[1]}});
    check(f.controller.snapshot().timing.session_remaining.value == 66s - duration(start.order[1]),
          "Removed history is excluded from remaining time");
}

void timing_removed_metadata_and_waiting() {
    // Contract: unknown metadata can become known during a retained attempt;
    // waiting or failing is not natural completion.
    Fixture f;
    Metadata a, b;
    a.duration = 10s;
    b.duration = 20s;
    f.command(EditCommand{UpdateMetadata{1, a}});
    f.command(EditCommand{UpdateMetadata{2, b}});
    f.command(SetLifecyclePolicy{
        {VisibilityBehavior::continue_playback, ReactivationBehavior::first_item, true}});
    f.command(SetSourceActive{true});
    auto state = f.controller.snapshot();
    check(state.waiting_for_stream &&
              state.timing.session_remaining.kind == EstimateKind::unavailable,
          "Waiting is not an active countdown");
    f.command(SetStreamingEstablished{true});
    f.player->ready(std::nullopt, false);
    f.drain();
    check(f.controller.snapshot().timing.session_remaining.value == 30s,
          "Metadata fallback on unknown backend duration");
    f.command(EditCommand{RemoveEntry{1}});
    check(f.controller.snapshot().timing.session_remaining.value == 30s,
          "Fallback survives removal");
    a.duration = 15s;
    f.player->discover_metadata(a);
    f.drain();
    state = f.controller.snapshot();
    check(state.timing.session_remaining.value == 35s && !state.playlist->index_of(1),
          "Late current-attempt duration updates timing without resurrecting item");
    f.player->fail("First failed");
    f.drain();
    check(f.controller.snapshot().timing.session_remaining.value == 20s,
          "Failure skips old duration");
    f.player->fail("Second failed");
    f.drain();
    check(f.controller.snapshot().timing.session_remaining.kind == EstimateKind::unavailable,
          "Failure is not a zero countdown");
}

void queued_ui_commands() {
    // Contract: append resolves at execution; guarded seeks cannot affect a new attempt.
    Fixture f;
    f.controller.post(
        EditCommand{InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/c.mp3")}}});
    f.controller.post(
        EditCommand{InsertMedia{std::nullopt, LocalFile{test::absolute_path("music/d.mp3")}}});
    f.drain();
    auto state = f.controller.snapshot();
    check(state.playlist->at(2)->id == 3 && state.playlist->at(3)->id == 4,
          "Queued append retains order");
    f.start();
    const auto old = f.controller.snapshot().token;
    f.command(Seek{3s, old});
    check(f.controller.snapshot().player.position == 3s, "Current attempt accepts seek");
    f.player->finish();
    f.controller.post(Seek{5s, old});
    f.drain();
    f.player->ready(10s, true);
    f.drain();
    check(f.controller.snapshot().current == 2 && f.controller.snapshot().player.position == 0ms,
          "Old gesture cannot seek replacement");
}
void next_load_options() {
    // Contract: decoder options are next-load settings; current speed is retained in timing.
    Fixture f;
    Metadata metadata;
    metadata.duration = 20s;
    f.command(EditCommand{UpdateMetadata{2, metadata}});
    f.start();
    const auto token = f.controller.snapshot().token;
    f.command(SetPlayerOptions{{true, true, 200}});
    auto state = f.controller.snapshot();
    check(state.token == token && f.player->request()->options.speed_percent == 100,
          "Current decoder is unchanged");
    check(state.player_options.speed_percent == 200 && state.timing.track_remaining.value == 10s &&
              state.timing.session_remaining.value == 20s,
          "Current and future speed differ in timing");
    f.command(SetPlayerOptions{{false, false, 0}});
    check(!f.controller.snapshot().policy_error.empty() &&
              f.controller.snapshot().player_options.speed_percent == 200,
          "Zero speed rejected");
    f.player->finish();
    f.drain();
    check(f.player->request()->options.speed_percent == 200 &&
              f.player->request()->options.hardware_decoding,
          "New load uses settings");
}

} // namespace

int main() {
    struct Test {
        const char* name;
        void (*run)();
    };
    const Test tests[] = {
        {"All visibility and reactivation combinations", visibility_reactivation_matrix},
        {"Immediate reconciliation of inactive lifecycle policies", inactive_policy_reconciliation},
        {"Manual transport applies now; visibility policies apply on later edges",
         manual_transport_and_visibility_cycles},
        {"Inactive reactivation and missing checkpoint",
         inactive_reactivation_and_missing_checkpoint},
        {"Hidden transport and gated reactivation", hidden_transport_and_gate_reactivation},
        {"Visibility next respects shuffle, loop and exhaustion", reactivation_next_traversal},
        {"Gated reactivation consumes latest policy once", gated_reactivation_uses_latest_policy},
        {"Initial and terminal activation remain distinct", initial_and_terminal_activation},
        {"Only committed configuration changes request saves", committed_configuration_revisions},
        {"Queued append and attempt-scoped seek", queued_ui_commands},
        {"Next-load decoder options and mixed-speed estimates", next_load_options},
        {"Explicit shuffled selection releases future history", explicit_shuffle_jump},
        {"Timing follows actual shuffled traversal and surviving history",
         timing_shuffle_and_history},
        {"Timing retains removed metadata and distinguishes waiting and failure",
         timing_removed_metadata_and_waiting},
        {"Timing follows seeks, pause and live edits", timing_seek_and_edits},
        {"Timing follows live limits and rejects obsolete positions",
         timing_live_limit_and_stale_seek},
        {"Activation gate and continue behavior", activation_continue_and_gate},
        {"Activation cancellation and manual transport",
         activation_cancellation_and_manual_transport},
        {"Visibility pause and resume retain attempt", visibility_pause_resume},
        {"Loading pause and gated resume", visibility_loading_and_gated_resume},
        {"Visibility stop and restart policies", visibility_stop_and_restart},
        {"Removed restart target and live gate policy", restart_removed_and_policy_change},
        {"Queued EOF inherits visibility pause", visibility_pending_eof},
        {"Shuffle policy and live edits preserve history", shuffle_policy_and_live_edits},
        {"Sequential selection, skip timing and mode changes",
         sequential_selection_limit_and_mode_changes},
        {"Loop and completion limit compose", loop_and_completion_limit},
        {"Shuffled limit and manual navigation", shuffled_limit_and_manual_navigation},
        {"Loop failure exhaustion is bounded across refresh",
         failure_exhaustion_with_loop_and_refresh},
        {"Recovery wrap and successful EOF reset", recovery_wraps_once_and_eof_resets_episode},
        {"Live limit and failure accounting", live_limit_and_failure_accounting},
        {"Mixed outcomes distinguish final EOF from final failure",
         terminal_outcomes_after_mixed_results},
        {"Manual retry and removed candidates", manual_retry_and_removed_candidates},
        {"Edits preserve active playback and reconcile pending order",
         edits_preserve_active_attempt},
        {"Replacement and metadata respect occurrence identity", replacement_and_metadata},
        {"Refresh, invalid edits and empty playlist behavior", refresh_and_invalid_edits},
        {"Restored identity allocator respects high-water mark", restored_allocator},
        {"Natural playback advances and completes exactly once", start_and_natural_completion},
        {"Session completion is an immutable reason-bearing fact",
         completion_notification_contract},
        {"Accepted unverified completions retain session provenance",
         unverified_completion_provenance},
        {"Default rejection of unverified ends has bounded failure recovery",
         rejected_unverified_ends_are_bounded_failures},
        {"Stop invalidates the attempt and rejects late EOF", stop_and_stale_events},
        {"Selection, history and transport remain independent", selection_and_transport},
        {"Failure and duplicate terminal notifications are one outcome",
         failure_and_duplicate_terminal_events},
        {"Empty playlists and independent source instances", empty_and_isolation},
        {"Cross-thread ingress and cancellation during loading", loading_and_ingress},
    };
    int failures = 0;
    for (const auto& test : tests) {
        try {
            test.run();
            std::cout << "PASS: " << test.name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cerr << "FAIL: " << test.name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
