// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The native tests of what ticket 20 added to the engine: the host's event
// output and freewheel flag, the node park for state calls, the tail of
// the program, the policy of a full note tracker and the debug watchdog;
// and those of ticket 37: the order of the events at one offset and the
// notes behind a node that passes its events on.

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <utility>
#include <vector>

#include "aud_audio_graph.h"
#include "aud_graph_fixture.hpp"
#include "aud_test.hpp"
#include "aud_ump.h"

using namespace aud_test_fixture;

// ############################################################################

AUD_TEST(hands_graph_events_to_the_host_in_order) {
  Fixture f;
  const int32_t emitter = f.node("aud.test.emitter");
  f.commit([&] {
    AUD_CHECK(aud_graph_connect_events(f.graph, AUD_GRAPH_NODE, 0, emitter, 0) == AUD_OK);
    AUD_CHECK(aud_graph_connect_events(f.graph, emitter, 0, AUD_GRAPH_NODE, 0) == AUD_OK);
  });
  aud_graph_start(f.graph);
  AudEvent in[2] = {noteOn(60), noteOn(62)};
  in[0].sample_offset = 10;
  in[1].sample_offset = 5;
  AudEvent out[4];
  AudHostRenderRequest host;
  AUD_CHECK(f.renderHost(256, out, 4, &host, in, 2) == AUD_OK);
  AUD_CHECK(host.num_output_events == 2 && host.dropped_output_events == 0);
  AUD_CHECK(out[0].sample_offset == 5 && aud_ump_note(out[0].words[0]) == 62);
  AUD_CHECK(out[1].sample_offset == 10 && aud_ump_note(out[1].words[0]) == 60);
  AUD_CHECK(out[0].port == 0 && out[0].struct_size == sizeof(AudEvent));
  // Nothing reached the control thread as a notification.
  AUD_CHECK(f.countNotifications(AUD_NOTIFY_EVENT) == 0);
  // A buffer too small drops the rest and says so.
  AUD_CHECK(f.renderHost(256, out, 1, &host, in, 2) == AUD_OK);
  AUD_CHECK(host.num_output_events == 1 && host.dropped_output_events == 1);
  AUD_CHECK(f.countNotifications(AUD_NOTIFY_DIAGNOSTIC, AUD_ERROR_QUEUE_FULL) == 1);
  AUD_CHECK(f.stats().events_dropped == 1);
  // Without an event output the events reach the control thread again.
  AUD_CHECK(f.renderHost(256, nullptr, 0, &host, in, 2) == AUD_OK);
  AUD_CHECK(host.num_output_events == 0);
  AUD_CHECK(f.countNotifications(AUD_NOTIFY_EVENT) == 2);
  // Events at one offset keep their order.
  AudEvent same[3] = {noteOn(1), noteOn(2), noteOn(3)};
  AUD_CHECK(f.renderHost(256, out, 4, &host, same, 3) == AUD_OK);
  AUD_CHECK(host.num_output_events == 3);
  AUD_CHECK(aud_ump_note(out[0].words[0]) == 1 && aud_ump_note(out[1].words[0]) == 2 &&
            aud_ump_note(out[2].words[0]) == 3);
  // Invalid requests.
  AUD_CHECK(aud_graph_render_host(nullptr, &host) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_render_host(f.graph, nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AudHostRenderRequest bad = host;
  bad.request = nullptr;
  AUD_CHECK(aud_graph_render_host(f.graph, &bad) == AUD_ERROR_INVALID_ARGUMENT);
  bad = host;
  bad.output_events = nullptr;
  AUD_CHECK(aud_graph_render_host(f.graph, &bad) == AUD_ERROR_INVALID_ARGUMENT);
  bad = host;
  bad.struct_size = 4;
  AUD_CHECK(aud_graph_render_host(f.graph, &bad) == AUD_ERROR_INVALID_ARGUMENT);
  // Not running: silence and no events.
  aud_graph_stop(f.graph);
  AUD_CHECK(f.renderHost(256, out, 4, &host, in, 2) == AUD_OK);
  AUD_CHECK(host.num_output_events == 0 && f.out[0][0] == 0);
}

AUD_TEST(renders_freewheeling_blocks_for_the_host) {
  Fixture f;
  const int32_t preset = f.node("aud.test.preset");
  Preset* p = g_lastPreset;
  f.commit([&] { f.connect(preset, AUD_GRAPH_NODE); });
  aud_graph_start(f.graph);
  AudHostRenderRequest host;
  AUD_CHECK(f.renderHost(256, nullptr, 0, &host, nullptr, 0, AUD_PROCESS_OFFLINE) == AUD_OK);
  AUD_CHECK(p->flags == AUD_PROCESS_OFFLINE);
  AUD_CHECK(f.renderHost(256, nullptr, 0, &host) == AUD_OK);
  AUD_CHECK(p->flags == 0);
  f.render(256);
  AUD_CHECK(p->flags == 0);
}

AUD_TEST(parks_a_node_for_its_state_calls) {
  Fixture f;
  const int32_t preset = f.node("aud.test.preset");
  Preset* p = g_lastPreset;
  const int32_t osc = f.node(AUD_GRAPH_OSCILLATOR_TYPE_ID);
  unsigned char blob[16];
  size_t size = 0;
  // Refusals.
  AUD_CHECK(aud_graph_node_save_state(f.graph, osc, blob, 16, &size) == AUD_ERROR_UNSUPPORTED);
  AUD_CHECK(aud_graph_node_load_state(f.graph, osc, blob, 4, 3) == AUD_ERROR_UNSUPPORTED);
  AUD_CHECK(aud_graph_node_save_state(f.graph, 99, blob, 16, &size) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_graph_node_load_state(f.graph, 99, blob, 4, 3) == AUD_ERROR_NOT_FOUND);
  AUD_CHECK(aud_graph_node_save_state(f.graph, preset, nullptr, 16, &size) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_node_save_state(f.graph, preset, blob, 16, nullptr) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_node_save_state(nullptr, preset, blob, 16, &size) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_node_load_state(f.graph, preset, nullptr, 4, 3) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_node_load_state(nullptr, preset, blob, 4, 3) == AUD_ERROR_INVALID_ARGUMENT);
  // The size first.
  AUD_CHECK(aud_graph_node_save_state(f.graph, preset, nullptr, 0, &size) == AUD_ERROR_BUFFER_TOO_SMALL);
  AUD_CHECK(size == 4);
  // Not running: straight through.
  float offset = 0.25f;
  std::memcpy(blob, &offset, sizeof(float));
  AUD_CHECK(aud_graph_node_load_state(f.graph, preset, blob, 4, 99) == AUD_ERROR_STATE_VERSION);
  AUD_CHECK(aud_graph_node_load_state(f.graph, preset, blob, 4, kPresetStateVersion) == AUD_OK);
  AUD_CHECK(p->offset == 0.25f && p->loads == 1);
  std::memset(blob, 0, sizeof(blob));
  AUD_CHECK(aud_graph_node_save_state(f.graph, preset, blob, 16, &size) == AUD_OK && size == 4);
  std::memcpy(&offset, blob, sizeof(float));
  AUD_CHECK(offset == 0.25f);
  // Running: the node is parked for the call and renders again afterwards.
  f.commit([&] { f.connect(preset, AUD_GRAPH_NODE); });
  aud_graph_start(f.graph);
  f.render(256);
  AUD_CHECK_NEAR(f.out[0][0], 0.75, 1e-6);  // a 0.5 + offset 0.25
  offset = 0.125f;
  std::memcpy(blob, &offset, sizeof(float));
  AUD_CHECK(aud_graph_node_load_state(f.graph, preset, blob, 4, kPresetStateVersion) == AUD_OK);
  f.render(256);
  AUD_CHECK_NEAR(f.out[0][0], 0.625, 1e-6);
  AUD_CHECK(aud_graph_node_save_state(f.graph, preset, blob, 16, &size) == AUD_OK);
  AUD_CHECK(p->overlaps.load() == 0);
  // A stream keeps rendering while the control thread saves and loads:
  // no state call overlaps a process call, the parked blocks skip the
  // node, and every event sent meanwhile is delivered, but for the notes a
  // seek takes out while they wait.
  p->stateCallNs = 200000;
  std::atomic<bool> stop{false};
  std::atomic<uint32_t> blocks{0};
  const uint32_t callsBefore = p->calls;
  std::thread stream([&] {
    while (!stop.load()) {
      f.render(64);
      blocks.fetch_add(1);
    }
  });
  // Parameters, transport seeks that reset the node, controllers and note
  // pairs go out while the state calls run: none of them may meet a state
  // call, no controller may be lost, and no note may hang.
  const uint32_t control = ccWord(1, 5);
  uint32_t sent = 0;
  const auto send = [&](const AudEvent& event) {
    if (aud_graph_send_event(f.graph, preset, &event, nullptr, 0) == AUD_OK) {
      sent += event.words[0] == control ? 1 : 0;
    }
  };
  std::vector<AudGraphNotification> notifications;
  // Whether a block of the stream met a parked node yet: a loaded machine,
  // Windows above all with its time slices of 15.6 ms, may keep the stream
  // off the processor during all 40 rounds of 200 us; then more rounds run,
  // 400 at most (ticket 38).
  const auto anyPostponed = [&] {
    for (const AudGraphNotification& n : notifications) {
      if (n.type == AUD_NOTIFY_DIAGNOSTIC && n.code == AUD_ERROR_STATE) return true;
    }
    return false;
  };
  for (int i = 0; i < 40 || (i < 400 && !anyPostponed()); ++i) {
    AUD_CHECK(aud_graph_node_save_state(f.graph, preset, blob, 16, &size) == AUD_OK);
    AUD_CHECK(aud_graph_node_load_state(f.graph, preset, blob, 4, kPresetStateVersion) == AUD_OK);
    for (int k = 0; k < 10; ++k) {
      send(noteOn(60 + k));
      AUD_CHECK(aud_graph_set_param(f.graph, preset, 1, static_cast<float>(k), 0) == AUD_OK);
      send(aud_event_ump(&control, 1, 0, 0));
      send(noteOff(60 + k));
    }
    AUD_CHECK(f.request(AUD_TRANSPORT_REQUEST_SEEK, 0, i * AUD_BEAT_FACTOR) == AUD_OK);
    const std::vector<AudGraphNotification> batch = f.takeAll();
    notifications.insert(notifications.end(), batch.begin(), batch.end());
  }
  stop.store(true);
  stream.join();
  AUD_CHECK(blocks.load() > p->calls - callsBefore);
  // The commands sent after the last block of the stream are still queued.
  for (int i = 0; i < 4; ++i) f.render(64);
  AUD_CHECK(p->overlaps.load() == 0);
  AUD_CHECK(sent > 0 && p->controls == sent && p->held() == 0);
  AUD_CHECK(p->b == 9);  // the value set last
  AUD_CHECK(p->resets > 0);
  const std::vector<AudGraphNotification> rest = f.takeAll();
  notifications.insert(notifications.end(), rest.begin(), rest.end());
  uint32_t postponed = 0;
  for (const AudGraphNotification& n : notifications) {
    if (n.type == AUD_NOTIFY_DIAGNOSTIC && n.code == AUD_ERROR_STATE) {
      AUD_CHECK(n.node == preset);
      postponed += n.count;
    }
  }
  AUD_CHECK(f.stats().events_dropped == 0);
  AUD_CHECK(f.stats().notifications_dropped == 0);
  AUD_CHECK(postponed > 0);
  p->stateCallNs = 0;
  // A removed node refuses.
  f.commit([&] { aud_graph_remove_node(f.graph, preset); });
  AUD_CHECK(aud_graph_node_save_state(f.graph, preset, blob, 16, &size) == AUD_ERROR_RETIRED);
  AUD_CHECK(aud_graph_node_load_state(f.graph, preset, blob, 4, kPresetStateVersion) == AUD_ERROR_RETIRED);
}

AUD_TEST(reports_the_tail_of_the_program) {
  Fixture f;
  AUD_CHECK(aud_graph_output_tail(f.graph) == 0);
  AUD_CHECK(aud_graph_output_tail(nullptr) == 0);
  const int32_t osc = steadyOscillator(f);
  const int32_t delay = f.node("aud.test.delay");
  f.commit([&] {
    f.connect(osc, delay);
    f.connect(delay, AUD_GRAPH_NODE);
  });
  AUD_CHECK(aud_graph_output_latency(f.graph) == 100);
  AUD_CHECK(aud_graph_output_tail(f.graph) == 100);
  // The tail of the first delay still travels through the second one.
  const int32_t delay2 = f.node("aud.test.delay");
  f.commit([&] {
    aud_graph_disconnect(f.graph, delay, 0, AUD_GRAPH_NODE, 0);
    f.connect(delay, delay2);
    f.connect(delay2, AUD_GRAPH_NODE);
  });
  AUD_CHECK(aud_graph_output_latency(f.graph) == 200);
  AUD_CHECK(aud_graph_output_tail(f.graph) == 200);
  // A feedback node with a delay line of 512 frames; its output is delayed
  // by 200 frames to line up with the delay chain, so its tail reaches the
  // output that much later.
  const uint32_t one = 1;
  AudNodeConfig config{sizeof(AudNodeConfig), 1, &one, 1, &one, 512, 0};
  const int32_t feedback = f.node(AUD_GRAPH_FEEDBACK_TYPE_ID, &config);
  f.commit([&] {
    f.connect(delay2, feedback);
    f.connect(feedback, AUD_GRAPH_NODE);
  });
  AUD_CHECK(aud_graph_output_tail(f.graph) == 712);
  // A node that never ends.
  const int32_t infinite = f.node("aud.test.infinite");
  f.commit([&] { f.connect(infinite, AUD_GRAPH_NODE); });
  AUD_CHECK(aud_graph_output_tail(f.graph) == AUD_TAIL_INFINITE);
  // A node whose connection fades out does not count.
  f.commit([&] { aud_graph_disconnect(f.graph, infinite, 0, AUD_GRAPH_NODE, 0); });
  AUD_CHECK(aud_graph_output_tail(f.graph) == 712);
  // A removed node counts until its tail has rendered.
  aud_graph_start(f.graph);
  f.render(256);
  f.commit([&] { aud_graph_remove_node(f.graph, feedback); });
  AUD_CHECK(aud_graph_output_tail(f.graph) == 712);
  for (int i = 0; i < 4; ++i) f.render(256);
  AUD_CHECK(f.countNotifications(AUD_NOTIFY_NODE_DONE) == 1);
  AUD_CHECK(aud_graph_output_tail(f.graph) == 200);
  // A tail that follows what a node loaded after its prepare, like the
  // release of the sampler (ticket 25), counts from the next commit on.
  g_delayTail = 1000;
  AUD_CHECK(aud_graph_output_tail(f.graph) == 200);
  f.commit([] {});
  AUD_CHECK(aud_graph_output_tail(f.graph) == 1100);
}

AUD_TEST(drops_a_note_on_the_tracker_cannot_hold_and_closes_the_rest) {
  Fixture f;
  const int32_t recorder = f.node("aud.test.recorder");
  f.commit([&] { f.connect(recorder, AUD_GRAPH_NODE); });
  aud_graph_start(f.graph);
  // 256 distinct notes fill the tracker; the 257th is dropped.
  for (uint32_t i = 0; i < 257; ++i) {
    const AudEvent on = noteOn(i % 128, 100, 0, i / 128);
    AUD_CHECK(aud_graph_send_event(f.graph, recorder, &on, nullptr, 0) == AUD_OK);
  }
  f.render(256);
  AUD_CHECK(g_records.size() == 256);
  AUD_CHECK(f.stats().events_dropped == 1);
  AUD_CHECK(f.stats().events_delivered == 256);
  bool reported = false;
  for (const AudGraphNotification& n : f.takeAll()) {
    if (n.type == AUD_NOTIFY_DIAGNOSTIC && n.code == AUD_ERROR_CAPACITY &&
        n.node == recorder && n.count == 1) {
      reported = true;
    }
  }
  AUD_CHECK(reported);
  // A note off frees a slot for the next note on.
  const AudEvent off = noteOff(5);
  const AudEvent on = noteOn(0, 100, 0, 2);
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &off, nullptr, 0) == AUD_OK);
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &on, nullptr, 0) == AUD_OK);
  f.render(256);
  AUD_CHECK(g_records.size() == 258);
  // Removing the node closes every tracked note: 256 note offs.
  g_records.clear();
  f.commit([&] { aud_graph_remove_node(f.graph, recorder); });
  f.render(256);
  uint32_t offs = 0;
  for (const Record& r : g_records) {
    if (aud_ump_is_note_off(r.word0, 0)) offs += 1;
  }
  AUD_CHECK(offs == 256);
}

