// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:async';
import 'dart:convert';

import 'package:aud_audio_core/aud_audio_core.dart';
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';

// #############################################################################
/// The far end of an `AudGraphLink` over a headless host in this process:
/// what a plugin instance does with the messages of its editor. Nothing
/// happens before [step], and everything goes through JSON text, as between
/// two processes.
class AudHostPeer {
  /// Creates the peer over a graph of its own that takes [params] parameters
  /// per block. One that is [isOld] does not know temporary nodes.
  AudHostPeer({int params = 0, int outputs = 1, this.isOld = false})
    : graph = AudGraphFfi(
        listen: false,
        maxFrames: 256,
        outputChannels: [outputs],
        options: AudGraphOptions(paramQueueCapacity: params),
      ) {
    host = AudHost(graph);
    graph.messages.listen(
      (message) => _answer({
        'kind': 'message',
        'node': host.nodeIdOf(message.node),
        'message': message.message.toJson(),
        'samplePosition': message.samplePosition,
      }),
    );
    graph.start();
  }

  /// Whether this is an instance from before there were temporary nodes.
  final bool isOld;

  /// The graph of the instance.
  final AudGraphFfi graph;

  /// The host over [graph].
  late final AudHost host;

  /// The messages that arrived, oldest first.
  final List<Map<String, Object?>> heard = [];

  final List<Map<String, Object?>> _inbox = [];
  final StreamController<Map<String, Object?>> _out = StreamController();
  int _adopted = 0;
  int _revision = 0;

  /// The link to the peer.
  late final AudGraphLink link = AudGraphLink(
    send: (json) => _inbox.add(_overTheWire(json)),
    received: _out.stream,
  );

  /// Answers what arrived, renders a block and reports what it adopted.
  void step() {
    for (final json in _inbox.toList()) {
      _inbox.remove(json);
      heard.add(json);
      switch (json['kind']) {
        case 'open':
          sendDocument(withTypes: true);
        case 'edit':
          _edit(json);
        case 'message':
          _message(json);
      }
    }
    AudOfflineRenderer(graph).render(frames: 256);
    graph.pump();
    if (graph.revision > _adopted) {
      _adopted = graph.revision;
      _answer({'kind': 'adopted', 'revision': _adopted});
    }
  }

  /// Sends the document as it is.
  void sendDocument({bool withTypes = false}) => _answer({
    'kind': 'document',
    'revision': _adopted,
    'document': host.describe().toJson(),
    if (!isOld)
      'temporary': [
        for (final id in host.nodeIds)
          if (host.isTemporary(id)) id,
      ],
    if (withTypes) 'types': [for (final type in host.nodeTypes) type.toJson()],
  });

  /// Closes the link.
  Future<void> hangUp() => _out.close();

  /// Frees the graph.
  void dispose() {
    host.dispose();
    graph.dispose();
  }

  // ...........................................................................
  void _edit(Map<String, Object?> json) {
    final id = json['id'];
    try {
      final result = host.edit((json['edits']! as List).cast());
      _revision = result.revision;
      _answer({
        'kind': 'result',
        'id': id,
        'revision': _revision,
        'code': ?result.refused?.code,
        'message': ?result.refused?.message,
        if (result.refused != null) 'refused': result.refusedEdits,
      });
    } on AudGraphException catch (error) {
      _refuse(id, error);
    }
  }

  void _message(Map<String, Object?> json) {
    final handle = host.nodeHandle(json['node']! as String)!;
    final at = json['at'] as int?;
    try {
      graph.sendMessage(
        AudNode(
          handle: handle,
          name: json['node']! as String,
          descriptor: graph.nodeType(AudTap.typeId)!,
          inputChannels: const [1],
          outputChannels: const [1],
        ),
        AudOscMessage.fromJson(json['message']! as Map<String, Object?>),
        at: at == null
            ? const AudTimestamp.immediate()
            : AudTimestamp.sample(at),
        id: json['event'] as int? ?? 0,
      );
    } on AudGraphException catch (error) {
      _refuse(json['id'], error);
    }
  }

  void _refuse(Object? id, AudGraphException error) => _answer({
    'kind': 'result',
    'id': id,
    'code': error.code,
    'message': error.message,
  });

  void _answer(Map<String, Object?> json) {
    if (!_out.isClosed) _out.add(_overTheWire(json));
  }

  static Map<String, Object?> _overTheWire(Map<String, Object?> json) =>
      jsonDecode(jsonEncode(json)) as Map<String, Object?>;
}
