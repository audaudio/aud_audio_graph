// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'aud_graph_client.dart';
import 'aud_graph_exception.dart';
import 'aud_graph_node.dart';

// #############################################################################
/// An audio connection between two buses, as the graph records it.
typedef AudConnection = ({
  int from,
  int fromBus,
  int to,
  int toBus,
  bool lowLatency,
});

/// An event connection between two ports, as the graph records it.
typedef AudEventConnection = ({int from, int fromPort, int to, int toPort});

/// The kinds of edits of a transaction.
enum AudEditKind {
  /// An audio connection was added.
  connect,

  /// An audio connection was removed.
  disconnect,

  /// An event connection was added.
  connectEvents,

  /// An event connection was removed.
  disconnectEvents,

  /// A node was removed.
  remove,
}

/// One edit of a transaction in the order it was made: [what] is an
/// [AudConnection], an [AudEventConnection] or an [AudNode].
typedef AudEdit = ({AudEditKind kind, Object what});

// #############################################################################
/// The engine side of a transaction: applies one edit and returns its result
/// code; the native graph implements it over its C API, a remote one over its
/// copy of the document.
abstract interface class AudGraphEdits {
  /// Connects output bus [fromBus] of [from] to input bus [toBus] of [to].
  int connect(
    int from,
    int fromBus,
    int to,
    int toBus, {
    required bool lowLatency,
  });

  /// Removes an audio connection.
  int disconnect(int from, int fromBus, int to, int toBus);

  /// Connects event output [fromPort] of [from] to event input [toPort] of
  /// [to].
  int connectEvents(int from, int fromPort, int to, int toPort);

  /// Removes an event connection.
  int disconnectEvents(int from, int fromPort, int to, int toPort);

  /// Removes the node with [handle].
  int remove(int handle);
}

// #############################################################################
/// The edits of one transaction (graph-003): `AudGraphClient.transaction` opens
/// it, hands it to the edits and commits it; every edit goes to the engine
/// at once and is checked there, the commit compiles them into one
/// program.
class AudGraphTransaction {
  /// Creates the transaction of [graph] applying its edits through [edits];
  /// `AudGraphClient.transaction` does this.
  AudGraphTransaction(this.graph, AudGraphEdits edits) : _edits = edits;

  /// The graph.
  final AudGraphClient graph;

  final AudGraphEdits _edits;

  /// The audio connections added.
  final List<AudConnection> connected = [];

  /// The audio connections removed.
  final List<AudConnection> disconnected = [];

  /// The event connections added.
  final List<AudEventConnection> eventsConnected = [];

  /// The event connections removed.
  final List<AudEventConnection> eventsDisconnected = [];

  /// The nodes removed.
  final List<AudNode> removed = [];

  /// Every edit in the order it was made.
  final List<AudEdit> edits = [];

  // ...........................................................................
  /// Connects an output bus of [from] to an input bus of [to]; the graph
  /// itself is `graph.io`. With [lowLatency] the connection opts out of
  /// the latency alignment at its destination (graph-001).
  void connect(
    AudNode from,
    AudNode to, {
    int fromBus = 0,
    int toBus = 0,
    bool lowLatency = false,
  }) {
    AudGraphException.check(
      _edits.connect(
        from.handle,
        fromBus,
        to.handle,
        toBus,
        lowLatency: lowLatency,
      ),
      'connect ${from.name}:$fromBus to ${to.name}:$toBus',
    );
    final connection = (
      from: from.handle,
      fromBus: fromBus,
      to: to.handle,
      toBus: toBus,
      lowLatency: lowLatency,
    );
    connected.add(connection);
    edits.add((kind: AudEditKind.connect, what: connection));
  }

  /// Removes an audio connection.
  void disconnect(AudNode from, AudNode to, {int fromBus = 0, int toBus = 0}) {
    AudGraphException.check(
      _edits.disconnect(from.handle, fromBus, to.handle, toBus),
      'disconnect ${from.name}:$fromBus from ${to.name}:$toBus',
    );
    final connection = (
      from: from.handle,
      fromBus: fromBus,
      to: to.handle,
      toBus: toBus,
      lowLatency: false,
    );
    disconnected.add(connection);
    edits.add((kind: AudEditKind.disconnect, what: connection));
  }

  /// Connects an event output of [from] to an event input of [to].
  void connectEvents(
    AudNode from,
    AudNode to, {
    int fromPort = 0,
    int toPort = 0,
  }) {
    AudGraphException.check(
      _edits.connectEvents(from.handle, fromPort, to.handle, toPort),
      'connect events of ${from.name}:$fromPort to ${to.name}:$toPort',
    );
    final connection = (
      from: from.handle,
      fromPort: fromPort,
      to: to.handle,
      toPort: toPort,
    );
    eventsConnected.add(connection);
    edits.add((kind: AudEditKind.connectEvents, what: connection));
  }

  /// Removes an event connection. The notes and the pedals that went over it
  /// end with the next block; what something else plays into the same input
  /// goes on.
  void disconnectEvents(
    AudNode from,
    AudNode to, {
    int fromPort = 0,
    int toPort = 0,
  }) {
    AudGraphException.check(
      _edits.disconnectEvents(from.handle, fromPort, to.handle, toPort),
      'disconnect events of ${from.name}:$fromPort from ${to.name}:$toPort',
    );
    final connection = (
      from: from.handle,
      fromPort: fromPort,
      to: to.handle,
      toPort: toPort,
    );
    eventsDisconnected.add(connection);
    edits.add((kind: AudEditKind.disconnectEvents, what: connection));
  }

  /// Removes [node] with its connections; the instance retires at the
  /// commit and is freed once its fade or tail has passed. The notes and the
  /// pedals it played, into the nodes behind it or out of the graph, end with
  /// the next block, also those it began itself.
  void remove(AudNode node) {
    AudGraphException.check(_edits.remove(node.handle), 'remove ${node.name}');
    removed.add(node);
    edits.add((kind: AudEditKind.remove, what: node));
  }
}