AUD_TEST(watchdog_counts_allocations_on_the_realtime_thread) {
  AUD_CHECK(aud_graph_watchdog_enabled() == 1);
  Fixture f;
  const int32_t allocator = f.node("aud.test.allocator");
  f.commit([&] { f.connect(allocator, AUD_GRAPH_NODE); });
  aud_graph_start(f.graph);
  aud_graph_watchdog_reset();
  f.render(256);
  f.render(256);
  const AudGraphStats s = f.stats();
  // new, delete, alloc, free and log: at least five hits per block.
  AUD_CHECK(s.realtime_violations >= 10);
  AUD_CHECK(aud_graph_watchdog_violations() == s.realtime_violations);
  uint32_t kinds = 0;
  uint32_t reports = 0;
  uint64_t counted = 0;
  for (const AudGraphNotification& n : f.takeAll()) {
    if (n.type != AUD_NOTIFY_DIAGNOSTIC ||
        n.code != AUD_GRAPH_ERROR_REALTIME_VIOLATION) {
      continue;
    }
    reports += 1;
    counted += n.count;
    kinds |= static_cast<uint32_t>(n.value);
    AUD_CHECK(n.node == 0 && n.count >= 5);
  }
  AUD_CHECK(reports == 2 && counted == s.realtime_violations);
  AUD_CHECK(kinds == (AUD_GRAPH_VIOLATION_NEW | AUD_GRAPH_VIOLATION_DELETE |
                      AUD_GRAPH_VIOLATION_ALLOC | AUD_GRAPH_VIOLATION_FREE |
                      AUD_GRAPH_VIOLATION_LOG));
  aud_graph_reset_stats(f.graph);
  AUD_CHECK(f.stats().realtime_violations == 0);
  aud_graph_watchdog_reset();
  AUD_CHECK(aud_graph_watchdog_violations() == 0);
  // The reference chain stays clean.
  Fixture g;
  const int32_t osc = steadyOscillator(g);
  const int32_t filter = g.node(AUD_GRAPH_FILTER_TYPE_ID);
  g.commit([&] {
    g.connect(osc, filter);
    g.connect(filter, AUD_GRAPH_NODE);
  });
  aud_graph_start(g.graph);
  for (int i = 0; i < 10; ++i) g.render(256);
  AUD_CHECK(g.stats().realtime_violations == 0);
  AUD_CHECK(aud_graph_watchdog_violations() == 0);
}

