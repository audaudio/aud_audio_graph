// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:async';

import 'package:aud_audio_core/aud_audio_core.dart';

import 'aud_graph_client.dart';
import 'aud_graph_document.dart';
import 'aud_graph_exception.dart';
import 'aud_graph_node.dart';
import 'aud_graph_transaction.dart';
import 'aud_node_message.dart';

// #############################################################################
/// The way to a graph in another process or isolate: two directions that carry
/// JSON objects, in their order and without loss. A shell of a plugin gives
/// one over the connection of its editor.
class AudGraphLink {
  /// Creates a link that sends with [send] and hears [received]; the link is
  /// closed when [received] is done.
  AudGraphLink({required this.send, required this.received});

  /// Sends an object to the instance.
  final void Function(Map<String, Object?> json) send;

  /// The objects the instance sends.
  final Stream<Map<String, Object?>> received;
}

// #############################################################################
/// A graph that runs somewhere else, e.g. in the plugin instance an editor
/// belongs to, with the API of a graph of this process.
///
/// The graph keeps a copy of the document of the instance. Calls change the
/// copy, are checked against it and the node types, and return at once; the
/// instance follows, and its answers complete [adopted]. What the instance
/// refuses is taken back: the copy is the last document the instance
/// confirmed, with the edits that are still under way. An error nobody awaited
/// in [adopted] arrives on [errors].
///
/// Times are sample positions of the instance ([AudTimestamp.sample]) or
/// immediate; another kind throws an [ArgumentError], because the clocks of
/// this process mean nothing there.
class AudRemoteGraph implements AudGraphClient {
  AudRemoteGraph._(this._link);

  /// Opens the graph at the other end of [link]: asks for its document and its
  /// node types and waits for them. Throws an [AudGraphException] when the
  /// link closes before they arrive.
  static Future<AudRemoteGraph> open(AudGraphLink link) async {
    final graph = AudRemoteGraph._(link);
    graph._subscription = link.received.listen(
      graph._receive,
      onError: graph._lost,
      onDone: graph._lost,
    );
    link.send({'kind': 'open'});
    await graph._opened.future;
    return graph;
  }

  // ...........................................................................
  // The state

  final AudGraphLink _link;
  late final StreamSubscription<Map<String, Object?>> _subscription;
  final Completer<void> _opened = Completer();
  final StreamController<AudNodeMessage> _messages =
      StreamController.broadcast();
  final StreamController<AudGraphException> _errors =
      StreamController.broadcast();

  late List<AudNodeDescriptor> _nodeTypes;
  late AudNode _io;

  // What the instance confirmed last, and what it will be with the edits that
  // are under way and those that wait for the next transaction.
  _Copy _confirmed = _Copy();
  _Copy _live = _Copy();
  final List<_Batch> _underWay = [];
  final List<_Edit> _waiting = [];

  // The files string settings can name; the instance hears of one with the
  // first setting that uses it.
  final Map<String, AudGraphAsset> _assets = {};

  int _nextHandle = 1;
  int _nextId = 1;
  int _adoptedRevision = 0;
  _RemoteEdits? _open;
  AudGraphException? _closed;

  // By the number of a transaction: the revision the instance gave it, and
  // the error it was refused with.
  final Map<int, int> _revisions = {};
  final Map<int, AudGraphException> _refused = {};
  final Map<int, List<Completer<void>>> _awaited = {};

  // ...........................................................................
  /// The errors of edits and messages nobody awaited.
  Stream<AudGraphException> get errors => _errors.stream;

  /// Whether the graph was closed or lost its link.
  bool get isClosed => _closed != null;

  /// Closes the graph; the instance plays on. What is still awaited completes.
  Future<void> close() async {
    if (isClosed) return;
    _closed = const AudGraphException(
      AUD_ERROR_STATE,
      'The remote graph is closed.',
    );
    for (final completer in _awaited.values.expand((list) => list)) {
      completer.complete();
    }
    _awaited.clear();
    await _subscription.cancel();
    await _messages.close();
    await _errors.close();
  }

  // ...........................................................................
  // The graph

  @override
  AudNode get io => _io;

  @override
  List<AudNodeDescriptor> get nodeTypes => _nodeTypes;

  @override
  List<AudNode> get nodes =>
      List.unmodifiable([for (final node in _live.nodes.values) node.node]);

