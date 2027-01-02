// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The structures the engine shares between its translation units: node
// instances, edges, programs, queues, the scheduler, the transport and the
// graph itself. Which thread owns a field is noted on it; the realtime
// thread never allocates, so every container here is sized on the control
// thread before it is used.

#ifndef AUD_GRAPH_INTERNAL_HPP
#define AUD_GRAPH_INTERNAL_HPP

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "aud_abi.h"
#include "aud_audio_graph.h"
#include "aud_graph_event_source.hpp"
#include "aud_graph_load.hpp"
#include "aud_semaphore.hpp"
#include "aud_spsc_queue.hpp"
#include "aud_time_filter.h"

// With AUD_GRAPH_RTSAN the realtime path carries Clang's nonblocking
// effect, so that the RealtimeSanitizer checks everything a block calls
// (ticket 20, decision 8); other toolchains see nothing.
#if AUD_GRAPH_RTSAN && defined(__clang__)
#define AUD_NONBLOCKING [[clang::nonblocking]]
#else
#define AUD_NONBLOCKING
#endif

namespace aud {

// The defaults of AudGraphConfig.
constexpr uint32_t kDefaultMaxNodes = 256;
constexpr uint32_t kDefaultMaxConnections = 1024;
constexpr uint32_t kDefaultParamQueueCapacity = 1024;
constexpr uint32_t kDefaultEventQueueCapacity = 4096;
constexpr uint32_t kDefaultSchedulerCapacity = 4096;
constexpr uint32_t kDefaultNotificationCapacity = 1024;
constexpr uint32_t kDefaultMaxEventsPerBlock = 1024;
constexpr double kDefaultFadeSeconds = 0.005;
constexpr double kDefaultMaxTailSeconds = 10.0;
constexpr int64_t kDefaultLookaheadNs = 10000000000LL;
// Segments the transport may split one block into.
constexpr uint32_t kMaxSegments = 16;
// Transport requests waiting for their time.
constexpr uint32_t kMaxPendingRequests = 64;
// Programs the realtime thread can park before the control thread frees
// them; when every slot is taken the adoption waits for the next block.
constexpr size_t kRetiredPrograms = 8;
// The largest channel count of a bus.
constexpr uint32_t kMaxChannels = 64;
// The longest delay line in frames an alignment edge may need.
constexpr uint32_t kMaxAlignmentFrames = 1u << 20;
// Retries of a read of the ring of a tap, or of the timing, while the
// realtime thread writes it.
constexpr uint32_t kTapReadAttempts = 16;
// No reset waits for a node.
constexpr uint32_t kNoReset = UINT32_MAX;
// The defaults of the message capacities (ticket 25).
constexpr uint32_t kDefaultMessageCapacity = 256;
constexpr uint32_t kDefaultReplyCapacity = 256;
// The arguments one message may carry and the bytes it may take in the
// layout of AudGraphMessage (osc-002).
constexpr uint32_t kMaxMessageArgs = AUD_GRAPH_MAX_MESSAGE_ARGS;
constexpr uint32_t kMessageBytes = AUD_GRAPH_MESSAGE_BYTES;
// The diagnostics nodes report in one block (AudHostApi.report), by node
// and code; more are counted together.
constexpr uint32_t kMaxNodeReports = 16;
// The loads that ended which a graph keeps for aud_graph_load_info.
constexpr size_t kKeptLoads = 64;
// A load notifies its progress once it moved by this much, or this long
// after its last notification.
constexpr float kLoadProgressStep = 0.02f;
constexpr int64_t kLoadProgressIntervalNs = 50000000;  // 50 ms

struct NodeInstance;
struct Program;

// ............................................................................
// Commands (interop-002)

enum class CommandKind : uint32_t {
  event,
  cancel,
  closeNotes,
  transport,
  takenBack,  // an event a cancellation of the same block took back
};

// A command of the event queue: an event with its time, a cancellation, the
// closing of the notes at the input `event.port`, or a transport request.
struct Command {
  CommandKind kind = CommandKind::event;
  NodeInstance* instance = nullptr;  // resolved on the control thread
  uint32_t id = 0;      // of a cancellation the first id
  uint32_t lastId = 0;  // of a cancellation
  uint64_t sequence = 0;
  AudEvent event{};
  AudTimestamp at{};
  AudTransportRequest request{};
  bool reserved = false;  // holds a place in the scheduler (ticket 20)
};

// A command of the parameter queue.
struct ParamCommand {
  NodeInstance* instance = nullptr;
  uint32_t param = 0;
  uint32_t rampFrames = 0;
  float value = 0;
  uint64_t sequence = 0;
};

// ............................................................................
// Running notes (interop-002): the engine closes every note it delivered.

// The kind of MIDI in the top bits of a key says how its note off is written;
// it makes no other note: what begins in MIDI 2.0 may end in MIDI 1.0.
struct NoteTracker {
  static constexpr uint32_t kCapacity = 256;
  uint32_t count = 0;
  // type << 28 | group << 24 | channel << 16 | note << 8 | port
  uint32_t notes[kCapacity];