AUD_TEST(keeps_a_short_note_in_order_and_retriggers_a_sounding_one) {
  Fixture f;
  const int32_t recorder = f.node("aud.test.recorder");
  f.commit([&] { f.connect(recorder, AUD_GRAPH_NODE); });
  aud_graph_start(f.graph);
  f.render(256);
  // A note on and its own note off in one block, on a pitch that is
  // silent: they keep their order - swapped, the note would hang.
  const AudEvent on = noteOn(60);
  const AudEvent off = noteOff(60);
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &on, nullptr, 0) == AUD_OK);
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &off, nullptr, 0) == AUD_OK);
  f.render(256);
  AUD_CHECK(g_records.size() == 2);
  AUD_CHECK(aud_ump_is_note_on(g_records[0].word0, 0) &&
            aud_ump_is_note_off(g_records[1].word0, 0));
  // A sounding pitch retriggers: the note off of the earlier note goes
  // first, although the next note on was queued before it.
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &on, nullptr, 0) == AUD_OK);
  f.render(256);
  g_records.clear();
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &on, nullptr, 0) == AUD_OK);
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &off, nullptr, 0) == AUD_OK);
  f.render(256);
  AUD_CHECK(g_records.size() == 2);
  AUD_CHECK(aud_ump_is_note_off(g_records[0].word0, 0) &&
            aud_ump_is_note_on(g_records[1].word0, 0));
  // Two notes of a sounding pitch in one block, as late events bring them
  // all to the block start: only the first note off closes the earlier
  // note, the second keeps its place behind the note on it belongs to.
  g_records.clear();
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &off, nullptr, 0) == AUD_OK);
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &on, nullptr, 0) == AUD_OK);
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &off, nullptr, 0) == AUD_OK);
  f.render(256);
  AUD_CHECK(g_records.size() == 3);
  AUD_CHECK(aud_ump_is_note_off(g_records[0].word0, 0) &&
            aud_ump_is_note_on(g_records[1].word0, 0) &&
            aud_ump_is_note_off(g_records[2].word0, 0));
  // The next block closes the pitch afresh.
  g_records.clear();
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &on, nullptr, 0) == AUD_OK);
  f.render(256);
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &on, nullptr, 0) == AUD_OK);
  AUD_CHECK(aud_graph_send_event(f.graph, recorder, &off, nullptr, 0) == AUD_OK);
  f.render(256);
  AUD_CHECK(g_records.size() == 3);
  AUD_CHECK(aud_ump_is_note_off(g_records[1].word0, 0) &&
            aud_ump_is_note_on(g_records[2].word0, 0));
}