  @override
  AudNode? nodeNamed(String name) =>
      name == _io.name ? _io : _live.named(name)?.node;

  @override
  List<AudConnection> get connections => List.unmodifiable(_live.connections);

  @override
  List<AudEventConnection> get eventConnections =>
      List.unmodifiable(_live.eventConnections);

  @override
  Map<String, double> paramsOf(AudNode node) =>
      Map.unmodifiable(_live.nodes[node.handle]?.params ?? const {});

  @override
  Map<String, String> stringsOf(AudNode node) =>
      Map.unmodifiable(_live.nodes[node.handle]?.strings ?? const {});

  // ...........................................................................
  @override
  AudNode createNode(
    String typeId, {
    String? name,
    List<int>? inputChannels,
    List<int>? outputChannels,
    int delayFrames = 0,
    AudNodePreset? preset,
  }) {
    _checkOpen();
    if (name != null && nodeNamed(name) != null) {
      throw ArgumentError.value(name, 'name', 'A node of that name exists');
    }
    if (name != null && !AudGraphDocument.idPattern.hasMatch(name)) {
      throw ArgumentError.value(name, 'name', 'Not a node id');
    }
    final descriptor = _nodeTypes.where((t) => t.typeId == typeId).firstOrNull;
    if (descriptor == null) {
      _fail(AUD_ERROR_UNKNOWN_TYPE, 'create a node of type $typeId');
    }
    final inputs = _channels(inputChannels, descriptor.inputBuses);
    final outputs = _channels(outputChannels, descriptor.outputBuses);
    if (inputs == null || outputs == null) {
      _fail(AUD_ERROR_FORMAT, 'create a node of type $typeId');
    }
    if (preset != null) _checkPreset(preset, descriptor);
    if (name == null) {
      while (nodeNamed('n$_nextHandle') != null) {
        _nextHandle++;
      }
    }
    final handle = _nextHandle++;
    final node = AudNode(
      handle: handle,
      name: name ?? 'n$handle',
      descriptor: descriptor,
      inputChannels: inputs,
      outputChannels: outputs,
    );
    final entry = AudGraphDocumentNode(
      id: node.name,
      typeId: typeId,
      inputChannels: inputs,
      outputChannels: outputs,
      delayFrames: delayFrames,
      preset: preset,
    );
    for (final value in preset?.strings.values ?? const <String>[]) {
      _waiting.addAll(_assetEdits(value));
    }
    _wait((
      json: {'op': 'create', 'node': entry.toJson()},
      apply: (copy) => copy.nodes[handle] = _RemoteNode(
        node,
        delayFrames: delayFrames,
        params: {...?preset?.params},
        strings: {...?preset?.strings},
      ),
    ));
    return node;
  }

  @override
  int transaction(void Function(AudGraphTransaction transaction) edits) {
    _checkOpen();
    if (_open != null) _fail(AUD_ERROR_STATE, 'begin');
    final open = _open = _RemoteEdits(this);
    try {
      edits(AudGraphTransaction(this, open));
    } finally {
      _open = null;
    }
    for (final edit in open.edits) {
      edit.apply(_live);
    }
    final sent = [..._waiting, ...open.edits];
    _waiting.clear();
    return _send(sent, transaction: true);
  }

  @override
  Future<void> adopted(int revision) {
    final refused = _refused[revision];
    if (refused != null) return Future.error(refused);
    if (_isAdopted(revision)) return Future.value();
    if (_closed != null) return Future.error(_closed!);
    final completer = Completer<void>();
    (_awaited[revision] ??= []).add(completer);
    return completer.future;
  }

  @override
  void setParam(
    AudNode node,
    Object param,
    double value, {
    int rampFrames = 0,
    AudTimestamp at = const AudTimestamp.immediate(),
  }) {
    final index = param is int ? param : node.paramIndex(param as String);
    if (index < 0 || index >= node.descriptor.params.length) {
      throw ArgumentError.value(
        param,
        'param',
        'No parameter of ${node.typeId}',
      );
    }
    final position = _position(at);
    final descriptor = node.descriptor.params[index];
    if (!descriptor.contains(value)) {
      _fail(
        AUD_ERROR_INVALID_ARGUMENT,
        'set parameter ${descriptor.id} of ${node.name} to $value',
      );
    }
    _set(node, 'set parameter ${descriptor.id} of ${node.name}', [
      (
        json: {
          'op': 'param',
          'node': node.name,
          'param': descriptor.id,
          'value': value,
          if (rampFrames != 0) 'rampFrames': rampFrames,
          'at': ?position,
        },
        apply: (copy) => copy.nodes[node.handle]?.params[descriptor.id] = value,
      ),
    ]);
  }