  // Tracks a note on, of the kind of the last one; false when full.
  bool add(uint32_t key) {
    const uint32_t place = placeOf(key);
    if (place == kCapacity) return false;
    if (place == count) count += 1;
    notes[place] = key;
    return true;
  }

  // Whether a note sounds.
  bool contains(uint32_t key) const { return placeOf(key) < count; }

  // Forgets a note.
  void remove(uint32_t key) {
    const uint32_t place = placeOf(key);
    if (place >= count) return;
    notes[place] = notes[count - 1];
    count -= 1;
  }

  // Whether two keys name one note: it is the same in both kinds of MIDI.
  static bool isSame(uint32_t a, uint32_t b) {
    return ((a ^ b) & 0x0FFFFFFFu) == 0;
  }

 private:
  // The place of a note, or the first free one.
  uint32_t placeOf(uint32_t key) const {
    uint32_t place = 0;
    while (place < count && !isSame(notes[place], key)) ++place;
    return place;
  }
};

// The key of a pedal that holds notes: as of a note, its controller with this bit
// in the place of the note.
constexpr uint32_t kPedalKey = 0x8000;

// ............................................................................
// What a node holds of each of the connections that lead to it

// The connection an event came to a node over; where it led to are the node and
// the port of the event.
struct EventOrigin {
  int32_t from = kNoConnection;  // a node, or AUD_GRAPH_NODE
  uint32_t port = 0;

  // Sent to the node itself, or made by the engine.
  static constexpr int32_t kNoConnection = -1;
  // The connection went meanwhile, or the node it came from was reset.
  static constexpr int32_t kGone = -2;

  bool isGone() const { return from == kGone; }
  bool operator==(const EventOrigin& other) const {
    return from == other.from && port == other.port;
  }
};

// A note or a pedal a node got and that has not ended.
struct HeldInput {
  EventOrigin origin;
  uint32_t key = 0;  // with the input it came in on in the port
};

// What a node holds, by who began it: a note two of them play is held by both,
// and the node gets one note off for it. The note trackers tell what sounds and
// not who plays it.
struct HeldInputs {
  // The notes of a tracker and the two pedals of the channels of one group.
  static constexpr uint32_t kCapacity = NoteTracker::kCapacity + 32;
  uint32_t count = 0;
  uint32_t gone = 0;  // how many of them end, unless somebody else holds them
  HeldInput events[kCapacity];

  // Holds an event, once; beyond the capacity it is not held, and ends only as
  // the one who plays it says.
  void begin(uint32_t key, const EventOrigin& origin) {
    uint32_t place = 0;
    while (place < count && !(events[place].origin == origin &&
                              NoteTracker::isSame(events[place].key, key))) {
      ++place;
    }
    if (place == kCapacity) return;
    if (place == count) {
      count += 1;
      gone += origin.isGone() ? 1 : 0;
    }
    events[place] = {origin, key};
  }

  // Forgets what ended, whoever held it.
  void end(uint32_t key) {
    for (uint32_t i = count; i > 0; --i) {
      if (NoteTracker::isSame(events[i - 1].key, key)) removeAt(i - 1);
    }
  }

  // Forgets every note; the pedals stay.
  void endNotes() {
    for (uint32_t i = count; i > 0; --i) {
      if ((events[i - 1].key & kPedalKey) == 0) removeAt(i - 1);
    }
  }

  // The others keep their order, in which they began.
  void removeAt(uint32_t place) {
    gone -= events[place].origin.isGone() ? 1 : 0;
    std::copy(events + place + 1, events + count, events + place);
    count -= 1;
  }

  // Whether somebody else holds the same as an entry.
  bool isShared(uint32_t place) const {
    for (uint32_t i = 0; i < count; ++i) {
      if (i != place && NoteTracker::isSame(events[i].key, events[place].key)) {
        return true;
      }
    }
    return false;
  }

  // Marks what came over a connection `isThere` does not know.
  template <class IsThere>
  void markLost(IsThere&& isThere) {
    for (uint32_t i = 0; i < count; ++i) {
      EventOrigin& origin = events[i].origin;
      if (isThere(origin, events[i].key & 0xff)) continue;
      origin = {EventOrigin::kGone, 0};
      gone += 1;
    }
  }

