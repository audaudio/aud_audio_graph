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
  /// link closes before they arrive, or when the instance refuses or sends
  /// what this version does not understand.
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

  // Whether the instance knows temporary nodes; one of an older version does
  // not name them with its document.
  bool _hasTemporary = false;

  // Whether the instance plays every event input of a node, at a time, and
  // takes events back; one of an older version does not say so.
  bool _playsInputs = false;

  // What the instance confirmed last, and what it will be with the edits that
  // are under way and those that wait for the next transaction.
  _Copy _confirmed = _Copy();
  _Copy _live = _Copy();
  final List<_Batch> _underWay = [];
  final List<_Edit> _waiting = [];

  // The files string settings can name: those of the document the instance
  // sent last, and before them those of [addAsset]. The instance hears of one
  // with the first setting that uses it.
  Map<String, AudGraphAsset> _documentAssets = const {};
  final Map<String, AudGraphAsset> _addedAssets = {};
  AudGraphAsset? _asset(String id) => _addedAssets[id] ?? _documentAssets[id];

  // Those that came with a temporary node. They are in no document, unless a
  // node that is saved names them, too.
  final Set<String> _temporaryAssets = {};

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

  /// Whether [node] is temporary: its editor created it as such, see
  /// [createNode].
  bool isTemporary(AudNode node) =>
      _live.nodes[node.handle]?.isTemporary ?? false;

  // ...........................................................................
  /// Creates an instance of [typeId]; see [AudGraphClient.createNode].
  ///
  /// With [isTemporary] the node is there for this editor only, e.g. a recorder
  /// or a preview. The instance never saves it, nor its connections and its
  /// files, does not count it as a change of its document and removes it when
  /// the link closes. It also goes when the instance loads another document. An
  /// instance of an older version creates a node like any other.
  @override
  AudNode createNode(
    String typeId, {
    String? name,
    List<int>? inputChannels,
    List<int>? outputChannels,
    int delayFrames = 0,
    AudNodePreset? preset,
    bool isTemporary = false,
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
    final temporary = isTemporary && _hasTemporary;
    if (temporary) _markAssets(_assetsOf([?preset?.strings]));
    _wait((
      json: {
        'op': 'create',
        'node': entry.toJson(),
        if (temporary) 'temporary': true,
      },
      apply: (copy) => copy.nodes[handle] = _RemoteNode(
        node,
        isTemporary: temporary,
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
        apply: (copy) => copy.of(node)?.params[descriptor.id] = value,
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
    if (isTemporary(node)) {
      _markAssets(
        _assetsOf([
          {id: value},
        ]),
      );
    }
    _set(node, 'set string $id of ${node.name}', [
      ..._assetEdits(value),
      (
        json: {'op': 'string', 'node': node.name, 'key': id, 'value': value},
        apply: (copy) => copy.of(node)?.strings[id] = value,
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
    _checkThere(node, what);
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

  // ...........................................................................
  /// Whether the instance plays each event input of a node ([sendMidi] with a
  /// port, a time or an id) and knows [cancel] and [closeNotes]. One of an
  /// older version plays the first input in the next block only.
  bool get playsInputs => _playsInputs;

  /// Plays the MIDI 1.0 channel voice message [bytes] on the event input [port]
  /// of [node] alone, at [at], in the next block by default. An [id], from 1 to
  /// 16777215, lets [cancel] take it back while it waits.
  ///
  /// When the link closes, the instance ends the notes that are held, each at
  /// its input, and what was sent ahead does not sound. Throws an
  /// [AudGraphException] with `AUD_ERROR_UNSUPPORTED` for a port above the
  /// first, a time or an id when the instance does not know them, see
  /// [playsInputs].
  void sendMidi(
    AudNode node,
    List<int> bytes, {
    int port = 0,
    AudTimestamp at = const AudTimestamp.immediate(),
    int id = 0,
  }) {
    final what = 'play ${node.name}';
    _checkInput(node, port, what);
    if (!isChannelVoice(bytes)) _fail(AUD_ERROR_INVALID_ARGUMENT, what);
    final position = _position(at);
    _checkId(id);
    if (port != 0 || position != null || id != 0) _checkPlaysInputs(what);
    _link.send({
      'kind': 'midi',
      'id': _nextId++,
      'node': node.name,
      'bytes': bytes,
      if (port != 0) 'port': port,
      'at': ?position,
      if (id != 0) 'event': id,
    });
  }

  /// Takes back the MIDI this graph sent ahead and that still waits: what has
  /// [id], on [node] or on every node, or without an id all of it on [node].
  /// With an [id] the messages of [sendMessage] under it go too. What others
  /// sent ahead stays. Throws an [ArgumentError] without a node and an id.
  void cancel({AudNode? node, int id = 0}) {
    if (node == null && id == 0) {
      throw ArgumentError('A cancellation needs a node or an id');
    }
    const what = 'cancel events';
    _checkOpen();
    _checkId(id);
    if (node != null) _checkThere(node, what);
    _checkPlaysInputs(what);
    _link.send({
      'kind': 'cancel',
      'id': _nextId++,
      'node': ?node?.name,
      if (id != 0) 'event': id,
    });
  }

  /// Ends what sounds at the event input [port] of [node], whoever plays it. An
  /// event that waits for its time stays, [cancel] takes it back.
  void closeNotes(AudNode node, {int port = 0}) {
    final what = 'close the notes of ${node.name}';
    _checkInput(node, port, what);
    _checkPlaysInputs(what);
    _link.send({
      'kind': 'closeNotes',
      'id': _nextId++,
      'node': node.name,
      if (port != 0) 'port': port,
    });
  }

  /// Whether [bytes] are one complete MIDI 1.0 channel voice message
  static bool isChannelVoice(List<int> bytes) =>
      bytes.isNotEmpty &&
      bytes.first >= 0x80 &&
      bytes.first < 0xF0 &&
      // Program change and channel pressure have one data byte
      bytes.length ==
          (const {0xC0, 0xD0}.contains(bytes.first & 0xF0) ? 2 : 3) &&
      bytes.skip(1).every((byte) => byte >= 0 && byte < 0x80);

  // ...........................................................................
  @override
  Stream<AudNodeMessage> get messages => _messages.stream;

  /// Adds the file [asset]. Whether it exists is known to the instance only: a
  /// setting that names a missing file is refused there.
  @override
  void addAsset(AudGraphAsset asset) => _addedAssets[asset.id] = asset;

  /// The copy of the document, without the states of the nodes: the instance
  /// saves those with its own state. Temporary nodes are not part of it.
  @override
  AudGraphDocument toDocument({String name = ''}) {
    final saved = _live.nodes.values.where((node) => !node.isTemporary);
    final names = {
      0: AudGraphDocument.graphId,
      for (final node in saved) node.node.handle: node.node.name,
    };
    final files = _temporaryAssets.difference(
      _assetsOf(saved.map((node) => node.strings)),
    );
    return AudGraphDocument(
      name: name,
      inputChannels: _io.outputChannels,
      outputChannels: _io.inputChannels,
      assets: List.unmodifiable([
        for (final asset in {..._documentAssets, ..._addedAssets}.values)
          if (!files.contains(asset.id)) asset,
      ]),
      nodes: [
        for (final node in saved)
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
          if ((names[c.from], names[c.to]) case (final from?, final to?))
            AudGraphConnection(
              from: from,
              fromBus: c.fromBus,
              to: to,
              toBus: c.toBus,
              lowLatency: c.lowLatency,
            ),
      ],
      eventConnections: [
        for (final c in _live.eventConnections)
          if ((names[c.from], names[c.to]) case (final from?, final to?))
            AudGraphEventConnection(
              from: from,
              fromPort: c.fromPort,
              to: to,
              toPort: c.toPort,
            ),
      ],
      transport: _confirmed.transport,
    );
  }

  // The ids of the assets the string settings of some nodes name.
  static Set<String> _assetsOf(Iterable<Map<String, String>> settings) => {
    for (final strings in settings)
      for (final value in strings.values) ?AudGraphAsset.idOf(value),
  };

  // Remembers the assets a temporary node names. One the document had before
  // stays an asset of the document.
  void _markAssets(Set<String> ids) =>
      _temporaryAssets.addAll(ids.difference(_documentAssets.keys.toSet()));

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
      if (asset != null && _asset(asset) == null) {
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
    final asset = _asset(id);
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

  // Fails for a node the instance does not have, or not yet.
  void _checkThere(AudNode node, String what) {
    if (!_live.nodes.containsKey(node.handle)) _fail(AUD_ERROR_NOT_FOUND, what);
    if (_isWaiting(node)) _fail(AUD_ERROR_STATE, what);
  }

  void _checkInput(AudNode node, int port, String what) {
    _checkOpen();
    _checkThere(node, what);
    final inputs = node.descriptor.eventInputs.length;
    if (inputs == 0) _fail(AUD_ERROR_UNSUPPORTED, what);
    if (port < 0 || port >= inputs) {
      _fail(AUD_ERROR_INVALID_ARGUMENT, '$what at input $port');
    }
  }

  // The instance keeps the ids of its editors apart in what is left of them.
  static void _checkId(int id) =>
      RangeError.checkValueInInterval(id, 0, 0xFFFFFF, 'id');

  void _checkPlaysInputs(String what) {
    if (!_playsInputs) _fail(AUD_ERROR_UNSUPPORTED, what);
  }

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
    if (isClosed) return;
    try {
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
    } catch (error) {
      // A message this version does not understand. Without the first document
      // there is no graph; later the others still count.
      final problem = AudGraphException(
        AUD_ERROR_INVALID_ARGUMENT,
        'The instance sent a ${json['kind']} that cannot be read: $error',
      );
      _opened.isCompleted ? _errors.add(problem) : _end(problem);
    }
  }

  // The document of the instance: the answer to the opening, and later
  // whenever somebody else changed the graph.
  void _onDocument(Map<String, Object?> json) {
    final types = json['types'];
    // Before the answer to the opening, one that was meant for somebody else.
    if (types == null && !_opened.isCompleted) return;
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
      _io = AudNode.graph(
        inputChannels: document.inputChannels,
        outputChannels: document.outputChannels,
      );
    }
    final temporary = json['temporary'] as List?;
    _hasTemporary = temporary != null;
    _playsInputs = json['playsInputs'] == true;
    _confirmed = _copyOf(document, {...?temporary});
    final tried = _assetsOf([
      for (final node in _confirmed.nodes.values)
        if (node.isTemporary) node.strings,
    ]);
    _markAssets(tried);
    _documentAssets = {for (final asset in document.assets) asset.id: asset};
    // What is left without a temporary node belongs to the document.
    _temporaryAssets.removeWhere(
      (id) => _documentAssets.containsKey(id) && !tried.contains(id),
    );
    _rebuild();
    _onAdopted((json['revision'] as num?)?.toInt() ?? 0);
    if (!_opened.isCompleted) _opened.complete();
  }

  // A copy of a document. A node the instance had under its id and type keeps
  // its handle, so that the nodes an app holds stay valid. The live copy does
  // not count: there a node whose removal is under way is gone already, and
  // one that waits may have the name of a node of somebody else.
  _Copy _copyOf(AudGraphDocument document, Set<Object?> temporary) {
    final copy = _Copy()..transport = document.transport;
    final handles = {AudGraphDocument.graphId: 0};
    for (final entry in document.nodes) {
      final descriptor = _nodeTypes.firstWhere((t) => t.typeId == entry.typeId);
      final known = _confirmed.named(entry.id)?.node;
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
        isTemporary: temporary.contains(entry.id),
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
    final revision = (json['revision'] as num?)?.toInt() ?? 0;
    final code = (json['code'] as num?)?.toInt() ?? AUD_OK;
    final error = code == AUD_OK
        ? null
        : AudGraphException(code, json['message'] as String? ?? '');
    if (!_opened.isCompleted) {
      if (error != null) _end(error);
      return;
    }
    final id = (json['id']! as num).toInt();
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
  bool _isAdopted(int id) =>
      id <= 0 ||
      _revisions.entries.any(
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
  void _lost([Object? error, StackTrace? stackTrace]) => _end(
    const AudGraphException(
      AUD_ERROR_STATE,
      'The link to the remote graph is closed.',
    ),
  );

  void _end(AudGraphException lost) {
    if (isClosed) return;
    _closed = lost;
    if (!_opened.isCompleted) _opened.completeError(lost);
    for (final completer in _awaited.values.expand((list) => list)) {
      completer.completeError(lost);
    }
    _awaited.clear();
    unawaited(_subscription.cancel());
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
    required this.isTemporary,
    required this.delayFrames,
    required this.params,
    required this.strings,
  });

  final AudNode node;
  final bool isTemporary;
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

  /// The node an edit of [node] reaches. The instance knows nodes by their
  /// names only: when it refused to create [node], because somebody else had
  /// taken the name, the edits behind it went to the node of that name.
  _RemoteNode? of(AudNode node) => nodes[node.handle] ?? named(node.name);

  int? _handle(AudNode node) => node.isGraph ? 0 : of(node)?.node.handle;

  // Calls [edit] with the handles of both ends, if they are there.
  void _between(
    AudNode from,
    AudNode to,
    void Function(int from, int to) edit,
  ) {
    final (source, target) = (_handle(from), _handle(to));
    if (source != null && target != null) edit(source, target);
  }

  void connect(
    AudNode from,
    int fromBus,
    AudNode to,
    int toBus, {
    required bool lowLatency,
  }) => _between(
    from,
    to,
    (from, to) => _connect((
      from: from,
      fromBus: fromBus,
      to: to,
      toBus: toBus,
      lowLatency: lowLatency,
    )),
  );

  void _connect(AudConnection c) {
    final known = connections.indexWhere((other) => _sameEnds(other, c));
    if (known < 0) {
      connections.add(c);
    } else {
      connections[known] = c;
    }
  }

  void disconnect(AudNode from, int fromBus, AudNode to, int toBus) => _between(
    from,
    to,
    (from, to) => connections.removeWhere(
      (c) =>
          c.from == from &&
          c.fromBus == fromBus &&
          c.to == to &&
          c.toBus == toBus,
    ),
  );

  void connectEvents(AudNode from, int fromPort, AudNode to, int toPort) =>
      _between(from, to, (from, to) {
        final c = (from: from, fromPort: fromPort, to: to, toPort: toPort);
        if (!eventConnections.contains(c)) eventConnections.add(c);
      });

  void disconnectEvents(AudNode from, int fromPort, AudNode to, int toPort) =>
      _between(
        from,
        to,
        (from, to) => eventConnections.remove((
          from: from,
          fromPort: fromPort,
          to: to,
          toPort: toPort,
        )),
      );

  void remove(AudNode node) {
    final handle = _handle(node);
    nodes.remove(handle);
    connections.removeWhere((c) => c.from == handle || c.to == handle);
    eventConnections.removeWhere((c) => c.from == handle || c.to == handle);
  }

  _Copy clone() {
    final copy = _Copy()..transport = transport;
    for (final MapEntry(key: handle, value: node) in nodes.entries) {
      copy.nodes[handle] = _RemoteNode(
        node.node,
        isTemporary: node.isTemporary,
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

  // Both ends, or the error of the engine for them.
  (AudNode, AudNode, int) _ends(
    int from,
    int fromPlace,
    int to,
    int toPlace, {
    required bool events,
  }) {
    final source = _node(from);
    final target = _node(to);
    if (source == null || target == null) {
      return (_graph.io, _graph.io, AUD_ERROR_NOT_FOUND);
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
    return (source, target, fits ? AUD_OK : AUD_ERROR_INVALID_ARGUMENT);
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
    return _add(
      {
        'op': 'connect',
        'from': source.name,
        'fromBus': fromBus,
        'to': target.name,
        'toBus': toBus,
        'lowLatency': lowLatency,
      },
      (copy) =>
          copy.connect(source, fromBus, target, toBus, lowLatency: lowLatency),
    );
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
    final (source, target) = (_node(from)!, _node(to)!);
    return _add({
      'op': 'disconnect',
      'from': source.name,
      'fromBus': fromBus,
      'to': target.name,
      'toBus': toBus,
    }, (copy) => copy.disconnect(source, fromBus, target, toBus));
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
    return _add({
      'op': 'connectEvents',
      'from': source.name,
      'fromPort': fromPort,
      'to': target.name,
      'toPort': toPort,
    }, (copy) => copy.connectEvents(source, fromPort, target, toPort));
  }

  @override
  int disconnectEvents(int from, int fromPort, int to, int toPort) {
    final connection = (from: from, fromPort: fromPort, to: to, toPort: toPort);
    if (!_copy.eventConnections.contains(connection)) {
      return AUD_ERROR_NOT_FOUND;
    }
    final (source, target) = (_node(from)!, _node(to)!);
    return _add({
      'op': 'disconnectEvents',
      'from': source.name,
      'fromPort': fromPort,
      'to': target.name,
      'toPort': toPort,
    }, (copy) => copy.disconnectEvents(source, fromPort, target, toPort));
  }

  @override
  int remove(int handle) {
    if (handle == 0) return AUD_ERROR_INVALID_ARGUMENT;
    final node = _node(handle);
    if (node == null) return AUD_ERROR_NOT_FOUND;
    _removed.add(handle);
    return _add({'op': 'remove', 'node': node.name}, (copy) {
      copy.remove(node);
    });
  }
}