  /// Applies the string setting [key] to [node]; see
  /// [AudGraphClient.setString]. Returns 0: a load the node starts belongs to
  /// the process of the instance.
  @override
  int setString(AudNode node, Object key, String value) {
    final id = key is String ? key : _stringId(node, key as int);
    node.stringKey(id);
    _set(node, 'set string $id of ${node.name}', [
      ..._assetEdits(value),
      (
        json: {'op': 'string', 'node': node.name, 'key': id, 'value': value},
        apply: (copy) => copy.nodes[node.handle]?.strings[id] = value,
      ),
    ]);
    return 0;
  }

  @override
  void sendMessage(
    AudNode node,
    AudOscMessage message, {
    AudTimestamp at = const AudTimestamp.immediate(),
    int id = 0,
  }) {
    _checkOpen();
    final what = 'send ${message.address} to ${node.name}';
    if (!_live.nodes.containsKey(node.handle)) _fail(AUD_ERROR_NOT_FOUND, what);
    if (_isWaiting(node)) _fail(AUD_ERROR_STATE, what);
    if (!node.descriptor.capabilities.messages) {
      _fail(AUD_ERROR_UNSUPPORTED, what);
    }
    final position = _position(at);
    _link.send({
      'kind': 'message',
      'id': _nextId++,
      'node': node.name,
      'message': message.toJson(),
      'at': ?position,
      if (id != 0) 'event': id,
    });
  }

  @override
  Stream<AudNodeMessage> get messages => _messages.stream;

  /// Adds the file [asset]. Whether it exists is known to the instance only: a
  /// setting that names a missing file is refused there.
  @override
  void addAsset(AudGraphAsset asset) => _assets[asset.id] = asset;

  /// The copy of the document, without the states of the nodes: the instance
  /// saves those with its own state.
  @override
  AudGraphDocument toDocument({String name = ''}) {
    final names = {
      0: AudGraphDocument.graphId,
      for (final node in _live.nodes.values) node.node.handle: node.node.name,
    };
    return AudGraphDocument(
      name: name,
      inputChannels: _io.outputChannels,
      outputChannels: _io.inputChannels,
      assets: List.unmodifiable(_assets.values),
      nodes: [
        for (final node in _live.nodes.values)
          AudGraphDocumentNode(
            id: node.node.name,
            typeId: node.node.typeId,
            inputChannels: node.node.inputChannels,
            outputChannels: node.node.outputChannels,
            delayFrames: node.delayFrames,
            preset: AudNodePreset(
              typeId: node.node.typeId,
              nodeVersion: node.node.descriptor.version,
              params: Map.unmodifiable(node.params),
              strings: Map.unmodifiable(node.strings),
            ),
          ),
      ],
      connections: [
        for (final c in _live.connections)
          AudGraphConnection(
            from: names[c.from]!,
            fromBus: c.fromBus,
            to: names[c.to]!,
            toBus: c.toBus,
            lowLatency: c.lowLatency,
          ),
      ],
      eventConnections: [
        for (final c in _live.eventConnections)
          AudGraphEventConnection(
            from: names[c.from]!,
            fromPort: c.fromPort,
            to: names[c.to]!,
            toPort: c.toPort,
          ),
      ],
      transport: _confirmed.transport,
    );
  }

  // ...........................................................................
  // Sending

  void _checkOpen() {
    if (_closed != null) throw _closed!;
  }

  Never _fail(int code, String what) {
    AudGraphException.check(code, what);
    throw StateError('$code is no error'); // coverage:ignore-line
  }

  // The channels of each bus, or null when the type cannot have them.
  static List<int>? _channels(List<int>? wanted, List<AudBusDescriptor> buses) {
    if (wanted == null || wanted.isEmpty) {
      return [for (final bus in buses) bus.defaultChannels];
    }
    if (wanted.length != buses.length) return null;
    for (var b = 0; b < buses.length; b++) {
      if (wanted[b] < buses[b].minChannels ||
          wanted[b] > buses[b].maxChannels) {
        return null;
      }
    }
    return List.unmodifiable(wanted);
  }