  // Marks what came from a node, over any connection.
  void markLostFrom(int32_t node) {
    markLost([node](const EventOrigin& origin, uint32_t) {
      return origin.from != node;
    });
  }
};

// ............................................................................
// Scheduled events: a pool with one index heap per time domain, each
// ordered by the domain's value so that the first pending event stops the
// pop.

struct ScheduledEvent {
  NodeInstance* instance = nullptr;  // NULL: the graph's event output
  AudEvent event{};
  AudTimestamp at{};
  int64_t key = 0;  // the time minus the lead, in the domain's unit
  uint32_t id = 0;
  uint64_t sequence = 0;
  bool cancelled = false;
};

struct EventHeap {
  std::vector<uint32_t> items;  // pool indices
};

struct Scheduler {
  std::vector<ScheduledEvent> pool;
  std::vector<uint32_t> freeList;
  EventHeap heaps[3];  // sample, host, beat
  uint32_t count = 0;

  void init(uint32_t capacity);
  bool push(const ScheduledEvent& event);
  // The index of the earliest event of a domain, or UINT32_MAX.
  uint32_t top(uint32_t domain) const;
  void pop(uint32_t domain);
  void release(uint32_t index);
  // Removes events: those of `instance` (or all when NULL) with an id from
  // `first` to `last`; `removed` sees each of them before its place is freed.
  // Returns the number removed.
  uint32_t cancel(const NodeInstance* instance, uint32_t first, uint32_t last,
                  void (*removed)(void* user, const AudEvent& event),
                  void* user);

 private:
  int64_t keyOf(uint32_t index) const;
  bool less(uint32_t a, uint32_t b) const;
  void siftUp(EventHeap& heap, size_t position);
  void siftDown(EventHeap& heap, size_t position);
};

// ............................................................................
// Messages of nodes (osc-002, ticket 25)

// A message on its way to its node: the control thread fills a free slot,
// the event carries a pointer to `message` in words 0 and 1 and the index
// of the slot in word 2, and the realtime thread frees the slot when the
// node has processed the event or when the event is dropped. `data` holds
// the path, the texts and the blobs, a part of the message's bytes.
struct MessageSlot {
  std::atomic<bool> busy{false};
  AudMessage message{};
  AudMessageArg args[kMaxMessageArgs];
  char data[kMessageBytes];
};

// A diagnostic a node reported in the block.
struct NodeReport {
  int32_t node = 0;
  int32_t code = 0;
  uint32_t count = 0;
};

// ............................................................................
// Loads (lifecycle-002, ticket 25)

struct Load {
  int32_t id = 0;
  int32_t node = 0;
  std::string name;
  std::string message;
  std::atomic<float> progress{0};
  std::atomic<int32_t> result{AUD_PENDING};
  std::atomic<bool> cancelled{false};
  int64_t startNs = 0;
  int64_t endNs = 0;
  float notifiedProgress = 0;  // the progress of the last notification
  int64_t notifiedNs = 0;
};

// A notification of a load for the control thread; a progress may be
// replaced by a newer one of the same load while it waits.
struct ControlNotification {
  AudGraphNotification notification{};
  bool progress = false;
};

// ............................................................................
// Nodes and edges

enum class Builtin : uint8_t { none, feedback };

// Re-blocks a node without AUD_NODE_CAP_VARIABLE_BLOCK (graph-002): the
// inner process sees blocks of exactly `blockSize` frames; the output lags
// by one block.
struct FixedBlockWrapper {
  uint32_t blockSize = 0;
  uint32_t fill = 0;
  std::vector<std::vector<float>> inputs;   // channel-major, blockSize each
  std::vector<std::vector<float>> outputs;  // channel-major
  std::vector<float*> inputPointers;
  std::vector<float*> outputPointers;
  std::vector<AudAudioBus> inputBuses;
  std::vector<AudAudioBus> outputBuses;
  std::vector<AudEvent> events;
  uint32_t numEvents = 0;
  uint32_t dropped = 0;
  bool primed = false;
};

// A node instance (graph-003): persistent, addressed by a stable handle.
struct NodeInstance {
  // Control thread.
  int32_t handle = 0;
  const AudNodeDescriptor* descriptor = nullptr;
  Builtin builtin = Builtin::none;
  // AUD_NODE_CAP_PASSES_EVENTS (ticket 37): the nodes behind it track the
  // notes it hands them, so its tracker refuses no note on, and a stop, a
  // prepare or a reset closes there only the notes it handed out of the
  // graph.
  bool passesEvents = false;
  void* instance = nullptr;
  std::vector<uint32_t> inputChannels;
  std::vector<uint32_t> outputChannels;
  uint32_t latency = 0;  // own latency plus the fixed block
  uint32_t tail = 0;
  std::unique_ptr<FixedBlockWrapper> wrapper;
  bool committed = false;  // part of a published program
  bool retired = false;    // removed by a committed transaction
  uint64_t retireSequence = 0;
  uint32_t programs = 0;  // programs alive that reference the instance
  uint32_t lead = 0;      // of the last compiled program
  // Feedback (graph-001): a delay line of at least max_frames.
  uint32_t delayFrames = 0;
  std::vector<float> delayLine;  // channels x delayFrames
  uint32_t delayPos = 0;
  // Realtime thread.
  uint32_t rtIndex = UINT32_MAX;  // index in the adopted program
  NoteTracker notes;
  // The notes the node got a note on of and no end yet. `notes` is ahead of
  // it while the note off that closes one waits for a parked node.
  NoteTracker sounding;
  // The keys of the note offs the block brought so far, of the block
  // `closedBlock` only: a note off ranks first only as the first of its
  // pitch (rankOf).
  NoteTracker closedNotes;
  uint64_t closedBlock = UINT64_MAX;
  // The parameters the events of the block `changedBlock` change, a bit for
  // each index modulo 64.
  uint64_t changedParams = 0;
  uint64_t changedBlock = UINT64_MAX;
  // The notes a node that passes its events on handed out of the graph,
  // each with the output it left on in the port of its key (ticket 37).
  NoteTracker passedNotes;
  // The notes and the pedals the node got, by the connection they came over.
  HeldInputs heldInputs;
  bool rtRetired = false;
  bool rtDone = false;
  // A transport reset that came while the node was parked (ticket 20); it
  // runs before the node's next process call.
  uint32_t pendingReset = kNoReset;
  bool rtParked = false;  // the last block skipped the node
  // It was reset: its next process call is the one to end what it sent before.
  bool rtReset = false;
  // The last block a stop or a reset took out the notes that waited.
  uint64_t takenOutBlock = UINT64_MAX;
  bool rtStopped = false;        // the transport was stopped at the last block
  uint32_t fadeRemaining = 0;    // the incoming fade
  uint32_t tailRemaining = 0;    // the tail, or the outgoing fade
  // Realtime thread writes, control thread reads.
  std::atomic<bool> done{false};
  // Control thread sets for a state call (ticket 20). While it is set the
  // realtime thread makes no call of the vtable: process is skipped,
  // set_param travels as an event, a reset waits; the node's events wait
  // for the next block. Sequentially consistent, like the state.
  std::atomic<bool> parked{false};
};

// The identity of an audio connection.
struct AudioEdgeId {
  int32_t from = 0;
  uint32_t fromBus = 0;
  int32_t to = 0;
  uint32_t toBus = 0;
  uint32_t flags = 0;