AUD_TEST(keeps_the_events_of_a_render_request_at_one_offset_in_order) {
  Fixture f;
  const int32_t recorder = f.node("aud.test.recorder");
  f.commit([&] {
    AUD_CHECK(aud_graph_connect_events(f.graph, AUD_GRAPH_NODE, 0, recorder,
                                       0) == AUD_OK);
  });
  aud_graph_start(f.graph);
  f.render(256);
  // The first word of every event the recorder received, in its order.
  const auto received = [] {
    std::vector<uint32_t> words;
    for (const Record& r : g_records) words.push_back(r.word0);
    return words;
  };
  // The start of a song on 16 MIDI channels, all at offset 0 (ticket 37):
  // a bank select - CC 0, then CC 32 - before its program change, then the
  // first note. The controllers and program changes keep their order, the
  // note ons follow in theirs; the table sorts 64 events of one offset.
  std::vector<AudEvent> song;
  std::vector<uint32_t> expected;
  std::vector<uint32_t> notes;
  for (uint32_t channel = 0; channel < 16; ++channel) {
    const uint32_t words[3] = {ccWord(0, 1, channel),
                               ccWord(32, channel, channel),
                               aud_ump_midi1_word(0, 0xC0 | channel, 5, 0)};
    for (const uint32_t& word : words) {
      song.push_back(aud_event_ump(&word, 1, 0, 0));
      expected.push_back(word);
    }
    song.push_back(noteOn(60 + channel, 100, 0, channel));
    notes.push_back(song.back().words[0]);
  }
  expected.insert(expected.end(), notes.begin(), notes.end());
  AUD_CHECK(f.render(256, nullptr, song.data(),
                     static_cast<uint32_t>(song.size())) == AUD_OK);
  AUD_CHECK(received() == expected);
  // A longer run of 300 control changes at one offset, the same rank all
  // of them, arrives in its order too.
  std::vector<AudEvent> run;
  expected.clear();
  for (uint32_t i = 0; i < 300; ++i) {
    const uint32_t word = ccWord(i % 120, i / 120);
    run.push_back(aud_event_ump(&word, 1, 17, 0));
    expected.push_back(word);
  }
  g_records.clear();
  AUD_CHECK(f.render(256, nullptr, run.data(),
                     static_cast<uint32_t>(run.size())) == AUD_OK);
  AUD_CHECK(received() == expected);
  AUD_CHECK(f.stats().events_dropped == 0);
}