  void _checkPreset(AudNodePreset preset, AudNodeDescriptor descriptor) {
    final problems = preset.validate(descriptor);
    for (final value in preset.strings.values) {
      final asset = AudGraphAsset.idOf(value);
      if (asset != null && !_assets.containsKey(asset)) {
        problems.add('unknown asset $asset');
      }
    }
    if (problems.isNotEmpty) {
      throw ArgumentError.value(preset, 'preset', problems.join('; '));
    }
  }

  static String _stringId(AudNode node, int key) {
    for (final descriptor in node.descriptor.stringKeys) {
      if (descriptor.key == key) return descriptor.id;
    }
    throw ArgumentError.value(key, 'key', 'No string of ${node.typeId}');
  }

  // The edit that tells the instance of the asset a string names, if it names
  // one. It goes along each time: the instance forgets an asset with its last
  // use.
  List<_Edit> _assetEdits(String value) {
    final id = AudGraphAsset.idOf(value);
    if (id == null) return const [];
    final asset = _assets[id];
    if (asset == null) {
      throw ArgumentError.value(value, 'value', 'Unknown asset');
    }
    return [
      (json: {'op': 'asset', ...asset.toJson()}, apply: (_) {}),
    ];
  }

  static int? _position(AudTimestamp at) => switch (at.domain) {
    AudTimeDomain.immediate => null,
    AudTimeDomain.sample => at.value,
    _ => throw ArgumentError.value(
      at,
      'at',
      'A remote graph takes sample positions of the instance only',
    ),
  };

  bool _isWaiting(AudNode node) =>
      !_confirmed.nodes.containsKey(node.handle) &&
      !_underWay.any((batch) => batch.creates(node.handle));

  // Applies an edit to the copy; it goes out with the next transaction.
  void _wait(_Edit edit) {
    edit.apply(_live);
    _waiting.add(edit);
  }

  // Sets values: on a node the instance has at once, on one that waits for the
  // next transaction with it.
  void _set(AudNode node, String what, List<_Edit> edits) {
    _checkOpen();
    if (!_live.nodes.containsKey(node.handle)) {
      _fail(AUD_ERROR_NOT_FOUND, what);
    }
    if (_isWaiting(node)) {
      edits.forEach(_wait);
      return;
    }
    for (final edit in edits) {
      edit.apply(_live);
    }
    _send(edits, transaction: false);
  }

  int _send(List<_Edit> edits, {required bool transaction}) {
    final batch = _Batch(_nextId++, edits, isTransaction: transaction);
    _underWay.add(batch);
    _link.send({
      'kind': 'edit',
      'id': batch.id,
      'edits': [for (final edit in edits) edit.json],
    });
    return batch.id;
  }

  // ...........................................................................
  // Receiving

  void _receive(Map<String, Object?> json) {
    switch (json['kind']) {
      case 'document':
        _onDocument(json);
      case 'result':
        _onResult(json);
      case 'adopted':
        _onAdopted((json['revision']! as num).toInt());
      case 'message':
        _onMessage(json);
    }
  }

  // The document of the instance: the answer to the opening, and later
  // whenever somebody else changed the graph.
  void _onDocument(Map<String, Object?> json) {
    final types = json['types'];
    if (types != null) {
      _nodeTypes = List.unmodifiable([
        for (final type in types as List)
          AudNodeDescriptor.fromJson(type as Map<String, Object?>),
      ]);
    }
    final document = AudGraphDocument.fromJson(
      json['document']! as Map<String, Object?>,
    );
    if (!_opened.isCompleted) {
      _io = _ioOf(document.inputChannels, document.outputChannels);
    }
    for (final asset in document.assets) {
      _assets[asset.id] = asset;
    }
    _confirmed = _copyOf(document);
    _rebuild();
    _onAdopted((json['revision'] as num?)?.toInt() ?? 0);
    if (!_opened.isCompleted) _opened.complete();
  }

  static AudNode _ioOf(List<int> inputs, List<int> outputs) => AudNode(
    handle: 0,
    name: AudGraphDocument.graphId,
    descriptor: AudNodeDescriptor(
      typeId: 'aud.graph',
      name: 'Graph',
      inputBuses: [
        for (var b = 0; b < outputs.length; b++)
          AudBusDescriptor(id: 'out$b', defaultChannels: outputs[b]),
      ],
      outputBuses: [
        for (var b = 0; b < inputs.length; b++)
          AudBusDescriptor(id: 'in$b', defaultChannels: inputs[b]),
      ],
      eventInputs: const [AudEventPortDescriptor(id: 'events')],
      eventOutputs: const [AudEventPortDescriptor(id: 'events')],
    ),
    inputChannels: outputs,
    outputChannels: inputs,
  );