  bool sameEnds(const AudioEdgeId& other) const {
    return from == other.from && fromBus == other.fromBus && to == other.to &&
           toBus == other.toBus;
  }
};

// The identity of an event connection.
struct EventEdgeId {
  int32_t from = 0;
  uint32_t fromPort = 0;
  int32_t to = 0;
  uint32_t toPort = 0;

  bool operator==(const EventEdgeId& other) const {
    return order() == other.order();
  }
  bool operator<(const EventEdgeId& other) const {
    return order() < other.order();
  }

 private:
  std::tuple<int32_t, uint32_t, int32_t, uint32_t> order() const {
    return {from, fromPort, to, toPort};
  }
};

// An audio connection with its state (graph-003): shared by every program
// that contains it, so fades and alignment delays survive a recompile.
struct Edge {
  // Control thread.
  AudioEdgeId id;
  bool retiring = false;  // removed, fading out
  uint32_t programs = 0;  // programs alive that reference the edge
  uint32_t delayFrames = 0;
  uint32_t delayChannels = 0;
  std::vector<float> delayLine;  // channels x delayFrames
  // Realtime thread; a fresh edge starts silent and fades in.
  uint32_t delayPos = 0;
  float gain = 0;
  float target = 0;
  uint32_t remaining = 0;
  // Control thread sets, realtime thread clears at the adoption.
  std::atomic<bool> fadeInPending{false};
  // Realtime thread writes, control thread reads.
  std::atomic<bool> inactive{false};
};

// A note or a pedal that left the graph over a connection and has not ended.
struct HeldEvent {
  EventEdgeId route;
  uint32_t key = 0;   // the key of what is held, without the port
  bool ends = false;  // it ends with the next block that has room
};

// What the graph holds at the event input of its host. It ends here when its
// connection goes, or when its node was reset and does not end it. Each
// connection holds its own, for the same note may leave over several.
struct HeldEvents {
  static constexpr uint32_t kCapacity = 256;
  uint32_t count = 0;
  uint32_t ending = 0;  // how many of them end
  HeldEvent events[kCapacity];

  // Holds an event, once; beyond the capacity it is not held and never ended.
  void add(const HeldEvent& event) {
    const uint32_t place = placeOf(event);
    if (place == kCapacity) return;
    if (place == count) {
      count += 1;
    } else if (events[place].ends) {
      ending -= 1;  // it began again meanwhile
    }
    events[place] = event;
  }

  // Forgets an event that ended.
  void remove(const HeldEvent& event) {
    const uint32_t place = placeOf(event);
    if (place < count) removeAt(place);
  }

  void removeAt(uint32_t place) {
    if (events[place].ends) ending -= 1;
    events[place] = events[count - 1];
    count -= 1;
  }