AUD_TEST(closes_no_note_through_a_node_that_passes_its_events_on) {
  // aud.test.thru: the emitter, passing its events on and reset when the
  // transport stops, like the recorder behind it (ticket 37).
  static const AudNodeDescriptor kThru = [] {
    AudNodeDescriptor d = kEmitterDescriptor;
    d.type_id = "aud.test.thru";
    d.capabilities |= AUD_NODE_CAP_PASSES_EVENTS | AUD_NODE_CAP_RESET_ON_STOP;
    return d;
  }();
  Fixture f;
  const AudHostApi* host = aud_graph_host_api(f.graph);
  AUD_CHECK(host->register_node_type(host->host, &kThru) == AUD_OK);
  const int32_t thru = f.node("aud.test.thru");
  const int32_t recorder = f.node("aud.test.recorder");
  f.commit([&] {
    AUD_CHECK(aud_graph_connect_events(f.graph, AUD_GRAPH_NODE, 0, thru, 0) ==
              AUD_OK);
    AUD_CHECK(aud_graph_connect_events(f.graph, thru, 0, recorder, 0) ==
              AUD_OK);
    AUD_CHECK(aud_graph_connect_events(f.graph, thru, 0, AUD_GRAPH_NODE, 0) ==
              AUD_OK);
  });
  aud_graph_start(f.graph);
  AUD_CHECK(f.request(AUD_TRANSPORT_REQUEST_START) == AUD_OK);
  f.render(256);
  // The pitches of the note offs at offset 0 the recorder received and of
  // those the thru sent out of the graph, each sorted.
  const auto closed = [&] {
    std::vector<uint32_t> recorded;
    for (const Record& r : g_records) {
      if (r.offset == 0 && aud_ump_is_note_off(r.word0, r.word1)) {
        recorded.push_back(aud_ump_note(r.word0));
      }
    }
    std::vector<uint32_t> sent;
    for (const AudGraphNotification& n : f.takeAll()) {
      if (n.type == AUD_NOTIFY_EVENT && n.node == thru &&
          aud_ump_is_note_off(n.event.words[0], n.event.words[1])) {
        sent.push_back(aud_ump_note(n.event.words[0]));
      }
    }
    std::sort(recorded.begin(), recorded.end());
    std::sort(sent.begin(), sent.end());
    return std::make_pair(recorded, sent);
  };
  const AudEvent held[3] = {noteOn(60), noteOn(64), noteOn(67)};
  AUD_CHECK(f.render(256, nullptr, held, 3) == AUD_OK);
  f.takeAll();
  g_records.clear();
  // A stop of the transport resets both: the recorder closes the notes the
  // thru handed it, the engine those the thru handed out of the graph,
  // one note off each.
  AUD_CHECK(f.request(AUD_TRANSPORT_REQUEST_STOP) == AUD_OK);
  f.render(256);
  const std::vector<uint32_t> chord = {60, 64, 67};
  AUD_CHECK(g_records.size() == 3);
  AUD_CHECK(closed() == std::make_pair(chord, chord));
  // A stop of the graph closes them the same way.
  AUD_CHECK(f.render(256, nullptr, held, 3) == AUD_OK);
  f.takeAll();
  g_records.clear();
  AUD_CHECK(aud_graph_stop(f.graph) == AUD_OK);
  AUD_CHECK(aud_graph_start(f.graph) == AUD_OK);
  f.render(256);
  AUD_CHECK(g_records.size() == 3);
  AUD_CHECK(closed() == std::make_pair(chord, chord));
}