  // A copy of a document. A node that is there under its id and type keeps its
  // handle, so that the nodes an app holds stay valid.
  _Copy _copyOf(AudGraphDocument document) {
    final copy = _Copy()..transport = document.transport;
    final handles = {AudGraphDocument.graphId: 0};
    for (final entry in document.nodes) {
      final descriptor = _nodeTypes.firstWhere((t) => t.typeId == entry.typeId);
      final known = _live.named(entry.id)?.node;
      final same = known != null && known.typeId == entry.typeId;
      final node = AudNode(
        handle: same ? known.handle : _nextHandle++,
        name: entry.id,
        descriptor: descriptor,
        inputChannels:
            entry.inputChannels ?? _channels(null, descriptor.inputBuses)!,
        outputChannels:
            entry.outputChannels ?? _channels(null, descriptor.outputBuses)!,
      );
      handles[entry.id] = node.handle;
      copy.nodes[node.handle] = _RemoteNode(
        node,
        delayFrames: entry.delayFrames,
        params: {...?entry.preset?.params},
        strings: {...?entry.preset?.strings},
      );
    }
    for (final c in document.connections) {
      copy.connections.add((
        from: handles[c.from]!,
        fromBus: c.fromBus,
        to: handles[c.to]!,
        toBus: c.toBus,
        lowLatency: c.lowLatency,
      ));
    }
    for (final c in document.eventConnections) {
      copy.eventConnections.add((
        from: handles[c.from]!,
        fromPort: c.fromPort,
        to: handles[c.to]!,
        toPort: c.toPort,
      ));
    }
    return copy;
  }

  // The live copy anew: what the instance confirmed, with what is under way
  // and what waits.
  void _rebuild() {
    _live = _confirmed.clone();
    for (final edit in [
      for (final batch in _underWay) ...batch.edits,
      ..._waiting,
    ]) {
      edit.apply(_live);
    }
  }

  // The answer to an edit, or to a message that was refused.
  void _onResult(Map<String, Object?> json) {
    final id = (json['id']! as num).toInt();
    final revision = (json['revision'] as num?)?.toInt() ?? 0;
    final code = (json['code'] as num?)?.toInt() ?? AUD_OK;
    final error = code == AUD_OK
        ? null
        : AudGraphException(code, json['message'] as String? ?? '');
    final place = _underWay.indexWhere((batch) => batch.id == id);
    if (place < 0) {
      if (error != null) _errors.add(error);
      return;
    }
    final batch = _underWay.removeAt(place);
    if (error != null && revision == 0) {
      _rebuild();
      if (batch.isTransaction) _refused[id] = error;
      _report(id, error);
      return;
    }
    // Values a node refused are left out, the rest is in.
    final refused = {
      for (final edit in (json['refused'] as List?) ?? const [])
        (edit as num).toInt(),
    };
    for (var i = 0; i < batch.edits.length; i++) {
      if (!refused.contains(i)) batch.edits[i].apply(_confirmed);
    }
    if (error != null) {
      _rebuild();
      _errors.add(error);
    }
    if (batch.isTransaction) _revisions[id] = revision;
    _completeAdopted();
  }

  // Fails who awaits the transaction, or tells the stream of errors.
  void _report(int id, AudGraphException error) {
    final waiting = _awaited.remove(id);
    if (waiting == null) {
      _errors.add(error);
      return;
    }
    for (final completer in waiting) {
      completer.completeError(error);
    }
  }

  void _onAdopted(int revision) {
    if (revision > _adoptedRevision) _adoptedRevision = revision;
    _completeAdopted();
  }

  // Whether the audio thread has the transaction, or one after it.
  bool _isAdopted(int id) => _revisions.entries.any(
    (entry) => entry.key >= id && entry.value <= _adoptedRevision,
  );

