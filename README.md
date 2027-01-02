# aud_audio_graph

English | [Deutsch](README.de.md)

[![CI](https://github.com/audaudio/aud_audio_graph/actions/workflows/quick_check.yaml/badge.svg)](https://github.com/audaudio/aud_audio_graph/actions/workflows/quick_check.yaml)

Audio graph engine of the Audanika Audio Engine: C++ render programs, scheduler, transport, headless host; Dart graph API.

Part of the Audanika Audio Engine; planned in
[aud_audio_pm](https://github.com/audaudio/aud_audio_pm).

## Motivation

- The packages of the Audanika Audio Engine need one engine that renders a
  graph of nodes on the realtime thread, built on the contracts of
  `aud_audio_core` (step S2 of the plan): the ABI, the node vtable, the
  timing contract and the OSC message model.
- An app edits the graph while it plays. The engine takes those edits in
  transactions and lets the realtime thread adopt the compiled program at
  a block start, with fades and tails instead of clicks.
- The audio thread must never allocate, block or drop what it was
  promised. Queues with fixed capacities refuse instead of dropping, and
  a debug watchdog and the sanitizers of the native tests prove it.
- Plugin shells and offline tools run graphs without Dart: the headless
  host loads a graph document, applies its presets and renders it through
  the same C API.

## Installation

The package is not published to pub.dev. Add it as a git dependency,
resolved by its version tag:

```yaml
dependencies:
  aud_audio_graph:
    git:
      url: git@github.com:audaudio/aud_audio_graph.git
      tag_pattern: "{{version}}"
    version: ^1.2.0
```

## Usage

Render the reference chain oscillator → filter → gain → output offline,
as the app in `example/` does:

```dart
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';

void main() {
  final graph = AudGraphFfi(maxFrames: 256, outputChannels: const [1]);
  final osc = graph.createNode('aud.graph.oscillator', name: 'osc');
  final filter = graph.createNode(
    'aud.graph.filter',
    name: 'filter',
    inputChannels: const [1],
    outputChannels: const [1],
  );
  final gain = graph.createNode(
    'aud.core.gain',
    name: 'gain',
    inputChannels: const [1],
    outputChannels: const [1],
  );
  graph.setParam(filter, 'cutoff', 500);
  graph.setParam(gain, 'gain', 0.8);
  graph.transaction((tx) {
    tx.connect(osc, filter);
    tx.connect(filter, gain);
    tx.connect(gain, graph.io);
  });
  graph.start();
  final output = AudOfflineRenderer(graph).render(frames: 4800);
  graph.stop();
  final peak = output.single.single
      .map((v) => v.abs())
      .reduce((a, b) => a > b ? a : b);
  print('Peak of the rendered chain: ${peak.toStringAsFixed(3)}');
  graph.dispose();
}
```

It prints:

```text
Peak of the rendered chain: 0.291
```

The example app also shows the moving levels of a tap and lists the node
types of the graph with their parameters.

## Limitations

- The engine implements ABI 0.4 of `aud_audio_core`; in major 0 the
  minors of engine and nodes must match exactly.
- `aud_audio_graph.dart` compiles for the web, but only as the interface
  `AudGraph`; the engine itself runs on native platforms through
  `aud_audio_graph_ffi.dart`.
- Event sources take external MIDI today; OSC and Link producers come
  later.
- The limits of a graph: at most 64 event sources
  (`AUD_GRAPH_MAX_EVENT_SOURCES`); messages to nodes of at most 16
  arguments and 1000 bytes; a scheduler lookahead of 10 s; a tail of at
  most 10 s for removed nodes; note trackers of 256 notes per node, all
  its event inputs together; 288 notes and pedals per node that end with the
  connection they came over, one that two connections play counts twice; an
  arena of 3 × `max_events_per_block` + 768 entries for the events the
  nodes emit in a block - beyond it they are dropped and counted.
- Offline renders are not recorded in the render load.

## Documentation

- [The C API](src/aud_audio_graph.h) in `src/aud_audio_graph.h`
- [The JSON schema of the graph document](doc/schemas/aud_graph_document.schema.json)
- [The blog of this repo](doc/blog)
- [The plan of the Audanika Audio Engine](https://github.com/audaudio/aud_audio_pm)
  in `aud_audio_pm`

## How it works

### What the package holds (ABI 0.4, tickets 19 and 25)

The engine behind `src/aud_audio_graph.h`, built on the contracts of
`aud_audio_core` (step S2 of the plan):

- Persistent node instances with stable handles and immutable render
  programs (graph-001, graph-003): the control thread edits the topology in
  transactions, a commit compiles a program — topological order, feedback
  nodes split into a reader and a writer, latency alignment with a
  low-latency opt-out, buffers reused by lifetime — and the realtime thread
  adopts it at the next block start and acknowledges the revision. Removed
  connections fade out over 5 ms, new ones fade in, removed nodes render
  their tail (at most 10 s) before they are freed. A removed event
  connection, alone or with the node it came from, ends the notes and lifts the
  sustain and sostenuto pedals that went over it, into a node or out of the
  graph, unless it is made again before the next block. What something else plays
  into the same input goes on, also the same note. The events a removed node
  plays in its tail reach nobody.
- The realtime contract (interop-002): a parameter queue and an event queue
  with fixed capacities that refuse instead of dropping, a per-block budget,
  a time-ordered scheduler with a 10 s lookahead for events in sample, host
  or beat time, pre-delivery by the path latency, cancellation by id,
  range of ids or node of every event whose time has not come - one that is due in the
  very block that takes the call too -, late events played at the block
  start in the order of their times or dropped, the events of one offset in
  the order they came - note offs first, note ons last -, those of one
  render request too (ticket 37), of two values of a parameter the one set
  last, running notes tracked per event input and closed on
  retirement, stop and reset and when the control thread closes an input
  (`aud_graph_close_notes`), and per connection, with which they end,
  lossy taps, a notification thread that wakes the control thread. What a node
  sent before a stop or a reset, out of the graph or to other nodes, ends as
  well, a note it began itself and a pedal too: the node may end it in its next
  process call, the engine ends the rest with the block after. What something
  else plays into the same input goes on. What went straight from the event
  input of the graph to its output ends with the first block after a stop or a
  prepare of the graph, not with the transport.
- The lifecycle (lifecycle-001): created, prepared, running, suspended,
  stopped, disposed; a re-prepare for a new sample rate or block size.
- Time (time-001): the stream's host times feed the filter of the core,
  synthesized host time without them, the internal transport with
  segments per block (start, stop, seek, tempo, time signature, loop) and
  registered transport providers; a plugin host's snapshot takes
  precedence.
- The render function of plugin-002, `aud_graph_render`, with host buses
  and events - a request without the input buses reads silence there -, and the offline renderer over a virtual timeline.
- The reference nodes `aud.graph.oscillator`, `aud.graph.mixer`,
  `aud.graph.filter`, `aud.graph.channel_split`, `aud.graph.feedback`,
  `aud.graph.tap`, `aud.graph.pan`, `aud.graph.note_map` and
  `aud.graph.note_merge`; `aud.core.gain` of the core is
  registered by the Dart side. `aud.graph.channel_split` hands every channel voice message of its
  event input to the event output of its MIDI channel, `ch1` to `ch16`,
  and every other event to `ch1` - e.g. to play an instrument of its own
  per MIDI channel of a plugin host. It declares
  `AUD_NODE_CAP_PASSES_EVENTS`, and the engine treats every node with the
  flag alike, e.g. `aud.midi.input` and `aud.midi.output`: the nodes
  behind it track the notes it hands them, 256 per node, and close them
  on a stop or a prepare, once each; the engine refuses it no note on,
  closes the notes it handed out of the graph on the outputs they left
  on, 256 per node, and, when it is removed, hands it the note offs of
  those it took, as far as its own tracker of 256 notes holds them. The
  events the nodes emit in a block share an arena as large as the block's
  event table, 3 × `max_events_per_block` + 768 entries: an event takes
  one entry per connection it leaves on, beyond the arena it is dropped
  and counted.

### Pan, taps and gains

- `aud.graph.pan` places a signal between left and right with the ramped
  parameter `pan`, -1 to 1: a mono input at constant power, 3 dB down on
  both sides in the middle; a stereo input as a balance, where the side the
  sound moves away from fades and the other one stays. It reads a mono
  source as mono only when it is created with `inputChannels: const [1]`;
  with the default of two channels the graph spreads the source to both
  sides first.
- `aud.graph.tap` passes its audio through and shows it to the control
  thread. `aud_graph_tap_read` reads the recent samples,
  `aud_graph_tap_meter` the level of the last block,
  `aud_graph_tap_levels` what a meter shows, per channel: the highest
  sample since the last reading, so that no peak in between is lost; the
  RMS over the last 300 ms; a held peak, which stays for `hold` seconds
  (0 to 10, 1.5 by default) and then falls by 20 dB per second; and the
  number of samples at or above `limit` (-20 to 0 dBFS, 0 by default). The
  message `/clear` sets that number to 0 and drops the held peak.
- One reader polls the levels of a tap: reading them starts the next peak.
  Several readers take the messages instead: with `interval` above 0 (at
  most 1 s, at least 1/60 s) the tap sends `/levels` per channel at that
  rate - the channel, the peak, the RMS, the held peak and the number of
  clipped samples, in this order. With more than eight taps poll: the
  answers of all nodes share a queue of `reply_capacity`.
- A document that sets `hold`, `limit` or `interval` of a tap is refused by
  an engine before 1.2.0, which does not know them.
- Gains: `aud.core.gain` goes up to +6 dB, `aud.graph.mixer` to +12 dB per
  input and +12 dB for its `master`, +24 dB in all. A fader up to +10 dB
  therefore fits an input gain of the mixer: `gain0` = 3.16.

### The note map

`aud.graph.note_map` (`AudNoteMap` in Dart) passes on the MIDI of chosen
`channels`, of the notes only those from `low_key` to `high_key`, shifted by
`shift` semitones, and can put everything on one channel with `channel_out`. A
note off, a pressure and a pedal follow what was pressed: a note held while a
parameter changes ends where it began. A key that two channels share after the
map ends with the last of them, as does a pedal. All notes off ends the notes of
its channel where they left, and goes no further while another channel plays
there. Notes shifted beyond the keys 0 to 127 are
dropped; events of no channel pass unchanged.

### The note merge

`aud.graph.note_merge` (`AudNoteMerge` in Dart) lets several sources play one
target, a sampler for example, so that a tone several of them play sounds once.
Each source plays an event input of its own, `in1` to `in64`; the node has one
event output and no audio.

- Of a tone - a group, a channel and a key, in either kind of MIDI - the first
  note on leaves and the last note off. In between, a note on of another source strikes the tone again,
  a note off and the note on at the same sample, or is dropped: `retrigger` is a
  mask of the MIDI channels that strike again, all by default.
- An input holds a tone or does not: two note ons of one input end with one note
  off. A note off of an input that does not hold the tone is dropped while
  another one does; when nobody does it passes.
- All sound off, all notes off and the modes that imply it end the tones of
  their channel for every input and pass. Everything else passes unchanged,
  pedals too: a pedal one source lifts is up for all.
- An event counts at the sample it sounds at. At one sample the note off that
  ends a running note comes first when the control side, a host or an event
  source sent it; of what other nodes emit, the node that runs first.
- A source that goes ends what its input held and no more: an event source that
  is released, a connection or a node that is removed, or an input
  `aud_graph_close_notes` closes.
- The node keeps at most 256 running notes, all inputs together, as every node
  does; for more, or for more than 64 sources, put a second one in front of an input.
  What plays the target beside the node is not counted.
- When the engine ends the notes of the target alone - it resets when the
  transport stops, or was put behind the node while notes are held -, the node
  goes on holding them until their note offs.

### The resources of the process (ticket 25)

The graphs of a process share what the packages need for their assets
(lifecycle-002), through the host api of ABI 0.4:

- Two worker threads with a lock-free task queue that the control thread,
  the workers and the audio thread may post to. A graph counts the tasks
  of its nodes: when it is destroyed it waits for them, not for those of
  other graphs. `aud_tasks_wait_idle` waits for every task of the process;
  an offline render waits like this before its first block and after every
  block, so it repeats.
- Loads with ids: a node opens a load in `set_string`, which returns its
  id, reports progress and ends it with a result - done, failed with a
  message, or cancelled. A graph keeps the running loads and the last 64
  (`aud_graph_loads`, `aud_graph_load_info`, `aud_graph_cancel_load`,
  `aud_graph_wait_loads`) and reports them as `AUD_NOTIFY_LOAD`; a
  progress that still waits gives way to the next one. Removing a node
  cancels its loads, and a load its node leaves running ends as cancelled.
- One sample cache budget for the process, 256 MB by default
  (`aud_cache_set_budget`, `aud_cache_budget`): packages register their
  caches and report their bytes; when the process holds more, a worker
  asks the largest cache to free what nobody uses, the least recently used
  first. A smaller budget trims at once. `aud_cache_usage` fills an
  `AudCacheUsage` with the caches, the budget, the bytes, the trims and
  the workers.
- Reports of a node from the audio thread, summed per block into
  `AUD_NOTIFY_DIAGNOSTIC`, e.g. a stream that fell behind. A control call
  of the host api on the audio thread is a watchdog violation of the kind
  `AUD_GRAPH_VIOLATION_CONTROL`.
- Messages to nodes (osc-002): `aud_graph_send_message` copies an OSC
  message of at most 16 arguments and 1000 bytes
  (`AUD_GRAPH_MAX_MESSAGE_ARGS`, `AUD_GRAPH_MESSAGE_BYTES`) into one of the
  `message_capacity` slots of the graph (`AudGraphConfig`) and delivers it
  as an `AUD_EVENT_MESSAGE` event, ordered with the other events. The
  node's answers, within the same limits, wait in a queue of
  `reply_capacity` for `aud_graph_take_messages`, announced by
  `AUD_NOTIFY_MESSAGE`; an answer beyond the limits or the queue counts in
  `messages_dropped` of `AudGraphStats`.
- The engine reads the tail of a node at every commit, so that a tail may
  follow what the node loaded.

### Event sources (ticket 26)

External MIDI - and later OSC and Link - reaches the audio thread through
event sources (interop-003, midi-003): a lock-free queue of UMP packets
with host timestamps per producer, created on the control thread for a
committed node and drained by the realtime thread every block, after the
scheduler and before the host's events.

- `aud_graph_create_event_source` takes an `AudEventSourceConfig` - the
  target node and event inlet, the capacity (rounded up to a power of
  two, at most 2^20, 4096 by default), the timing policy and the latency
  C -; at most `AUD_GRAPH_MAX_EVENT_SOURCES` (64) per graph.
- Timing: under `AUD_SOURCE_TIMING_FIXED` a packet sounds at its timestamp
  plus C at the output, pre-delivered by the lead of its path; under
  `AUD_SOURCE_TIMING_IMMEDIATE` it plays at the start of the block that
  drains it and carries `AUD_EVENT_FLAG_LIVE`. A packet whose time lies
  beyond the block stays in the queue (peek and pop), one that missed its
  time plays at the block start and counts as late with its lateness; the
  graph's policy of dropping late events does not apply. A timestamp
  earlier than its predecessor's is raised and counted; no lookahead is
  checked, so offline producers work. `max_events_per_block` bounds what
  all sources together deliver or drop per block, the rest follows in
  order.
- `aud_event_source_push` takes one packet of one to four words from one
  producer thread at a time; `aud_event_source_attach` and `_detach` hand
  the source from one producer to the next (CAS on a token,
  `AUD_GRAPH_ERROR_BUSY` while another is attached). A full queue refuses
  the push; a note off that does not fit raises release.
- `aud_event_source_release`, from any thread: before the next drain the
  queue empties - note offs and controllers at the block start, note ons
  dropped and counted -, then the notes of the event input it plays close,
  also one that still waits for a parked target, and CC64 = 0 and CC66 = 0
  lift the pedals the source delivered; the notes of the target's other inputs
  go on. A removed target gets the pedal offs with its note offs.
- `aud_graph_destroy_event_source` retires the source; the realtime
  thread releases the notes and lets go at its next block
  (`AUD_NOTIFY_SOURCE_DONE`), `aud_graph_take_notifications` frees it. A
  node a live source targets is kept until the source is freed.
- `aud_event_source_stats`: pushed, rejected, delivered, late and the
  maximum lateness, dropped, reordered, releases, the maximum delivery
  delay (push time minus timestamp, taken on the producer thread), the
  last delivered packet and its timestamp, a histogram of the delivery
  delay (50 us bins up to 25 ms) and one of the input to output time
  (0.25 ms bins up to 256 ms), each with an overflow bin.
- `aud_graph_timing` is the timing of the last block for the control
  side: the sample position and its fitted output time, the frames, the
  output latency the stream reported, the longest period between two
  renders since the last reset of the time filter (offline: the longest
  block), the nominal period, the resets and a histogram of the periods
  (100 us bins up to 51.2 ms with an overflow bin, one count per render,
  reset with the time filter) - what a bridge needs for C = P + L + m.
  The longest period is a diagnostic, a single gap at start-up ruins it;
  P is a high percentile (p99.9) of the histogram. The realtime thread
  counts a bin with a relaxed add, the histogram is read after the
  snapshot of the other fields.

### The render load (ticket 29)

How much of its block the audio thread spends, for a load governor that
keeps the voices below what the device renders in time:

- Every live render records its share of the block - its render time
  over the time its frames last at the sample rate, the two numbers the
  overload diagnostic compares - in a lock-free ring of the last
  `AUD_GRAPH_LOAD_RENDERS` (1024) renders. One 64-bit atomic per slot
  holds the share, the frames and a tag of the render's index, so a
  reader needs no seqlock and stops at a slot the audio thread overwrote
  meanwhile. Offline renders are not recorded.
- `aud_graph_render_load` reads an `AudGraphLoad` over the newest renders
  whose frames cover a window at the sample rate (`window_ns` <= 0: the
  whole ring): the renders, their frames and duration, the mean share
  weighted by the frames, the 99th percentile by nearest rank, the
  largest share, and the live renders and overloads since the graph was
  created. From any thread but the audio thread; without allocation.
- The same call reads the load of the device buffer (`buffer_frames`): a
  stream whose buffer holds several renders plays on when one render
  takes longer than its block and the next ones catch up, and drops out
  when the renders that fill a buffer take longer than it lasts. A run is
  a render and the older ones before it whose frames reach the buffer;
  `buffer_p99`, `buffer_max` and `buffer_overloads` are taken over the
  runs of the window. The Galaxy Tab S4 renders 47 voices without an xrun
  at a p99 of 1.29 per render (ticket 29).
- `aud_graph_reset_stats` leaves the gauge alone, so tests and tools can
  reset the counters while a governor reads it.

### The headless host (ticket 20)

The C API `aud_host_*` runs a graph without Dart, as the plugin shells do
(plugin-002):

- `aud_host_load` validates a whole graph document - types, ids, buses,
  parameters, string keys, state versions, assets on disk, parameter ids -
  and only then creates the nodes, applies their presets and connects
  them in one transaction; a refused document changes nothing. The document
  before goes with its nodes and its connections, also those from an input of
  the graph straight to an output; one that both name plays on.
- A document may name fewer input buses than the graph has, or none: it was written
  before the graph had the others. Those it names are the first ones, with the same
  channels, only they may have connections in it, and it is saved with all inputs of
  the graph. `AudGraph.load` takes it as well. Its outputs have to match.
- Presets apply in the order strings, state blob, parameters - the strings
  in the order of the node's string keys -; the host keeps every
  parameter value. A string that starts a load is fine: the host waits
  for the loads of a document with `aud_host_wait_loads`. `aud_host_save`
  writes the document back with the current parameters, strings and state
  blobs.
- Assets: the document's `assets` table maps ids to paths, a string
  `asset:<id>` reaches the node as the resolved path;
  `aud_host_set_asset_path` relinks.
- Stable parameter ids: FNV-1a over `<node id>/<parameter id>` with the
  top bit cleared; colliding documents are refused.
- `aud_host_latency` and `aud_host_tail` (`aud_graph_output_tail`);
  `aud_host_render` and `aud_graph_render_host` hand the events the graph
  sends to its event input to the host and take a freewheel flag.
- `aud_graph_node_save_state` and `aud_graph_node_load_state` park a node
  of a running graph for the call; its events wait for its next block, in the
  order of their times. A stop of the graph, or one that resets the node, takes
  out the notes that wait.

Dart wraps it as `AudHost`; `AudGraph` has `saveState`, `loadState`,
`addAsset`, `assetPath`, `outputTail` and writes the state blobs into
its documents:

```dart
final host = AudHost(graph, baseDirectory: presetFolder);
host.loadDocument(document);                            // validated, then one transaction
final cutoff = AudHost.paramIdOf('filter', 'cutoff');   // stable across versions
host.setParam(cutoff, 1200);
final state = host.save();                              // the whole state as JSON
final info = AudHost.inspect(state);                    // buses and counts, no graph

graph.addAsset(const AudGraphAsset(id: 'piano', path: 'piano.sfz'),
    baseDirectory: presetFolder);                       // strings name it asset:piano
final blob = graph.saveState(gainNode);                 // parks a running node
graph.loadState(gainNode, blob);
print(graph.outputTail);                                // AudGraph.infiniteTail if endless
```

The document can be changed while it plays. `aud_host_edit` takes a list of
edits - create, remove, connect, disconnect, the same for events, parameters,
strings and assets - and applies it as one transaction: everything is checked
first, and a list with one edit that does not fit changes nothing. A value that a
full queue refuses is left out and named by the place of its edit; the document
always is what the graph plays, and of a parameter what its last event makes it.
`aud_host_save` then writes the changed document; `aud_host_describe` writes it
without the state blobs and parks no node for it. With `resolve_path` of
`AudHostOptions` the program that hosts gives a place a name, such as
`shared:piano.sfz`, which the document keeps.

```dart
final result = host.edit([
  {'op': 'create', 'node': {'id': 'low', 'type': 'aud.graph.filter'}},
  {'op': 'connect', 'from': 'osc', 'to': 'low'},
  {'op': 'param', 'node': 'low', 'param': 'cutoff', 'value': 400},
]);
print(result.revision);                                 // adopted with a later block
```

A node may be there for a while only, e.g. a recorder or a preview: with
`'temporary': true` beside `node` in its edit `create` it plays like any other,
but `aud_host_save` leaves it out, with its connections and the files that came
with it. `aud_host_changed_document` says whether the last edits changed what is
saved, `aud_host_is_temporary` which nodes are temporary; `aud_host_describe`
has them all.

### One interface for a graph here and elsewhere

`AudGraphClient` is the part of a graph an app builds its sound with: nodes,
transactions, parameters, strings, messages. `AudGraph` implements it for the
graph of this process, `AudRemoteGraph` for one in another process, e.g. in a
plugin, over an `AudGraphLink` that carries JSON both ways. Code written against
`AudGraphClient` runs on both.

```dart
final graph = await AudRemoteGraph.open(link);
final filter = graph.createNode('aud.graph.filter', name: 'filter');
final revision = graph.transaction((tx) => tx.connect(filter, graph.io));
await graph.adopted(revision);                          // or throws what the other side refused
graph.errors.listen(print);                             // errors nobody awaited
```

The remote graph answers from its copy of the document and checks types, buses
and ranges before it sends. What the other side refuses is taken back; the edits
behind it stay. It knows sample positions of the other graph as times, no other
clock. An error that only the compiler finds, such as a cycle, arrives with
`adopted`, while `AudGraph` throws it from `transaction`.

`sendMidi` plays a MIDI message on one node alone: on the event input, at the
sample position and under the id it names, or on the first input in the next
block. `cancel` takes back what waits, `closeNotes` ends what sounds at an input.
When the link closes, the other side ends the held notes, each at its input, and
what was sent ahead does not sound:

```dart
final merge = graph.createNode(AudNoteMerge.typeId, name: 'merge');
// ... connected to an instrument and adopted
graph.sendMidi(merge, [0x90, 60, 100], port: 3, at: AudTimestamp.sample(96000), id: 7);
graph.cancel(id: 7);                                    // it never sounds
graph.closeNotes(merge, port: 3);                       // the other inputs go on
print(graph.playsInputs);                               // false with an older version there
```

A node the editor needs only for itself is created with `isTemporary`. No
document has it, neither the one the other side saves nor `toDocument`, and the
other side removes it when the link closes, however that happens:

```dart
final level = graph.createNode('aud.graph.tap', name: 'level', isTemporary: true);
graph.transaction((tx) => tx.connect(graph.io, level));
print(graph.isTemporary(level));                        // false with an older version there
```

### The realtime contract under test

The native tests in `test/native` run under the address and undefined
behaviour sanitizers, under Clang's RealtimeSanitizer when a compiler on
the machine has it (LLVM from Homebrew on macOS; a probe proves the run
catches an allocation on the audio thread) and under the thread
sanitizer. Stress tests cover queue overflow, late events, a transaction
in front of every block with a click detector, route changes while notes
play, a full scheduler and note tracker, and a stream rendering on its own
thread. A test that needs exact gaps between renders sets the render clock
itself (`AUD_GRAPH_TEST_CLOCK`, on in the native tests only), so neither a
sanitizer nor a loaded machine moves what it measures. The debug watchdog counts allocations, frees and log calls on the
audio thread - in an app those of the graph's own library and every call of
the host api; `AudGraphFfi.watchdogEnabled` and `watchdogViolations`
read it. It is on in the native tests and in an app that sets

```yaml
hooks:
  user_defines:
    aud_audio_graph:
      watchdog: true
```

### Dart API

`aud_audio_graph.dart` is platform-neutral and compiles for the web
(web-001): `AudGraph` is an interface whose factory creates an
`AudGraphFfi` on native platforms. `aud_audio_graph_ffi.dart` adds
`AudGraphFfi` with `pointer` and `hostApi`, the render entry
`aud_graph_render`, the headless host, the offline renderer and WAV files.

```dart
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';

final graph = AudGraphFfi(sampleRate: 48000, maxFrames: 256, outputChannels: [2]);
final osc = graph.createNode('aud.graph.oscillator', name: 'osc');
final filter = graph.createNode('aud.graph.filter', name: 'filter');
graph.setParam(filter, 'cutoff', 800);                  // before the first commit: at once
final revision = graph.transaction((tx) {
  tx.connect(osc, filter);
  tx.connect(filter, graph.io);                          // graph.io is the graph itself
});
graph.start();
await graph.adopted(revision);                           // the realtime thread runs it
graph.fadeOutput(audible: false);                        // over fadeFrames; the graph renders on
print(graph.outputAudible);                              // what was asked for last
graph.sendEvent(osc, noteOn, at: AudTimestamp.beat(4));  // scheduled, pre-delivered by its lead
graph.closeNotes(osc);                                   // ends what sounds at its input 0
graph.transport(const AudTransportRequest.start());
graph.notifications.listen((n) => ...);                  // revisions, diagnostics, events, loads
graph.readTap(tap, frames: 512);                         // the recent signal of a tap node
final levels = graph.tapLevels(tap);                     // per channel: peak, rms, held, clipped
graph.sendMessage(tap, AudTap.clear);                    // forgets the clipped samples
graph.setParam(pan, AudPan.pan, -0.5, rampFrames: 240);  // half way to the left

final wav = AudOfflineRenderer(graph).renderWav(frames: 48000);
AudWavFile.write('out.wav', wav);

final document = graph.toDocument(name: 'Demo');         // JSON, schema in doc/schemas
final copy = AudGraph.fromDocument(document);       // an AudGraphFfi

final id = graph.setString(sampler, 'sfz_file', path);   // a load on a worker
final load = await graph.loadEnded(id);                  // AudLoad: result, progress, time
print(graph.loads);                                      // the running loads, the last 64 ended
print(graph.loadOf(id)?.message);                        // why it failed, what it could not do
graph.cancelLoad(id);                                    // false once it ended
graph.waitLoads(timeout: const Duration(seconds: 5));    // blocks: tests and offline renders
graph.sendMessage(sampler, AudOscMessage('/num_regions'));
graph.sendMessage(node, AudOscMessage('/x', [const AudOscInt64(5)])); // 64 bits, not 32
graph.messages.listen((m) => print(m.arguments));        // AudNodeMessage: the node's answers
print(graph.stats.messagesDropped);                      // answers beyond the limits or the queue
graph.cacheBudget = 128 << 20;                           // of the process
print(graph.cacheUsage.bytes);                           // AudCacheUsage
graph.waitTasks();                                       // every task of the process
host.waitLoads();                                        // the loads of the host's document

final source = graph.createEventSource(sampler,         // ticket 26: one producer at a time
    timing: AudSourceTiming.fixed, latencyNs: 27000000);
source.attach(1);                                        // the producer's token, before its first push
source.push(packet.words, hostTimeNs: AudClock.nowNs()); // false when the queue is full
source.latencyNs = 30000000;                             // C, from the next block on
source.release();                                        // notes off, pedals up
source.detach(1);                                        // after the last push; the next producer attaches
print(source.stats.latencyP99Ns);                        // percentiles of the histograms
print(graph.timing.periodP999Ns);                        // P of C = P + L + m
final gauge = graph.renderLoad();                        // ticket 29: the last second
print('${gauge.mean} ${gauge.p99} ${gauge.max}');        // shares of the block, 1 = all of it
print(gauge.overloadsTotal);                             // never reset, unlike graph.stats
print(graph.renderLoad(bufferFrames: 384).bufferP99);    // over a device buffer
print(graph.eventSources);                               // the live sources of the graph
source.address;                                          // for a native producer, with
AudEventSourceFfi.pushFunctionAddress;                   // the push, release and size functions
source.dispose();                                        // AudSourceDoneNotification follows
```

The notifications carry `AudLoadNotification` for the loads and
`AudMessageNotification` for the answers of a block; `AudGraphOptions`
sets `messageCapacity` and `replyCapacity`.

`graph.send(command)` takes the typed commands of the core and
`graph.handleOsc(message)` the OSC messages of osc-001; DSP packages
register their node types with `graph.hostApi`; an `aud_audio_io` stream
calls `aud_graph_render` with `graph.pointer` as the user pointer, as
`AudEngine` of `aud_audio` does.

## Status

The API follows semantic versioning; the changes of each version are in the
[changelog](CHANGELOG.md). The engine implements ABI 0.4 of `aud_audio_core`.

## Contributing

Follow the [develop guide](doc/guides/develop-guide.md), the
[Dart code guide](doc/guides/code-guide-dart.md) and the
[Dart test guide](doc/guides/test-guide-dart.md).

`dart test` covers the Dart side and runs `scripts/test-native.js`, which
builds and runs the native tests of `test/native` under every sanitizer
the machine has (`--no-sanitize`, `--no-rtsan`, `--no-tsan` and
`--rtsan` select). The golden render in `test/goldens` is updated with
`UPDATE_GOLDENS=1`.

The C API is in `src/aud_audio_graph.h`; regenerate the bindings with
`dart run ffigen --config ffigen.yaml`.

## License

MIT — see [LICENSE](LICENSE).