AUD_TEST(refuses_descriptors_without_parameter_or_string_ids) {
  Fixture f;
  const AudHostApi* host = aud_graph_host_api(f.graph);
  AudParamDescriptor params[2] = {kPresetParams[0], kPresetParams[1]};
  params[1].id = nullptr;
  AudNodeDescriptor d = kPresetDescriptor;
  d.type_id = "aud.test.noid";
  d.params = params;
  AUD_CHECK(host->register_node_type(host->host, &d) == AUD_ERROR_INVALID_ARGUMENT);
  AudStringKeyDescriptor keys[2] = {kPresetStrings[0], kPresetStrings[1]};
  keys[0].id = nullptr;
  d.params = kPresetParams;
  d.string_keys = keys;
  AUD_CHECK(host->register_node_type(host->host, &d) == AUD_ERROR_INVALID_ARGUMENT);
  d.string_keys = nullptr;
  AUD_CHECK(host->register_node_type(host->host, &d) == AUD_ERROR_INVALID_ARGUMENT);
  d.string_keys = kPresetStrings;
  d.output_buses = nullptr;
  AUD_CHECK(host->register_node_type(host->host, &d) == AUD_ERROR_INVALID_ARGUMENT);
  d.output_buses = kMonoOut;
  AUD_CHECK(host->register_node_type(host->host, &d) == AUD_OK);
}