  // Has everything end that left over a connection `isThere` does not know.
  template <class IsThere>
  void endLost(IsThere&& isThere) {
    for (uint32_t i = 0; i < count; ++i) {
      if (!isThere(events[i].route)) end(events[i]);
    }
  }

  // Has everything end that left the graph from a node, or from its own input.
  void endFrom(int32_t node) {
    for (uint32_t i = 0; i < count; ++i) {
      if (events[i].route.from == node) end(events[i]);
    }
  }

 private:
  void end(HeldEvent& event) {
    if (event.ends) return;
    event.ends = true;
    ending += 1;
  }

  // The place of an event, or the first free one.
  uint32_t placeOf(const HeldEvent& event) const {
    uint32_t place = 0;
    while (place < count && !isSame(events[place], event)) ++place;
    return place;
  }

  static bool isSame(const HeldEvent& a, const HeldEvent& b) {
    return NoteTracker::isSame(a.key, b.key) && a.route == b.route;
  }
};

// The topology the control thread edits.
struct Topology {
  std::vector<AudioEdgeId> audio;
  std::vector<EventEdgeId> events;
};

// ............................................................................
// Programs (graph-001)

enum class SlotKind : uint8_t { pool, input, output, silence };

// One channel buffer a job reads or writes.
struct Slot {
  SlotKind kind = SlotKind::silence;
  uint32_t index = 0;    // pool buffer, or host bus
  uint32_t channel = 0;  // of the host bus
};

enum class JobKind : uint8_t {
  clear,
  mix,
  node,
  feedbackRead,
  feedbackWrite,
};

// A step of the render program.
struct Job {
  JobKind kind = JobKind::clear;
  uint32_t node = 0;  // program node index
  Edge* edge = nullptr;
  bool assign = false;  // mix: write instead of add
  uint32_t srcRef = 0;  // first index into Program::slotRefs
  uint32_t srcChannels = 0;
  uint32_t dstRef = 0;
  uint32_t dstChannels = 0;
};

// A bus of a node inside a program.
struct BusBinding {
  uint32_t ref = 0;  // first index into Program::slotRefs
  uint32_t channels = 0;
};

// Where an event output leads.
struct EventRoute {
  uint32_t fromNode = 0;  // program node index; UINT32_MAX for the graph
  uint32_t fromPort = 0;
  uint32_t toNode = 0;  // UINT32_MAX for the graph
  uint32_t toPort = 0;
};

// A node inside a program.
struct ProgramNode {
  NodeInstance* instance = nullptr;
  uint32_t firstInputBus = 0;  // into Program::buses
  uint32_t numInputBuses = 0;
  uint32_t firstOutputBus = 0;
  uint32_t numOutputBuses = 0;
  uint32_t lead = 0;
  bool skip = false;  // done rendering
};

// An immutable render program; the realtime thread adopts it at a block
// start and the control thread frees it afterwards.
struct Program {
  uint32_t revision = 0;
  bool first = false;  // the first program: edges start at full gain
  uint32_t maxFrames = 0;
  uint32_t outputLatency = 0;
  uint32_t outputTail = 0;  // or AUD_TAIL_INFINITE
  std::vector<ProgramNode> nodes;
  std::vector<Job> jobs;
  std::vector<Slot> slots;
  std::vector<uint32_t> slotRefs;
  std::vector<BusBinding> bindings;
  std::vector<AudAudioBus> buses;
  std::vector<float*> channelPointers;  // the storage the buses point into
  std::vector<float*> slotPointers;     // per slot, patched every block
  std::vector<float> pool;
  uint32_t poolBuffers = 0;
  std::vector<Edge*> edges;    // every edge referenced
  std::vector<Edge*> fadeIn;   // new edges
  std::vector<Edge*> fadeOut;  // retiring edges
  std::vector<NodeInstance*> retire;  // instances newly retired
  std::vector<EventRoute> routes;     // sorted by (fromNode, fromPort)
  // The event connections, sorted: what is held over one that is not among them
  // ends. The input of a node is cut to what the key of a note has of it.
  std::vector<EventEdgeId> connections;
  // The block events one event of the graph's event output becomes.
  uint32_t graphFanout = 0;

