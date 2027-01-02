# Changelog

## Unreleased

### Fixed

- Fix notes that outlive a reset in the node behind it

End what a node holds of the node before it when a stop or a seek of the transport resets that one and not the node itself: a note the reset node began itself and forgot never got a note off. The node may end it in its next process call, the engine ends the rest with the block after. A note or a pedal that something else plays into the same input goes on
Lift the sustain and sostenuto pedals a node passed on to another one when it is reset, also by a stop or a prepare of the graph: they stayed down there

## 1.8.5 - 2027-01-02

### Fixed

- End what a node holds of the node before it when that one is removed: a note
the removed node began itself never got a note off, and a sustain or sostenuto
pedal it passed on stayed down. Both end with the next block; the events a
removed node plays in its tail reach nobody any more
- End with a removed event connection only what came over it, its pedals too: it
ended every note at the input it led to and no pedal. A note or a pedal that
something else plays into the same input goes on, also when a node is removed

## 1.8.4 - 2027-01-02

### Fixed

- End what a node sent out of the graph before a stop or a seek of the transport
reset it, or a stop or a prepare of the graph: a note the node began itself and
forgot never got a note off. The node may end it in its next process call, the
engine ends the rest with the block after; sustain and sostenuto pedals that are
not up are lifted too
- End what left the graph straight from its event input when the graph stops or
prepares

## 1.8.3 - 2027-01-02

### Fixed

- End what left the graph through a node when the node is removed, by a load, an
edit or a transaction: a note the node began itself never got a note off, and a
sustain or sostenuto pedal it passed on stayed down. Both end with the next
block; what the node plays during its tail no longer leaves the graph

## 1.8.2 - 2027-01-01

### Fixed

- End the notes that left the graph over an event connection when it is removed,
by a load, an edit or a transaction: whoever took them never got a note off. The
sustain and sostenuto pedals that are not up are lifted too

## 1.8.1 - 2027-01-01

### Fixed

- Drop a connection from an input of the graph straight to its output when
another document is loaded, audio as well as events: the input was heard beside
the new document

## 1.8.0 - 2027-01-01

### Changed

- Load documents with fewer inputs than the graph has: those a document names are
the first ones, in C and in Dart

## 1.7.1 - 2026-12-31

### Changed

- Take out the notes that wait for a parked node when the graph stops or
prepares, or when a stop or a seek of the transport resets the node

### Fixed

- Play late events in the order of their times, also those nearer than the lead
of their node
- Let the parameter value set last hold, also after a ramp, an event or a change
that waited

## 1.7.0 - 2026-12-30

### Added

- Play every event input of a node of a remote graph, at a time and under an id
- Take back a range of events with aud_graph_cancel_ids

### Fixed

- Count a note once in both kinds of MIDI, so that none stays open
- End the notes of a removed node whose route became a circle
- End a running note before the one that strikes it again when its input closes

## 1.6.1 - 2026-12-30

### Fixed

- Fix cancelling an event due in the block of the call
- Fix the order of events that waited for a parked node
- Fix a release that left a note of a parked node open

## 1.6.0 - 2026-12-30

### Added

- Add a node that merges the notes of several sources
- Add a call that closes the notes of one event input
- Add AudNoteMerge and document the note merge

### Changed

- Close the notes of an event source at its input alone
- End the notes of an input whose connection is removed: a note that came over
an event connection no longer outlives it

### Fixed

- Fix note offs a removed node lost at an older node

## 1.5.0 - 2026-12-27

### Added

- Add temporary nodes no document has

## 1.4.0 - 2026-12-26

### Changed

- Load a document from before a graph had inputs
- Play one node of a graph in another process

## 1.3.0 - 2026-12-26

### Added

- Add a node that filters and shifts notes
- Add a remote graph with the API of a local one

### Changed

- Edit the document of the headless host while it plays
- Let the program that hosts name places of assets
- Describe the edits, the remote graph and the note map
- Keep document, copy and graph the same after edits

## 1.2.1 - 2026-12-26

### Changed

- Send an AudOscInt64 to a node as 64 bits
- Tell how to send 64-bit integers to a node

## 1.2.0 - 2026-12-25

### Added

- Add the node aud.graph.pan

### Changed

- Make the tap an ordinary node
- Give the tap levels that miss nothing
- Let a tap send its levels by itself
- Describe the pan and the levels of a tap

## 1.1.0 - 2026-12-25

### Changed

- Fade the output on demand, render without an input
- Name the output fades in the index
- Document the fade of the output

### Fixed

- Rank only the first note off of a pitch first