// ############################################################################
// Inputs that are not there and the fade of the output

AUD_TEST(renders_without_the_input_of_the_stream) {
  // The same graph, once with silence at its input and once without one.
  std::vector<float> results[2];
  for (int withoutInput = 0; withoutInput < 2; ++withoutInput) {
    Fixture f(2, 2, 256);
    const int32_t osc = steadyOscillator(f);
    const int32_t gain = f.node("aud.test.delay");
    f.commit([&] {
      f.connect(AUD_GRAPH_NODE, AUD_GRAPH_NODE);
      f.connect(AUD_GRAPH_NODE, gain);
      f.connect(gain, AUD_GRAPH_NODE);
      f.connect(osc, AUD_GRAPH_NODE);
    });
    aud_graph_start(f.graph);
    for (int block = 0; block < 8; ++block) {
      AudRenderRequest request = f.renderRequest(256);
      if (withoutInput) {
        request.num_input_buses = 0;
        request.inputs = nullptr;
      }
      AUD_CHECK(aud_graph_render(f.graph, &request) == AUD_OK);
      for (const auto& channel : f.out) {
        results[withoutInput].insert(results[withoutInput].end(),
                                     channel.begin(), channel.begin() + 256);
      }
    }
    // The input is back with the next request that brings one.
    f.in[0].assign(f.in[0].size(), 0.25f);
    f.in[1].assign(f.in[1].size(), 0.25f);
    AUD_CHECK(f.render(256) == AUD_OK);
    AUD_CHECK_NEAR(f.out[0][255], results[withoutInput].back() + 0.5f, 1e-6);
  }
  AUD_CHECK(results[0] == results[1]);
  // A wrong number of buses that is not zero stays a mistake.
  Fixture f(1, 1, 64);
  aud_graph_start(f.graph);
  AudAudioBus two[2] = {f.inBus, f.inBus};
  AudRenderRequest request = f.renderRequest(64);
  request.num_input_buses = 2;
  request.inputs = two;
  AUD_CHECK(aud_graph_render(f.graph, &request) == AUD_ERROR_INVALID_ARGUMENT);
}