  bool has(const EventEdgeId& connection) const {
    return std::binary_search(connections.begin(), connections.end(),
                              connection);
  }
};

// ............................................................................
// Transport (time-001)

struct PendingRequest {
  AudTransportRequest request{};
  bool used = false;
};

// The internal transport provider: an anchor of a beat at a sample
// position and a tempo, so that positions never drift.
struct InternalTransport {
  bool playing = false;
  double tempo = 120;
  uint32_t numerator = 4;
  uint32_t denominator = 4;
  bool looping = false;
  int64_t loopStart = 0;
  int64_t loopEnd = 0;
  int64_t anchorSample = 0;
  int64_t anchorBeat = 0;  // ticks at anchorSample
  PendingRequest pending[kMaxPendingRequests];
};

// One registered transport provider.
struct TransportProvider {
  std::string id;
  const AudTransportProviderVTable* vtable = nullptr;
  void* provider = nullptr;
  uint32_t capabilities = 0;
};

// ............................................................................
// The per-block event table

// The rank of an event among those of its node at one offset (interop-002).
// What waited for a parked node goes before all of the block: its time came
// in a block before. What is late comes next, behind the note offs of a stop or
// a reset, which belong to the notes from before.
enum : uint32_t {
  kRankWaited,
  kRankClosed,   // the note offs that close what runs
  kRankLate,     // behind their time, in the order of their times
  kRankNoteOff,  // the first of a pitch that sounds
  kRankOther,
  kRankNoteOn,  // and the note offs behind one
};

// An entry of the table, ordered by node, offset, rank, the time of a late
// one, sequence and arrival (comesBefore). Several paths add events of one sequence - every event of a
// render request, the note offs that close the notes of a node, the events
// that waited for a parked node, an event of the graph's event output on two
// inputs of one node -; the place an event took in the table keeps them in
// the order they came (ticket 37).
struct BlockEvent {
  uint32_t node = 0;  // program node index
  uint32_t rank = kRankOther;
  uint64_t sequence = 0;
  uint32_t arrival = 0;  // the place in the table before the sort
  // Of a late one: the frames from the block start to its time, and its rank
  // among those of the same time.
  double due = 0;
  uint32_t lateRank = 0;
  EventOrigin origin;
  AudEvent event{};
};

// Where the time of an event, less the lead of its node, lies in a block: at an
// offset, or `due` frames before its start; then the event goes to the start.
struct Place {
  uint32_t offset = 0;
  bool isLate = false;
  double due = 0;
};

struct EmittedEvent {
  AudEvent event{};
  EventOrigin origin;
  uint32_t next = UINT32_MAX;
};

// An event of a parked node, kept for the next block (ticket 20). Those of one
// node stand in the order of their times.
struct DeferredEvent {
  NodeInstance* instance = nullptr;
  AudEvent event{};
  EventOrigin origin;
};

struct NodeRange {
  uint32_t begin = 0;
  uint32_t end = 0;
  uint32_t emittedHead = UINT32_MAX;
  uint32_t emittedTail = UINT32_MAX;
};

// Diagnostics counted per block and reported once per block.
struct BlockDiagnostics {
  uint32_t late = 0;
  uint32_t retired = 0;
  uint32_t overflow = 0;  // block table or emitted arena
  uint32_t schedulerFull = 0;
  uint32_t trackerFull = 0;
  int32_t trackerFullNode = 0;  // the last node whose tracker refused
  uint32_t transportRefused = 0;
};

// ............................................................................
// The timing of the engine for the control side (ticket 26): the realtime
// thread writes it at the end of every block under a seqlock - the
// generation is odd while it writes -, the fields are relaxed atomics so
// that a torn read is no data race.
struct TimingSnapshot {
  std::atomic<uint32_t> generation{0};
  std::atomic<uint32_t> flags{0};
  std::atomic<double> sampleRate{0};
  std::atomic<int64_t> samplePosition{0};
  std::atomic<int64_t> hostTimeNs{0};
  std::atomic<uint32_t> frames{0};
  std::atomic<uint32_t> outputLatencyFrames{0};
  std::atomic<int64_t> maxPeriodNs{0};
  std::atomic<int64_t> nominalPeriodNs{0};
  std::atomic<uint32_t> timeFilterResets{0};
};

}  // namespace aud

// ............................................................................
// The graph

struct AudGraph {
  // Configuration, control thread.
  AudGraphConfig config{};
  std::vector<uint32_t> inputChannels;
  std::vector<uint32_t> outputChannels;
  double sampleRate = 48000;
  uint32_t maxFrames = 0;
  uint32_t fadeFrames = 0;
  uint32_t maxTailFrames = 0;
  int64_t lookaheadNs = 0;
  AudHostApi hostApi{};
  std::vector<const AudNodeDescriptor*> types;
  std::vector<aud::TransportProvider> providers;
  int32_t selectedProvider = -1;  // index, -1 internal

  // Lifecycle.
  std::atomic<uint32_t> state{AUD_GRAPH_CREATED};
  std::atomic<bool> inFlight{false};

  // Instances and topology, control thread.
  std::vector<std::unique_ptr<aud::NodeInstance>> instances;
  int32_t nextHandle = 1;
  // The instance aud_graph_create_node creates and prepares, not yet one of
  // `instances`: a load its package begins meanwhile is its (ticket 25).
  aud::NodeInstance* creating = nullptr;
  std::vector<std::unique_ptr<aud::Edge>> edges;
  std::vector<std::unique_ptr<aud::Edge>> zombieEdges;
  aud::Topology topology;
  aud::Topology working;
  std::vector<int32_t> workingRemoved;
  bool transactionOpen = false;
  uint32_t nextRevision = 1;
  uint32_t outputLatency = 0;
  uint32_t outputTail = 0;
  bool hasProgram = false;