## 1.0.1 - 2026-12-25

### Changed

- Upgrade the SDK, the dependencies and the DNA
- Raise Android Gradle plugin to 9.1.1, Kotlin 2.4.20
- Describe the Android build versions in the blog

## 1.0.0 - 2026-11-14

### Changed

- Upgrade the dependencies
- Require Flutter 3.50 and Dart 3.14, build the DNA

## 0.6.4 - 2026-10-30

### Changed

- Make the timing histogram test independent of sleeps
- Document the replaceable render clock of the tests
- Drop an unused include and double blank lines

## 0.6.3 - 2026-10-29

### Added

- Add a blog post about the placeholder app IDs

### Changed

- Use com.example IDs in the example

## 0.6.2 - 2026-10-29

### Added

- Add a blog post about the rename

### Changed

- Update a renamed consumer in docs and index

### Fixed

- Fix the blog post about the rename

## 0.6.1 - 2026-10-28

### Changed

- Resolve the example together with the package

- Add the example to a pub workspace, resolution: workspace in the example

- Drop the lock file of the example, the package lock covers it

- Move the dependency overrides of the example to the workspace root

- Keep test within the test_api that flutter_test pins


## 0.6.0 - 2026-10-28

### Changed

- Require Dart 3.13 and upgrade the dependencies

- Require Dart 3.13

- Upgrade dna_audanika to ^0.1.0

- Upgrade helix to ^1.14.0

- Set the identity the DNA layers ask for in dna/_vars.json

- Reformat 5 files with the Dart 3.13 formatter

- Add the blog post of this change, in English and German

- Bring the README to the README template, in English and German

- Upgrade aud_midi_standard to 0.2.0

- Lift the lock file to the newest resolvable versions


## 0.5.5 - 2026-10-24

### Changed

- Build and run the native tests on Windows

## 0.5.4 - 2026-10-22

### Added

- Add the reference node aud.graph.channel_split (ticket 37)

- One event input, 16 event outputs: a channel voice event leaves on the output of its MIDI channel

- Other events leave on output 0

- Native tests for render requests and documents of the headless host

- Add room and one note off per note behind the channel split

- Size the arena of emitted events like the block's event table, so a full block reaches every receiver behind the split

- Treat the split as a router: the nodes behind it close their own notes on a stop or a prepare, once each; the split refuses no note on

- Close the notes the split handed out of the graph on a restart, and those it handed on when it is removed

- Document the remaining limit of the arena in the header, README.md and README.de.md; regenerate the bindings

- Tell the split callbacks apart at 10.6 ms in the timing test, so a slow render under tsan does not fail it

- Add the arrival order and pass-through nodes to the engine

- Keep the events of one node, offset, rank and sequence in the order they came: their place in the block's table breaks the ties of std::sort, without allocation, so a bank select of a render request stays before its program change

- Treat every node with AUD_NODE_CAP_PASSES_EVENTS like the channel split, which declares the flag now: the nodes behind it close the notes it hands them, once each; the engine refuses it no note on and closes the notes it handed out of the graph on the outputs they left on, on a stop, a prepare and a transport reset

- Replace the engine-internal router output of the split with the flag

- Test the order of a render request at one offset and a pass-through node on a transport stop and a graph stop

- Document both in aud_audio_graph.h, README.md and README.de.md; regenerate the bindings


### Changed

- Keep the split callback timing test stable under tsan
- Sleep the callback after each pair of renders, so the gaps between pairs never fall below it
- Tell the gaps within a pair apart at 5 ms instead of 1 ms, since a tsan render can take longer than 1 ms

## 0.5.3 - 2026-10-15

## 0.5.2 - 2026-10-14

### Added

- Add a load gauge over the last renders

- The share of its block that each live render took, in a lock-free ring of the last 1024 renders on the audio thread

- aud_graph_render_load, AudGraphLoad and AUD_GRAPH_LOAD_RENDERS: renders, frames, duration, mean, p99 and maximum of a window, the live renders and overloads since the graph was created

- The p99, the maximum and the overloads of the runs of renders that fill the device buffer

- The gauge stays apart from aud_graph_reset_stats; offline renders are not recorded

- AudGraph.renderLoad(window, bufferFrames) and the value class AudGraphLoad

- Native tests of the window, the wrap, overwritten slots, the runs, offline renders, a slow node and a reader while the audio thread renders

- The bindings and the ABI constants generated again; the gauge in the READMEs and the index

- Add an example that resolves outside a full ticket

- The example takes aud_audio_core from its git tag instead of a sibling checkout that a ticket may not have