  void _completeAdopted() {
    for (final id in _awaited.keys.toList()) {
      if (!_isAdopted(id)) continue;
      for (final completer in _awaited.remove(id)!) {
        completer.complete();
      }
    }
    // Of the adopted transactions the last one answers for all before it.
    final adopted = [
      for (final entry in _revisions.entries)
        if (entry.value <= _adoptedRevision) entry.key,
    ]..sort();
    if (adopted.isNotEmpty) adopted.removeLast();
    adopted.forEach(_revisions.remove);
  }

  void _onMessage(Map<String, Object?> json) {
    final node = _live.named(json['node']! as String);
    if (node == null) return;
    _messages.add(
      AudNodeMessage(
        node: node.node.handle,
        message: AudOscMessage.fromJson(
          json['message']! as Map<String, Object?>,
        ),
        samplePosition: (json['samplePosition'] as num?)?.toInt() ?? 0,
      ),
    );
  }

  // The link closed: nothing that is under way will be answered.
  void _lost([Object? error, StackTrace? stackTrace]) {
    if (isClosed) return;
    final lost = _closed = const AudGraphException(
      AUD_ERROR_STATE,
      'The link to the remote graph is closed.',
    );
    if (!_opened.isCompleted) _opened.completeError(lost);
    for (final completer in _awaited.values.expand((list) => list)) {
      completer.completeError(lost);
    }
    _awaited.clear();
    unawaited(_messages.close());
    unawaited(_errors.close());
  }
}

// #############################################################################
/// An edit in the form the instance reads, and what it does to a copy.
typedef _Edit = ({Map<String, Object?> json, void Function(_Copy copy) apply});

/// Edits that were sent together.
class _Batch {
  _Batch(this.id, this.edits, {required this.isTransaction});

  final int id;
  final List<_Edit> edits;
  final bool isTransaction;

  /// Whether the edits create the node [handle].
  bool creates(int handle) {
    final copy = _Copy();
    for (final edit in edits) {
      if (edit.json['op'] == 'create') edit.apply(copy);
    }
    return copy.nodes.containsKey(handle);
  }
}

/// A node of a copy with the settings that are known.
class _RemoteNode {
  _RemoteNode(
    this.node, {
    required this.delayFrames,
    required this.params,
    required this.strings,
  });

  final AudNode node;
  final int delayFrames;
  final Map<String, double> params;
  final Map<String, String> strings;
}

/// A copy of the document of the instance, by handles.
class _Copy {
  final Map<int, _RemoteNode> nodes = {};
  final List<AudConnection> connections = [];
  final List<AudEventConnection> eventConnections = [];
  AudGraphTransportSettings transport = const AudGraphTransportSettings();

  _RemoteNode? named(String name) {
    for (final node in nodes.values) {
      if (node.node.name == name) return node;
    }
    return null;
  }

  bool has(int handle) => handle == 0 || nodes.containsKey(handle);

  void connect(AudConnection c) {
    if (!has(c.from) || !has(c.to)) return;
    final known = connections.indexWhere((other) => _sameEnds(other, c));
    if (known < 0) {
      connections.add(c);
    } else {
      connections[known] = c;
    }
  }

  bool disconnect(AudConnection c) {
    final before = connections.length;
    connections.removeWhere((other) => _sameEnds(other, c));
    return connections.length < before;
  }

  void connectEvents(AudEventConnection c) {
    if (!has(c.from) || !has(c.to) || eventConnections.contains(c)) return;
    eventConnections.add(c);
  }

  void remove(int handle) {
    nodes.remove(handle);
    connections.removeWhere((c) => c.from == handle || c.to == handle);
    eventConnections.removeWhere((c) => c.from == handle || c.to == handle);
  }

  _Copy clone() {
    final copy = _Copy()..transport = transport;
    for (final MapEntry(key: handle, value: node) in nodes.entries) {
      copy.nodes[handle] = _RemoteNode(
        node.node,
        delayFrames: node.delayFrames,
        params: {...node.params},
        strings: {...node.strings},
      );
    }
    copy.connections.addAll(connections);
    copy.eventConnections.addAll(eventConnections);
    return copy;
  }

  static bool _sameEnds(AudConnection a, AudConnection b) =>
      a.from == b.from &&
      a.fromBus == b.fromBus &&
      a.to == b.to &&
      a.toBus == b.toBus;
}

// #############################################################################
/// The edits of an open transaction, checked against a copy as the engine
/// checks them.
class _RemoteEdits implements AudGraphEdits {
  _RemoteEdits(this._graph) : _copy = _graph._live.clone();