  // Program hand-over.
  std::atomic<aud::Program*> pending{nullptr};
  std::atomic<aud::Program*> retired[aud::kRetiredPrograms]{};
  aud::Program* current = nullptr;  // realtime thread
  std::atomic<uint32_t> adoptedRevision{0};
  // The program whose connections were compared with what is held, realtime
  // thread.
  uint32_t comparedRevision = 0;
  aud::HeldEvents held;  // what left the graph and sounds, realtime thread

  // Queues.
  std::unique_ptr<AudSpscQueue<aud::Command>> commands;
  std::unique_ptr<AudSpscQueue<aud::ParamCommand>> params;
  uint64_t nextSequence = 1;  // control thread
  std::atomic<uint64_t> poppedSequence{0};
  aud::Scheduler scheduler;  // realtime thread
  std::atomic<uint32_t> scheduledCount{0};
  // Places of the scheduler taken by events with a time: the control thread
  // reserves one per event before the enqueue, the realtime thread gives it
  // back when the event leaves the queue or the scheduler (ticket 20).
  std::atomic<uint32_t> schedulerReserved{0};

  // Event sources (ticket 26). The control thread owns the list and the
  // slots; the realtime thread reads the slots at every block and nulls a
  // slot once it let go of its retired source.
  std::vector<std::unique_ptr<AudEventSource>> sources;
  std::atomic<AudEventSource*> sourceSlots[aud::kMaxEventSources]{};
  // Realtime thread: the order of the events the sources deliver, behind
  // those of the queues at the same offset and rank.
  uint64_t sourceSequence = uint64_t{1} << 62;

  // Notifications.
  std::unique_ptr<AudSpscQueue<AudGraphNotification>> notifications;
  std::atomic<uint64_t> notificationsDropped{0};
  AudSemaphore wake;
  std::thread notifier;
  std::atomic<bool> stopNotifier{false};
  std::atomic<bool> wakePending{false};
  std::atomic<AudGraphListener> listener{nullptr};
  std::atomic<void*> listenerUser{nullptr};
  bool blockNotified = false;  // realtime: a notification was pushed

  // Time, realtime thread.
  AudTimeFilter filter{};
  bool synthesizedValid = false;
  int64_t synthesizedOrigin = 0;
  int64_t synthesizedSample = 0;
  std::atomic<int64_t> samplePosition{0};
  std::atomic<uint32_t> filterResets{0};
  AudStreamTime streamTime{};
  AudTransportSegment segments[aud::kMaxSegments];
  AudTransportSnapshot snapshot{};
  bool lastPlaying = false;
  bool pendingSeek = false;  // an immediate seek flags the first segment
  // A stop or a prepare reset the nodes while no block rendered; the first
  // block after the restart closes their tracked notes (ticket 20). The
  // control thread writes it before the state becomes running again.
  bool closeNotesPending = false;
  // The timing for the control side (ticket 26), realtime thread: the
  // start of the last render, the longest gap since the reset of the time
  // filter and the histogram of the gaps - relaxed counters any thread
  // reads, one bin per render.
  int64_t lastRenderStartNs = 0;
  bool lastRenderValid = false;
  int64_t maxPeriodNs = 0;
  std::atomic<uint64_t> periodHistogram[AUD_GRAPH_PERIOD_BINS + 1]{};
  aud::TimingSnapshot timing;

  // Transport, realtime thread, published through atomics.
  aud::InternalTransport transport;
  std::atomic<uint32_t> publishedPlaying{0};
  std::atomic<int64_t> publishedBeat{0};
  std::atomic<double> publishedTempo{120};
  std::atomic<uint32_t> publishedNumerator{4};
  std::atomic<uint32_t> publishedDenominator{4};
  std::atomic<uint32_t> publishedLooping{0};
  std::atomic<int64_t> publishedLoopStart{0};
  std::atomic<int64_t> publishedLoopEnd{0};