- Add helix ^1.12.0 to the dev dependencies

- Add the fixes of the review of the load gauge

- AudGraph.renderLoad takes named arguments window and bufferFrames, documented

- The runs over the device buffer in a function of their own; the overload check under one test of a live render

- Compile-time checks that the ring takes no lock and that a tag tells the laps apart

- The window of AudGraphLoad may be up to one render longer than asked

- The README examples compile; the p99 of 47 voices on the Galaxy Tab S4 is 1.29


## 0.5.1 - 2026-10-12

### Added

- Add event sources for native producers and the engine's timing

- Event sources (interop-003): one lock-free queue per producer, drained after the scheduled events with peek and pop, the per-block budget and the note tracking

- Timing policies fixed and immediate (midi-003); release flushes a source and closes its target's notes with sustain and soft pedal off

- aud_graph_timing: the fitted output time, the reported output latency and the longest period for the control side

- Retiring nodes keep their event routes until they are done, so their note offs arrive

- Dart: AudEventSource, AudGraphTiming, AudSourceDoneNotification; native, stress and Dart tests; the example resolves core through its tag

- Add aud_midi_standard from pub.dev

- aud_midi_standard ^0.1.0 hosted for the tests, as the aud_midi family resolves it (ticket 26)

- The example runs against the ticket's aud_audio_core again

- Add a histogram of the render periods to the timing

- AudGraphTiming carries the gaps between two renders in bins of 100 µs since the last reset of the time filter; offline the block durations

- periodPercentileNs, periodMedianNs, periodP99Ns, periodP999Ns: P of midi-003 without the outliers that the longest gap keeps

- Add the review fixes of the event sources and the timing

- The gap that resets the time filter no longer enters the period histogram

- A retired source frees its slot before it is let go; releases carry over a full block table

- Zombie routes skip edges the transaction disconnected; the timing takes its last read

- Add review fixes of ticket 26

- A packet dropped for a target that takes no events spends the block's budget like a delivered one, in the drain and in the flush of a release

- AudHistogram carries the percentile of the event source and the timing histograms

- AudSourceTiming.fromCode throws an ArgumentError for an unknown code

- liftPedal lifts one pedal of a channel; collectSources returns void

- The capacity of a source is at most 2^20; the Dart example attaches, detaches, sets latencyNs and lists graph.eventSources

- Statics after the public getters; the stress tests carry their numbers in AUD_CHECK_MSG instead of printing them


## 0.5.0 - 2026-10-12

### Added

- Add worker tasks, loads, the cache budget and node messages

- The resources of the process: two worker threads with a lock-free task queue that the audio thread may post to, the sample cache budget (256 MB) with trims of the registered caches, the largest first; a trim requested while one runs is not lost, a smaller budget trims at once on the calling thread

- The host api of ABI 0.4: post_task, begin_load, load_progress, end_load, load_cancelled, register_cache, unregister_cache, cache_changed, cache_budget, report and emit_message

- Loads with ids, progress, cancellation and the last 64 that ended: aud_graph_loads, aud_graph_load_info, aud_graph_cancel_load, aud_graph_wait_loads, AUD_NOTIFY_LOAD

- Messages of nodes: aud_graph_send_message delivers an engine-owned OSC message as AUD_EVENT_MESSAGE, the slots come back on every path; answers through aud_graph_take_messages and AUD_NOTIFY_MESSAGE

- Diagnostics nodes report per block, the watchdog kind AUD_GRAPH_VIOLATION_CONTROL, offline renders that wait for the workers after every block

- The tails of the nodes are read again at every commit, so a tail may follow what a node loaded

- aud_graph_wait_loads reads the tails again; message slots come back when a block is skipped; host events cannot be messages; a reply blob without bytes is empty

- Presets apply their strings in the order of the node's string keys, in the headless host and in Dart

- The headless host takes load ids from set_string and waits for the loads: aud_host_wait_loads

- Dart: AudLoad, AudNodeMessage, AudCacheUsage, AudLoadNotification, AudMessageNotification; AudGraph.setString returns the load id, loads, loadOf, cancelLoad, loadEnded, waitLoads, sendMessage, messages, cacheBudget, cacheUsage, waitTasks; AudHost.waitLoads

- Native tests of the tasks, loads, caches, reports and messages under ASan/UBSan, RealtimeSanitizer and ThreadSanitizer

- Add the native fixes of the ticket 25 review

- Message slots come back when a node with a fixed block is prepared again, ends its fade before its block is full or is destroyed while its wrapper holds a message