  final AudRemoteGraph _graph;
  final _Copy _copy;
  final List<_Edit> edits = [];

  // A node by its handle: of the copy, or created since the transaction was
  // opened.
  AudNode? _node(int handle) {
    if (handle == 0) return _graph.io;
    if (_removed.contains(handle)) return null;
    return (_copy.nodes[handle] ?? _graph._live.nodes[handle])?.node;
  }

  final Set<int> _removed = {};

  int _add(Map<String, Object?> json, void Function(_Copy copy) apply) {
    // Nodes that were created meanwhile.
    for (final MapEntry(key: handle, value: node)
        in _graph._live.nodes.entries) {
      if (!_removed.contains(handle)) _copy.nodes[handle] ??= node;
    }
    apply(_copy);
    edits.add((json: json, apply: apply));
    return AUD_OK;
  }

  // The names of both ends, or the error of the engine for them.
  (String, String, int) _ends(
    int from,
    int fromPlace,
    int to,
    int toPlace, {
    required bool events,
  }) {
    final source = _node(from);
    final target = _node(to);
    if (source == null || target == null) {
      return ('', '', AUD_ERROR_NOT_FOUND);
    }
    final places = events
        ? (
            source.descriptor.eventOutputs.length,
            target.descriptor.eventInputs.length,
          )
        : (source.outputChannels.length, target.inputChannels.length);
    final fits =
        fromPlace >= 0 &&
        fromPlace < places.$1 &&
        toPlace >= 0 &&
        toPlace < places.$2;
    return (
      source.name,
      target.name,
      fits ? AUD_OK : AUD_ERROR_INVALID_ARGUMENT,
    );
  }

  @override
  int connect(
    int from,
    int fromBus,
    int to,
    int toBus, {
    required bool lowLatency,
  }) {
    final (source, target, code) = _ends(
      from,
      fromBus,
      to,
      toBus,
      events: false,
    );
    if (code != AUD_OK) return code;
    final connection = (
      from: from,
      fromBus: fromBus,
      to: to,
      toBus: toBus,
      lowLatency: lowLatency,
    );
    return _add({
      'op': 'connect',
      'from': source,
      'fromBus': fromBus,
      'to': target,
      'toBus': toBus,
      'lowLatency': lowLatency,
    }, (copy) => copy.connect(connection));
  }

  @override
  int disconnect(int from, int fromBus, int to, int toBus) {
    final connection = (
      from: from,
      fromBus: fromBus,
      to: to,
      toBus: toBus,
      lowLatency: false,
    );
    final known = _copy.connections.any((c) => _Copy._sameEnds(c, connection));
    if (!known) return AUD_ERROR_NOT_FOUND;
    return _add({
      'op': 'disconnect',
      'from': _node(from)!.name,
      'fromBus': fromBus,
      'to': _node(to)!.name,
      'toBus': toBus,
    }, (copy) => copy.disconnect(connection));
  }

  @override
  int connectEvents(int from, int fromPort, int to, int toPort) {
    final (source, target, code) = _ends(
      from,
      fromPort,
      to,
      toPort,
      events: true,
    );
    if (code != AUD_OK) return code;
    final connection = (from: from, fromPort: fromPort, to: to, toPort: toPort);
    return _add({
      'op': 'connectEvents',
      'from': source,
      'fromPort': fromPort,
      'to': target,
      'toPort': toPort,
    }, (copy) => copy.connectEvents(connection));
  }

  @override
  int disconnectEvents(int from, int fromPort, int to, int toPort) {
    final connection = (from: from, fromPort: fromPort, to: to, toPort: toPort);
    if (!_copy.eventConnections.contains(connection)) {
      return AUD_ERROR_NOT_FOUND;
    }
    return _add({
      'op': 'disconnectEvents',
      'from': _node(from)!.name,
      'fromPort': fromPort,
      'to': _node(to)!.name,
      'toPort': toPort,
    }, (copy) => copy.eventConnections.remove(connection));
  }

  @override
  int remove(int handle) {
    if (handle == 0) return AUD_ERROR_INVALID_ARGUMENT;
    final node = _node(handle);
    if (node == null) return AUD_ERROR_NOT_FOUND;
    _removed.add(handle);
    return _add({
      'op': 'remove',
      'node': node.name,
    }, (copy) => copy.remove(handle));
  }
}