AUD_TEST(fades_the_output_out_and_in) {
  for (const uint32_t block : {64u, 1000u}) {
    Fixture f(0, 2, 1000);
    const int32_t osc = steadyOscillator(f);
    f.commit([&] { f.connect(osc, AUD_GRAPH_NODE); });
    aud_graph_start(f.graph);
    f.renderFrames(2000, block);
    const float level = f.out[0][0];
    AUD_CHECK_NEAR(level, 0.5f, 1e-6);
    AUD_CHECK(aud_graph_output_audible(f.graph) == 1);
    AUD_CHECK(aud_graph_fade_output(f.graph, 0) == AUD_OK);
    AUD_CHECK(aud_graph_output_audible(f.graph) == 0);
    // One ramp over 5 ms, shared by the blocks, exactly 0 at its end.
    const std::vector<float> down = f.renderFrames(4 * block, block);
    uint32_t wrong = 0;
    for (uint32_t i = 0; i < down.size(); ++i) {
      const float gain =
          i < kFade ? static_cast<float>(kFade - 1 - i) / kFade : 0.0f;
      if (std::fabs(down[i] - level * gain) > 1e-6f) wrong += 1;
      if (i >= kFade - 1 && down[i] != 0.0f) wrong += 1;
    }
    AUD_CHECK(wrong == 0);
    if (down.size() < kFade) f.renderFrames(kFade, block);
    // Both channels are silent, and what the graph renders goes on.
    f.render(block);
    for (const auto& channel : f.out) {
      for (uint32_t i = 0; i < block; ++i) AUD_CHECK(channel[i] == 0.0f);
    }
    // In again: the mirror of the way out.
    AUD_CHECK(aud_graph_fade_output(f.graph, 1) == AUD_OK);
    const std::vector<float> up = f.renderFrames(4 * block, block);
    wrong = 0;
    for (uint32_t i = 0; i < up.size(); ++i) {
      const float gain = i < kFade ? static_cast<float>(i + 1) / kFade : 1.0f;
      if (std::fabs(up[i] - level * gain) > 1e-6f) wrong += 1;
    }
    AUD_CHECK(wrong == 0);
  }
}

AUD_TEST(a_fade_asked_twice_does_not_start_again) {
  Fixture f(0, 1, 60);
  const int32_t osc = steadyOscillator(f);
  f.commit([&] { f.connect(osc, AUD_GRAPH_NODE); });
  aud_graph_start(f.graph);
  f.renderFrames(600, 60);
  aud_graph_fade_output(f.graph, 0);
  f.renderFrames(120, 60);
  AUD_CHECK_NEAR(f.out[0][59], 0.25f, 1e-6);
  aud_graph_fade_output(f.graph, 0);
  f.renderFrames(60, 60);
  AUD_CHECK_NEAR(f.out[0][59], 0.125f, 1e-6);
  // Turned round on the way: it goes on from where it stands.
  aud_graph_fade_output(f.graph, 1);
  f.renderFrames(60, 60);
  AUD_CHECK_NEAR(f.out[0][59], 0.25f, 1e-6);
  f.renderFrames(120, 60);
  AUD_CHECK_NEAR(f.out[0][59], 0.5f, 1e-6);
}

AUD_TEST(a_prepare_ends_the_fade_of_the_output) {
  Fixture f(0, 1, 60);
  const int32_t osc = steadyOscillator(f);
  f.commit([&] { f.connect(osc, AUD_GRAPH_NODE); });
  aud_graph_start(f.graph);
  f.renderFrames(600, 60);
  aud_graph_fade_output(f.graph, 0);
  f.render(60);
  AUD_CHECK(f.out[0][59] > 0.3f);
  aud_graph_suspend(f.graph);
  AUD_CHECK(aud_graph_prepare(f.graph, 96000, 60) == AUD_OK);
  aud_graph_resume(f.graph);
  // Silent from the first frame, and the way in is as long as 5 ms are now.
  for (const float sample : f.renderFrames(600, 60)) AUD_CHECK(sample == 0.0f);
  aud_graph_fade_output(f.graph, 1);
  const std::vector<float> up = f.renderFrames(480, 60);
  AUD_CHECK_NEAR(up[239], 0.25f, 1e-6);
  AUD_CHECK_NEAR(up[479], 0.5f, 1e-6);
  AUD_CHECK(aud_graph_fade_output(nullptr, 1) == AUD_ERROR_INVALID_ARGUMENT);
  AUD_CHECK(aud_graph_output_audible(nullptr) == AUD_ERROR_INVALID_ARGUMENT);
}
