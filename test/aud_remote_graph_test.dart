// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:async';

import 'package:aud_audio_core/aud_audio_core.dart';
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:test/test.dart';

import 'helpers/aud_graph_client_suite.dart';
import 'helpers/aud_host_peer.dart';

void main() {
  Matcher isError(String name, [String message = '']) =>
      isA<AudGraphException>()
          .having((error) => error.name, 'name', name)
          .having((error) => error.message, 'message', contains(message));

  Matcher throwsCode(String name, [String message = '']) =>
      throwsA(isError(name, message));

  Future<void> turn() => Future<void>.delayed(Duration.zero);

  Future<GraphSubject> remote() async {
    final peer = AudHostPeer();
    addTearDown(peer.dispose);
    final opening = AudRemoteGraph.open(peer.link);
    peer.step();
    final graph = await opening;
    addTearDown(graph.close);
    return (
      graph: graph,
      engine: peer.graph,
      settle: () async {
        for (var i = 0; i < 4; i++) {
          peer.step();
          await Future<void>.delayed(Duration.zero);
        }
      },
    );
  }

  // What both graphs do alike.
  testAudGraphClient('AudRemoteGraph', remote);

  // What only a remote one does.
  group('AudRemoteGraph over a headless host', () {
    late AudHostPeer peer;
    late AudRemoteGraph graph;
    late List<AudGraphException> errors;

    Future<void> settle() async {
      for (var i = 0; i < 4; i++) {
        peer.step();
        await turn();
      }
    }

    Future<void> openWith({int params = 0}) async {
      peer = AudHostPeer(params: params);
      addTearDown(peer.dispose);
      final opening = AudRemoteGraph.open(peer.link);
      peer.step();
      graph = await opening;
      errors = [];
      graph.errors.listen(errors.add);
    }

    AudNode osc(String name) => graph.createNode(
      'aud.graph.oscillator',
      name: name,
      outputChannels: const [1],
    );

    AudNode filter(String name) => graph.createNode(
      'aud.graph.filter',
      name: name,
      inputChannels: const [1],
      outputChannels: const [1],
    );

    setUp(openWith);

    test('takes back what the instance refuses', () async {
      final a = filter('a');
      final b = filter('b');
      final good = graph.transaction((tx) => tx.connect(a, b));
      await settle();
      await graph.adopted(good);
      // A cycle shows only when the instance compiles the graph.
      final bad = graph.transaction((tx) => tx.connect(b, a));
      expect(graph.connections, hasLength(2));
      final awaited = expectLater(
        graph.adopted(bad),
        throwsCode('AUD_ERROR_CYCLE'),
      );
      await settle();
      await awaited;
      expect(graph.connections, hasLength(1));
      // Also for who asks later; nobody else hears of it.
      await expectLater(graph.adopted(bad), throwsCode('AUD_ERROR_CYCLE'));
      expect(errors, isEmpty);
    });

    test('keeps the edits behind a refused one', () async {
      final a = filter('a');
      final b = filter('b');
      graph.transaction((tx) => tx.connect(a, b));
      final bad = graph.transaction((tx) => tx.connect(b, a));
      final later = graph.transaction((tx) => tx.connect(b, graph.io));
      graph.setParam(a, 'cutoff', 500);
      final waiting = osc('waiting');
      await settle();
      expect(errors, [isError('AUD_ERROR_CYCLE')]);
      await expectLater(graph.adopted(bad), throwsCode('AUD_ERROR_CYCLE'));
      await graph.adopted(later);
      expect(graph.connections.map((c) => (c.from, c.to)), [
        (a.handle, b.handle),
        (b.handle, 0),
      ]);
      expect(graph.paramsOf(a)['cutoff'], 500);
      expect(graph.nodes, [a, b, waiting]);
      // Both sides have the same graph.
      final here = graph.toDocument();
      final there = peer.host.describe();
      expect(here.connections, there.connections);
      expect(there.nodes.map((node) => node.id), ['a', 'b']);
      graph.transaction((tx) => tx.connect(waiting, a));
      await settle();
      expect(peer.host.nodeIds, ['a', 'b', 'waiting']);
      expect(errors, hasLength(1));
    });

    test('drops a node the instance could not create', () async {
      final a = filter('a');
      graph.transaction((tx) => tx.connect(a, graph.io));
      await settle();
      final b = filter('b');
      graph.transaction((tx) {
        tx
          ..connect(a, b)
          ..connect(b, a);
      });
      await settle();
      expect(errors, [isError('AUD_ERROR_CYCLE')]);
      expect(graph.nodes, [a]);
      expect(
        () => graph.setParam(b, 'cutoff', 100),
        throwsCode('AUD_ERROR_NOT_FOUND'),
      );
      expect(
        () => graph.sendMessage(b, AudTap.clear),
        throwsCode('AUD_ERROR_NOT_FOUND'),
      );
    });

    test('takes back only the values a full queue refuses', () async {
      await openWith(params: 4);
      final a = filter('a');
      graph.transaction((tx) => tx.connect(a, graph.io));
      await settle();
      for (var i = 0; i < 4; i++) {
        graph.setParam(a, 'cutoff', 1000.0 + i);
      }
      graph.setParam(a, 'resonance', 0.75);
      expect(graph.paramsOf(a)['resonance'], 0.75);
      final revision = graph.transaction((tx) {});
      await settle();
      await graph.adopted(revision);
      expect(errors, [isError('AUD_ERROR_QUEUE_FULL', 'resonance')]);
      expect(graph.paramsOf(a)['cutoff'], 1003);
      expect(graph.paramsOf(a)['resonance'], isNot(0.75));
    });

    test('checks ranges and times before anything is sent', () async {
      final a = filter('a');
      graph.transaction((tx) => tx.connect(a, graph.io));
      await settle();
      final heard = peer.heard.length;
      expect(
        () => graph.setParam(a, 'resonance', 7),
        throwsCode('AUD_ERROR_INVALID_ARGUMENT', 'resonance of a to 7'),
      );
      expect(
        () => graph.setParam(a, 'resonance', 0, at: AudTimestamp.beat(1)),
        throwsArgumentError,
      );
      expect(
        () => graph.setParam(a, 'resonance', 0, at: const AudTimestamp.host(1)),
        throwsArgumentError,
      );
      await settle();
      expect(peer.heard, hasLength(heard));
    });

    test('follows changes somebody else made', () async {
      final a = filter('a');
      graph.transaction((tx) => tx.connect(a, graph.io));
      await settle();
      final revision = peer.host.edit([
        {
          'op': 'create',
          'node': {'id': 'other', 'type': 'aud.graph.oscillator'},
        },
        {'op': 'connect', 'from': 'other', 'to': 'a'},
        {'op': 'connectEvents', 'from': 'graph', 'to': 'other'},
      ]).revision;
      peer.sendDocument();
      graph.setParam(a, 'cutoff', 700);
      await turn();
      // The nodes the app holds are the same, its own edit is still in.
      expect(graph.nodes.first, a);
      final other = graph.nodeNamed('other')!;
      expect(other.handle, isNot(a.handle));
      expect(graph.connections.map((c) => c.from), [a.handle, other.handle]);
      expect(graph.eventConnections.single.to, other.handle);
      expect(graph.paramsOf(a)['cutoff'], 700);
      expect(revision, greaterThan(0));
      await settle();
      graph.transaction((tx) => tx.remove(other));
      await settle();
      expect(peer.host.nodeIds, ['a']);
      expect(errors, isEmpty);
    });

    test('names no node as one the instance has', () async {
      peer.host.edit([
        for (final id in ['n3', 'n4'])
          {
            'op': 'create',
            'node': {'id': id, 'type': 'aud.graph.oscillator'},
          },
      ]);
      final opening = AudRemoteGraph.open(
        AudGraphLink(send: peer.link.send, received: const Stream.empty()),
      );
      await expectLater(opening, throwsCode('AUD_ERROR_STATE', 'closed'));
      peer.sendDocument();
      await turn();
      expect(graph.nodes, hasLength(2));
      final node = graph.createNode('aud.graph.oscillator');
      expect(node.name, 'n5');
    });

    test('sends messages at a position and reports refused ones', () async {
      final tap = graph.createNode(
        AudTap.typeId,
        name: 'tap',
        inputChannels: const [1],
        outputChannels: const [1],
      );
      graph.transaction((tx) => tx.connect(tap, graph.io));
      await settle();
      graph.sendMessage(
        tap,
        AudTap.clear,
        at: const AudTimestamp.sample(5000),
        id: 7,
      );
      await settle();
      expect(peer.heard.last['at'], 5000);
      expect(peer.heard.last['event'], 7);
      expect(errors, isEmpty);
      graph.sendMessage(tap, AudOscMessage('/long', ['x' * 2000]));
      await settle();
      expect(errors, [isError('AUD_ERROR_CAPACITY')]);
    });

    test('fails what is awaited when the link closes', () async {
      final a = filter('a');
      final revision = graph.transaction((tx) => tx.connect(a, graph.io));
      final awaited = expectLater(
        graph.adopted(revision),
        throwsCode('AUD_ERROR_STATE', 'link'),
      );
      expect(graph.isClosed, isFalse);
      await peer.hangUp();
      await awaited;
      expect(graph.isClosed, isTrue);
      expect(() => osc('b'), throwsCode('AUD_ERROR_STATE'));
      expect(() => graph.transaction((_) {}), throwsCode('AUD_ERROR_STATE'));
      expect(
        () => graph.setParam(a, 'cutoff', 500),
        throwsCode('AUD_ERROR_STATE'),
      );
      await expectLater(
        graph.adopted(revision + 1),
        throwsCode('AUD_ERROR_STATE'),
      );
      // What it knew last can still be read.
      expect(graph.nodes, [a]);
      await graph.close();
    });

    test('close() completes what is awaited and leaves the instance', () async {
      final a = filter('a');
      graph.transaction((tx) => tx.connect(a, graph.io));
      await settle();
      final revision = graph.transaction((tx) => tx.disconnect(a, graph.io));
      final awaited = graph.adopted(revision);
      await graph.close();
      await awaited;
      await graph.close();
      expect(graph.isClosed, isTrue);
      expect(peer.host.nodeIds, ['a']);
    });
  });

  // ...........................................................................
  group('AudRemoteGraph with files and texts', () {
    late List<Map<String, Object?>> sent;
    late StreamController<Map<String, Object?>> answers;
    late AudRemoteGraph graph;

    List<Object?> lastEdits() => sent.last['edits']! as List;

    setUp(() async {
      sent = [];
      answers = StreamController();
      final opening = AudRemoteGraph.open(
        AudGraphLink(send: sent.add, received: answers.stream),
      );
      answers.add({
        'kind': 'document',
        'revision': 1,
        'document': {
          'schema': 1,
          'inputChannels': [2],
          'assets': [
            {'id': 'piano', 'path': 'piano.sfz'},
          ],
          'nodes': [
            {'id': 'sampler', 'type': 'aud.test.sampler'},
          ],
        },
        'types': [
          const AudNodeDescriptor(
            typeId: 'aud.test.sampler',
            capabilities: AudNodeCapabilities(strings: true),
            outputBuses: [AudBusDescriptor(id: 'out')],
            stringKeys: [AudStringKeyDescriptor(key: 4, id: 'file')],
          ).toJson(),
        ],
      });
      // An unknown kind of a later version is passed over.
      answers.add({'kind': 'news'});
      graph = await opening;
    });
    tearDown(() => graph.close());

    test('opens with the buses and defaults of the document', () {
      expect(sent, [
        {'kind': 'open'},
      ]);
      expect(graph.nodeTypes.single.typeId, 'aud.test.sampler');
      expect(graph.io.outputChannels, [2]);
      expect(graph.io.inputChannels, [2]);
      expect(graph.nodes.single.outputChannels, [2]);
      expect(graph.toDocument().assets.single.id, 'piano');
    });

    test('tells the instance of a file with every use', () {
      final sampler = graph.nodes.single;
      expect(graph.setString(sampler, 'file', 'asset:piano'), 0);
      expect(lastEdits(), [
        {'op': 'asset', 'id': 'piano', 'path': 'piano.sfz'},
        {
          'op': 'string',
          'node': 'sampler',
          'key': 'file',
          'value': 'asset:piano',
        },
      ]);
      expect(graph.stringsOf(sampler), {'file': 'asset:piano'});
      graph.setString(sampler, 4, 'plain');
      expect(lastEdits(), hasLength(1));
      expect(graph.stringsOf(sampler), {'file': 'plain'});
      expect(() => graph.setString(sampler, 5, ''), throwsArgumentError);
      expect(
        () => graph.setString(sampler, 'file', 'asset:x'),
        throwsArgumentError,
      );
    });

    test('creates nodes that name files', () {
      const preset = AudNodePreset(
        typeId: 'aud.test.sampler',
        strings: {'file': 'asset:organ'},
      );
      expect(
        () => graph.createNode('aud.test.sampler', preset: preset),
        throwsArgumentError,
      );
      graph.addAsset(const AudGraphAsset(id: 'organ', path: 'organ.sfz'));
      final node = graph.createNode('aud.test.sampler', preset: preset);
      // The setting of a node that waits goes along with it.
      graph.setString(node, 'file', 'asset:piano');
      expect(sent, hasLength(1));
      graph.transaction((tx) => tx.connect(node, graph.io));
      expect(lastEdits().map((edit) => (edit! as Map)['op']), [
        'asset',
        'create',
        'asset',
        'string',
        'connect',
      ]);
      expect(graph.toDocument().nodes.last.preset!.strings, {
        'file': 'asset:piano',
      });
    });

    test('passes over a message of a node that is gone', () async {
      final messages = <AudNodeMessage>[];
      graph.messages.listen(messages.add);
      for (final node in ['gone', 'sampler']) {
        answers.add({
          'kind': 'message',
          'node': node,
          'message': {'address': '/done', 'arguments': <Object?>[]},
        });
      }
      await turn();
      expect(messages.single.node, graph.nodes.single.handle);
      expect(messages.single.samplePosition, 0);
    });
  });
}