- A cache budget above INT64_MAX is INT64_MAX, no limit: UINT64_MAX no longer trims every cache

- The byte checks of messages and replies take no sum that wraps on a 32-bit target

- An offline render waits for the workers before its first block too

- The commit that removes a node cancels its loads; a load that a destroyed node, or one whose create or prepare failed, leaves running ends as AUD_ERROR_CANCELLED; a load begun in create or the first prepare carries the handle of the new node, which a failed node spends

- A load keeps one waiting progress notification; a progress beyond notification_capacity is dropped and counted, a begin or an end never

- A graph counts the tasks its nodes post and waits only for them when it is destroyed

- Messages to and from nodes: at most AUD_GRAPH_MAX_MESSAGE_ARGS (16) arguments and AUD_GRAPH_MESSAGE_BYTES (1000) in the layout of a reply, tags and values counted; AUD_ERROR_CAPACITY beyond them, a reply beyond them is dropped and counted

- The header explains the reports of nodes, the dropped replies and the merged reports of AUD_NOTIFY_DIAGNOSTIC and cites lifecycle-002 and osc-002

- Helpers for the loads, constants for the progress throttle and one wakeListener; a load notification is queued under the lock of its load

- Native tests of every fix under ASan/UBSan, RealtimeSanitizer and ThreadSanitizer

- Add the Dart and doc fixes of the ticket 25 review

- README.md names the new C API and Dart members: aud_tasks_wait_idle, aud_cache_budget, aud_cache_usage, AUD_NOTIFY_MESSAGE, the message limits and capacities, messages_dropped, AUD_GRAPH_VIOLATION_CONTROL; loads, loadOf, cancelLoad, waitLoads, waitTasks, AudHost.waitLoads, AudNodeMessage, AudLoadNotification, AudMessageNotification

- README.de.md says in German what README.md says: ABI 0.4, the resources of the process, the headless host with its loads, the Dart API and the tests

- A diagnostic AUD_ERROR_UNSUPPORTED of a node reads as a refusal of the node, not of the transport

- waitLoads, waitTasks and AudHost.waitLoads round a timeout up to milliseconds: one under a millisecond waits one, not as long as it takes; a negative one throws an ArgumentError

- sendMessage documents the limits of a message and what it throws

- The docs cite lifecycle-002 and osc-002 and name loadOf, the message of a load that ended well, the notifications of the loads and the control calls the watchdog counts

- The error tests check the type and the message; AudCacheUsage and AudNodeMessage get their landmarks


## 0.4.0 - 2026-10-09

### Changed

- Split the Dart API into neutral and ffi parts
- Describe the neutral and ffi APIs in the README

## 0.3.0 - 2026-10-09

### Added

- Add the headless host, stress tests and watchdog (ticket 20)

- Add the headless host aud_host_* (plugin-002): graph documents with presets, state blobs and assets, stable parameter ids, latency and tail, the graph's events for the host

- Park a node for its state calls: no realtime call overlaps them; its events, parameter changes and resets wait for its next block

- Add the output tail and aud_graph_render_host with an event output and a freewheel flag

- Add the debug watchdog behind AUD_GRAPH_WATCHDOG and the user define watchdog

- Add stress tests; run the native tests under ASan/UBSan, RealtimeSanitizer and ThreadSanitizer

- Reserve scheduler places at the enqueue and budget scheduled events per block

- Keep the transport position across prepare and stop; close tracked notes after a restart

- Keep a note on and its own note off in order; only a sounding note retriggers

- Fix two data races the thread sanitizer found: the tap ring and the pending program

- Refuse descriptors without parameter or string ids

- Add AudHost and the asset table of the graph document on the Dart side


## 0.2.0 - 2026-10-08

### Changed

- Build the audio graph engine on ABI 0.3 (ticket 19, step S2)
- Replace the spike chain by compiled render programs with persistent
node instances, transactions, fades and retirement
- Add the realtime queues, the scheduler, the running-note tracker and
the notification thread
- Add the internal transport, the time filter feed and the offline
renderer
- Add the reference nodes oscillator, mixer, filter, feedback and tap
- Add the Dart graph API, the graph document with its JSON schema and
the native tests under the sanitizers
- Apply the review-light fixes: shared helpers, named constants, set and
binary-search lookups, the transport capture split in two
- Describe the graph engine in the changelog

## 0.1.0 - 2026-10-08

### Added

- Add the spike engine with reference nodes

## 0.0.2 - 2026-10-08

### Added

- Initial boilerplate

### Changed

- Record the gg commit state
- Set up GitHub repo settings and branch rules
- Update dev dependencies