  // Per-block scratch, sized by the configuration.
  std::vector<aud::Command> popped;
  uint32_t numPopped = 0;
  // The parameters the block set by a call of their node.
  std::vector<aud::ParamCommand> paramsSet;
  uint32_t numParamsSet = 0;
  std::vector<aud::BlockEvent> blockEvents;
  uint32_t numBlockEvents = 0;
  uint64_t blockSerial = 0;  // counts the blocks of the realtime thread
  std::vector<AudEvent> nodeEvents;
  std::vector<aud::EventOrigin> nodeOrigins;  // of each of them
  std::vector<aud::EmittedEvent> emitted;
  uint32_t numEmitted = 0;
  std::vector<aud::DeferredEvent> deferred;  // of parked nodes
  uint32_t numDeferred = 0;
  std::vector<aud::NodeRange> nodeRanges;
  std::vector<float> silence;
  // The fade of the output: the control thread says what it wants, the
  // realtime thread keeps the place on the ramp, 0 silent, fadeFrames full.
  std::atomic<uint32_t> outputAudible{1};
  uint32_t outputFade = 0;
  aud::BlockDiagnostics diagnostics;
  uint32_t currentNode = UINT32_MAX;  // the node job that runs
  bool offline = false;
  bool stateObserved = false;
  // The host's event output of the block, realtime thread (ticket 20).
  AudHostRenderRequest* hostRequest = nullptr;

  // Messages of nodes (ticket 25). The control thread fills the slots, the
  // realtime thread frees them; the replies travel the other way.
  std::unique_ptr<aud::MessageSlot[]> messageSlots;
  uint32_t numMessageSlots = 0;
  uint32_t nextMessageSlot = 0;  // control thread: where the search starts
  std::unique_ptr<AudSpscQueue<AudGraphMessage>> replies;
  std::atomic<uint64_t> messagesDropped{0};
  // Realtime thread, per block.
  uint32_t blockMessages = 0;
  uint32_t blockMessagesDropped = 0;
  int32_t blockMessagesDroppedNode = 0;
  aud::NodeReport nodeReports[aud::kMaxNodeReports];
  uint32_t numNodeReports = 0;
  uint32_t nodeReportsMerged = 0;  // reports that found no free entry

  // Loads (ticket 25): the control thread begins them, workers report.
  std::mutex loadsMutex;
  std::condition_variable loadsChanged;
  std::vector<std::unique_ptr<aud::Load>> loads;
  // Notifications of the control side and the workers, taken with those of
  // the realtime thread; guarded by loadsMutex.
  std::vector<aud::ControlNotification> controlNotifications;
  // The tasks the graph's nodes posted that wait or run: the graph waits
  // for them when it goes, not for those of other graphs (ticket 25).
  std::atomic<uint32_t> tasks{0};

  // Counters the realtime thread writes and the control thread reads.
  std::atomic<uint64_t> blocksRendered{0};
  std::atomic<uint64_t> framesRendered{0};
  std::atomic<int64_t> renderMax{0};
  std::atomic<int64_t> renderSum{0};
  std::atomic<uint64_t> eventsDelivered{0};
  std::atomic<uint64_t> eventsLate{0};
  std::atomic<uint64_t> eventsDropped{0};
  std::atomic<uint64_t> paramsApplied{0};
  std::atomic<uint64_t> rejected{0};
  std::atomic<uint64_t> overloads{0};
  std::atomic<float> outputPeak{0};
  std::atomic<uint64_t> realtimeViolations{0};

  // The load gauge (ticket 29): the realtime thread records every live
  // render, any other thread reads it; aud_graph_reset_stats leaves it.
  aud::LoadGauge loadGauge;
};

namespace aud {

// ............................................................................
// Functions the translation units share

// aud_graph.cpp
NodeInstance* instanceOf(AudGraph* graph, int32_t handle);

// aud_graph_compiler.cpp: compiles the topology into a program; returns
// NULL with the error code written.
Program* compileProgram(AudGraph* graph, const Topology& topology,
                        int32_t* error);

// aud_graph_render.cpp
void prepareRealtime(AudGraph* graph);
void resetTime(AudGraph* graph);
void resetTransport(AudGraph* graph);
void anchorTransport(AudGraph* graph);
void publishTransportState(AudGraph* graph);
int32_t renderBlock(AudGraph* graph,
                    const AudRenderRequest* request) AUD_NONBLOCKING;
void emitEvent(AudGraph* graph, void* instance, const AudEvent* event);
// [realtime] A node sends a message to the control thread (ticket 25).
void emitMessage(AudGraph* graph, void* instance, const AudMessage* message);
// [realtime] A node reports a diagnostic for the block (ticket 25).
void reportNode(AudGraph* graph, void* instance, int32_t code, uint32_t count);
// [realtime, control] Frees the message slot of a message event; nothing
// for other events.
void releaseMessage(AudGraph* graph, const AudEvent& event);
// [realtime, control] Frees the message slots of the events the fixed-block
// wrapper of an instance holds for a block it will never render (ticket
// 25); the thread that owns the instance calls it.
void releaseWrapped(AudGraph* graph, NodeInstance* instance);
// [realtime, control] Wakes the listener through the notification thread
// unless a wake waits already.
void wakeListener(AudGraph* graph);
int64_t beatNow(AudGraph* graph);

// aud_graph_nodes.cpp: registers the reference nodes.
int32_t registerReferenceNodes(const AudHostApi* host);

}  // namespace aud

#endif  // AUD_GRAPH_INTERNAL_HPP
