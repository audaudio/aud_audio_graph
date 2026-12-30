// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:async';
import 'dart:math';

import 'package:aud_audio_core/aud_audio_core.dart';
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:aud_midi_standard/aud_midi_standard.dart';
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

    Future<void> openWith({
      int params = 0,
      bool isOld = false,
      bool playsInputs = true,
    }) async {
      peer = AudHostPeer(
        params: params,
        isOld: isOld,
        playsInputs: playsInputs,
      );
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

    test('keeps no node whose removal a document overtook', () async {
      final a = filter('a');
      graph.transaction((tx) => tx.connect(a, graph.io));
      await settle();
      graph.transaction((tx) => tx.remove(a));
      // The instance loaded a preset before it read the edit.
      peer.sendDocument();
      await turn();
      expect(graph.nodes, isEmpty);
      final again = filter('a');
      expect(again, isNot(a));
      graph.transaction((tx) => tx.connectEvents(graph.io, again));
      await settle();
      expect(peer.host.describe().connections, isEmpty);
      expect(graph.connections, isEmpty);
      expect(graph.nodes, [again]);
      expect(errors, isEmpty);
    });

    group('a temporary node', () {
      AudNode tap() =>
          graph.createNode(AudTap.typeId, name: 'tap', isTemporary: true);

      test('plays, but no document has it', () async {
        final a = osc('a');
        graph.transaction((tx) => tx.connect(a, graph.io));
        await settle();
        final saved = peer.host.save();
        final node = tap();
        expect(graph.isTemporary(node), isTrue);
        expect(graph.isTemporary(a), isFalse);
        graph.transaction(
          (tx) => tx
            ..connect(a, node)
            ..connect(node, graph.io)
            ..connectEvents(graph.io, a),
        );
        graph.setParam(node, AudTap.interval, 0.5);
        await settle();
        expect(peer.host.nodeIds, ['a', 'tap']);
        expect(peer.host.isTemporary('tap'), isTrue);
        final document = peer.host.saveDocument();
        expect(document.nodes.single.id, 'a');
        expect(document.connections, hasLength(1));
        final here = graph.toDocument();
        expect(here.nodes.single.id, 'a');
        expect(here.connections, document.connections);
        expect(here.eventConnections, document.eventConnections);
        expect(graph.nodes, [a, node]);
        // It stays what it is when somebody else changes the graph.
        peer.sendDocument();
        await turn();
        expect(graph.nodes, [a, node]);
        expect(graph.isTemporary(node), isTrue);
        graph.transaction(
          (tx) => tx
            ..remove(node)
            ..disconnectEvents(graph.io, a),
        );
        await settle();
        expect(graph.isTemporary(node), isFalse);
        expect(peer.host.save(), saved);
        expect(errors, isEmpty);
      });

      test('of another editor is one here, too', () async {
        peer.host.edit([
          {
            'op': 'create',
            'node': {'id': 'preview', 'type': 'aud.graph.oscillator'},
            'temporary': true,
          },
        ]);
        peer.sendDocument();
        await turn();
        expect(graph.isTemporary(graph.nodeNamed('preview')!), isTrue);
        expect(graph.toDocument().nodes, isEmpty);
      });

      test('is any other for an instance of an older version', () async {
        await openWith(isOld: true);
        final node = tap();
        graph.transaction((tx) => tx.connect(node, graph.io));
        await settle();
        expect(graph.isTemporary(node), isFalse);
        expect(peer.host.saveDocument().nodes.single.id, 'tap');
        expect(graph.toDocument().nodes.single.id, 'tap');
        expect(errors, isEmpty);
      });
    });

    test('takes no node of somebody else for one that waits', () async {
      final mine = filter('a');
      peer.host.edit([
        {
          'op': 'create',
          'node': {'id': 'a', 'type': 'aud.graph.filter'},
        },
      ]);
      peer.sendDocument();
      await turn();
      graph.setParam(mine, 'cutoff', 999);
      await settle();
      final other = peer.host.describe().nodes.single;
      expect(other.preset!.params['cutoff'], isNot(999));
      graph.transaction((tx) => tx.connect(mine, graph.io));
      await settle();
      expect(errors, [isError('AUD_ERROR_INVALID_ARGUMENT', 'duplicate')]);
      expect(graph.nodes, hasLength(1));
      expect(graph.nodes, isNot(contains(mine)));
    });

    // Edits of the app and of somebody else, documents and answers in any
    // order: once everything arrived, the copy is the document.
    test('ends as the instance, whatever comes in between', () async {
      for (var seed = 0; seed < 60; seed++) {
        final random = Random(seed);
        await openWith(params: 64);
        T any<T>(List<T> list) => list[random.nextInt(list.length)];
        String name() => 'c${random.nextInt(8)}';
        AudNode? create() {
          final id = name();
          return graph.nodeNamed(id) == null ? filter(id) : null;
        }

        void editSome(AudGraphTransaction tx) {
          for (var i = random.nextInt(3); i >= 0; i--) {
            create();
            if (graph.nodes.isEmpty) return;
            final a = any(graph.nodes);
            switch (random.nextInt(5)) {
              case 0 || 1:
                tx.connect(a, any([...graph.nodes, graph.io]));
              case 2:
                tx.connectEvents(graph.io, a);
              case 3:
                tx.remove(a);
              case 4:
                if (graph.connections.isEmpty) continue;
                final c = any(graph.connections);
                AudNode end(int handle) => handle == 0
                    ? graph.io
                    : graph.nodes.firstWhere((node) => node.handle == handle);
                tx.disconnect(end(c.from), end(c.to));
            }
          }
        }

        void editElsewhere() {
          final ids = peer.host.nodeIds;
          final edit = switch (random.nextInt(3)) {
            0 => {
              'op': 'create',
              'node': {
                'id': name(),
                'type': 'aud.graph.filter',
                'inputChannels': [1],
                'outputChannels': [1],
              },
            },
            1 when ids.isNotEmpty => {'op': 'remove', 'node': any(ids)},
            _ when ids.isNotEmpty => {
              'op': 'param',
              'node': any(ids),
              'param': 'cutoff',
              'value': 5000,
            },
            _ => null,
          };
          try {
            if (edit != null) peer.host.edit([edit]);
          } on AudGraphException catch (_) {
            // A name that is taken: nothing changed.
          }
          peer.sendDocument();
        }

        final awaited = <Future<void>>[];
        for (var i = 0; i < 40; i++) {
          switch (random.nextInt(7)) {
            case 0:
              create();
            case 1 || 2:
              try {
                final revision = graph.transaction(editSome);
                awaited.add(graph.adopted(revision).catchError((_) {}));
              } on AudGraphException catch (_) {
                // E.g. a connection the same transaction cut before.
              }
            case 3:
              if (graph.nodes.isEmpty) continue;
              graph.setParam(
                any(graph.nodes),
                'cutoff',
                20.0 + random.nextInt(1000),
              );
            case 4:
              peer.step();
            case 5:
              await turn();
            case 6:
              editElsewhere();
          }
        }
        awaited.add(
          graph.adopted(graph.transaction((_) {})).catchError((_) {}),
        );
        await settle();
        await settle();
        await Future.wait(awaited);
        final copy = graph.toDocument();
        final there = peer.host.describe();
        Map<String, Object?> cutoffs(AudGraphDocument document) => {
          for (final node in document.nodes)
            node.id: node.preset?.params['cutoff']?.round() ?? 1000,
        };
        final reason = 'seed $seed';
        expect(cutoffs(copy), cutoffs(there), reason: reason);
        expect(
          copy.connections.map((c) => '$c'),
          unorderedEquals(there.connections.map((c) => '$c')),
          reason: reason,
        );
        expect(
          copy.eventConnections.map((c) => '$c'),
          unorderedEquals(there.eventConnections.map((c) => '$c')),
          reason: reason,
        );
        await graph.close();
      }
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

    test('plays MIDI on one node', () async {
      final map = graph.createNode(AudNoteMap.typeId, name: 'map');
      graph.transaction((_) {});
      await settle();
      graph
        ..sendMidi(map, const [0x90, 60, 100])
        ..sendMidi(map, const [0xC0, 5]);
      await settle();
      final [note, program] = peer.heard.sublist(peer.heard.length - 2);
      expect(note, {
        'kind': 'midi',
        'id': note['id'],
        'node': 'map',
        'bytes': [0x90, 60, 100],
      });
      expect(program['bytes'], [0xC0, 5]);

      final deaf = graph.createNode(
        'aud.graph.feedback',
        name: 'deaf',
        inputChannels: const [1],
        outputChannels: const [1],
      );
      expect(
        () => graph.sendMidi(deaf, const [0x90, 60, 100]),
        throwsCode('AUD_ERROR_STATE'),
      );
      graph.transaction((_) {});
      expect(
        () => graph.sendMidi(deaf, const [0x90, 60, 100]),
        throwsCode('AUD_ERROR_UNSUPPORTED'),
      );
      for (final bytes in const [
        <int>[],
        [60, 60, 100],
        [0xF8],
        [0x90, 60],
        [0x90, 128, 1],
        [0xC0, 1, 1],
      ]) {
        expect(
          () => graph.sendMidi(map, bytes),
          throwsCode('AUD_ERROR_INVALID_ARGUMENT'),
        );
      }
      graph.transaction((tx) => tx.remove(map));
      expect(
        () => graph.sendMidi(map, const [0x90, 60, 100]),
        throwsCode('AUD_ERROR_NOT_FOUND'),
      );
    });

    group('the inputs of a node', () {
      late AudNode merge;

      // A merge that hands on what its inputs play, out of the graph.
      Future<void> openMerge({bool playsInputs = true}) async {
        await openWith(playsInputs: playsInputs);
        merge = graph.createNode(AudNoteMerge.typeId, name: 'merge');
        graph.transaction((tx) => tx.connectEvents(merge, graph.io));
        await settle();
      }

      AudEvent midi(List<int> bytes) =>
          AudUmpEvent.fromMessage(MidiByteParser().add(bytes).single.message)
              .single;

      // What the merge handed on, with the frames from [start] on.
      List<(int, AudEvent)> played(int start) => [
        for (final (frame, event) in peer.played)
          (frame - start, AudUmpEvent((event as AudUmpEvent).packet)),
      ];

      test('play at the time that is named', () async {
        await openMerge();
        expect(graph.playsInputs, isTrue);
        final start = peer.graph.samplePosition;
        graph
          ..sendMidi(
            merge,
            const [0x90, 60, 100],
            port: 3,
            at: AudTimestamp.sample(start + 300),
          )
          ..sendMidi(
            merge,
            const [0x90, 62, 100],
            port: 63,
            at: AudTimestamp.sample(start + 40),
          )
          ..sendMidi(merge, const [0x90, 64, 100]);
        await settle();
        expect(played(start), [
          (0, midi(const [0x90, 64, 100])),
          (40, midi(const [0x90, 62, 100])),
          (300, midi(const [0x90, 60, 100])),
        ]);
        expect(peer.heard.sublist(peer.heard.length - 3), [
          for (final fields in [
            {
              'bytes': [0x90, 60, 100],
              'port': 3,
              'at': start + 300,
            },
            {
              'bytes': [0x90, 62, 100],
              'port': 63,
              'at': start + 40,
            },
            {
              'bytes': [0x90, 64, 100],
            },
          ])
            {'kind': 'midi', 'id': anything, 'node': 'merge', ...fields},
        ]);
        expect(errors, isEmpty);
      });

      test('take back what waits', () async {
        await openMerge();
        final late = AudTimestamp.sample(peer.graph.samplePosition + 800);
        graph
          ..sendMidi(merge, const [0x90, 60, 100], at: late, id: 5)
          ..sendMidi(merge, const [0x90, 61, 100], at: late, id: 6)
          ..sendMidi(merge, const [0x90, 62, 100], port: 1, at: late, id: 7)
          ..cancel(id: 5)
          ..cancel(node: merge, id: 6);
        await settle();
        expect(played(late.value - 800), [
          (800, midi(const [0x90, 62, 100])),
        ]);
        final later = AudTimestamp.sample(peer.graph.samplePosition + 500);
        graph
          ..sendMidi(merge, const [0x90, 63, 100], at: later)
          ..cancel(node: merge);
        await settle();
        expect(peer.played, hasLength(1));
        expect(() => graph.cancel(), throwsArgumentError);
        expect(errors, isEmpty);
      });

      test('close one by one', () async {
        await openMerge();
        graph
          ..sendMidi(merge, const [0x90, 60, 100])
          ..sendMidi(merge, const [0x90, 62, 100], port: 3);
        await settle();
        peer.played.clear();
        graph.closeNotes(merge, port: 3);
        await settle();
        expect(played(0).single.$2, midi(const [0x80, 62, 64]));
        graph.closeNotes(merge);
        await settle();
        expect(played(0).last.$2, midi(const [0x80, 60, 64]));
        expect(errors, isEmpty);
      });

      test('are checked before anything is sent', () async {
        await openMerge();
        final sent = peer.heard.length;
        const note = [0x90, 60, 100];
        for (final port in const [-1, 64]) {
          expect(
            () => graph.sendMidi(merge, note, port: port),
            throwsCode('AUD_ERROR_INVALID_ARGUMENT', 'input $port'),
          );
          expect(
            () => graph.closeNotes(merge, port: port),
            throwsCode('AUD_ERROR_INVALID_ARGUMENT'),
          );
        }
        expect(
          () => graph.sendMidi(merge, note, at: AudTimestamp.beat(1)),
          throwsArgumentError,
        );
        for (final id in const [-1, 0x1000000]) {
          expect(() => graph.sendMidi(merge, note, id: id), throwsRangeError);
          expect(() => graph.cancel(id: id), throwsRangeError);
        }
        final waits = graph.createNode(AudNoteMerge.typeId);
        expect(() => graph.closeNotes(waits), throwsCode('AUD_ERROR_STATE'));
        expect(() => graph.cancel(node: waits), throwsCode('AUD_ERROR_STATE'));
        await settle();
        expect(peer.heard.length, sent);
      });

      test('are no more than the first one for an older instance', () async {
        await openMerge(playsInputs: false);
        expect(graph.playsInputs, isFalse);
        final sent = peer.heard.length;
        const note = [0x90, 60, 100];
        for (final call in <void Function()>[
          () => graph.sendMidi(merge, note, port: 1),
          () => graph.sendMidi(merge, note, at: const AudTimestamp.sample(9)),
          () => graph.sendMidi(merge, note, id: 1),
          () => graph.cancel(node: merge),
          () => graph.closeNotes(merge),
        ]) {
          expect(call, throwsCode('AUD_ERROR_UNSUPPORTED'));
        }
        await settle();
        expect(peer.heard.length, sent);
        graph.sendMidi(merge, note);
        await settle();
        expect(played(0).single.$2, midi(note));
      });

      test('refuse what the instance refuses', () async {
        await openMerge();
        graph.sendMidi(merge, const [
          0x90,
          60,
          100,
        ], at: const AudTimestamp.sample(1 << 40));
        await settle();
        expect(errors, [isError('AUD_ERROR_LOOKAHEAD')]);
      });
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

    test('keeps the files of temporary nodes out of its document', () async {
      answers.add({
        'kind': 'document',
        'revision': 2,
        'document': graph.toDocument().toJson(),
        'temporary': const <String>[],
      });
      await turn();
      AudNode create(String id, {required bool isTemporary}) {
        graph.addAsset(AudGraphAsset(id: id, path: '$id.sfz'));
        return graph.createNode(
          'aud.test.sampler',
          preset: AudNodePreset(
            typeId: 'aud.test.sampler',
            strings: {'file': 'asset:$id'},
          ),
          isTemporary: isTemporary,
        );
      }

      Iterable<String> files() =>
          graph.toDocument().assets.map((asset) => asset.id);
      final organ = create('organ', isTemporary: true);
      final harp = create('harp', isTemporary: false);
      expect(files(), ['piano', 'harp']);
      // One of the document stays there, also when it is only tried.
      graph.setString(organ, 'file', 'asset:piano');
      expect(files(), ['piano', 'harp']);
      // A file both name is one of the document.
      graph.setString(harp, 'file', 'asset:organ');
      expect(files(), ['piano', 'organ', 'harp']);
      graph.setString(harp, 'file', 'asset:harp');
      // Nothing is left of the node, also if the instance told of it before.
      graph.setString(organ, 'file', 'asset:organ');
      graph.transaction((tx) => tx.connect(organ, graph.io));
      Map<String, Object?> node(String id, String file) => {
        'id': id,
        'type': 'aud.test.sampler',
        'preset': {
          'schema': 1,
          'type': 'aud.test.sampler',
          'strings': {'file': 'asset:$file'},
        },
      };
      Future<void> tell(List<String> names, List<String> temporary) async {
        answers.add({
          'kind': 'document',
          'revision': 3,
          'document': {
            'schema': 1,
            'inputChannels': [2],
            'assets': [
              for (final name in names) {'id': name, 'path': '$name.sfz'},
            ],
            'nodes': [for (final name in names) node('n-$name', name)],
          },
          'temporary': [for (final name in temporary) 'n-$name'],
        });
        await turn();
      }

      // That of another editor is none of the document either, until a node
      // that is saved has it.
      await tell(['piano', 'viola', 'organ'], ['viola', 'organ']);
      graph.transaction((tx) => tx.remove(organ));
      expect(files(), isNot(contains('viola')));
      expect(files(), isNot(contains('organ')));
      await tell(['piano', 'viola'], []);
      expect(files(), contains('viola'));
      expect(files(), isNot(contains('organ')));
    });

    test('prefers a file of the app to one of the document', () async {
      graph.addAsset(const AudGraphAsset(id: 'piano', path: 'mine.sfz'));
      // Another preset: its files replace those of the document before.
      answers.add({
        'kind': 'document',
        'revision': 2,
        'document': {
          'schema': 1,
          'inputChannels': [2],
          'assets': [
            {'id': 'piano', 'path': 'other.sfz'},
            {'id': 'harp', 'path': 'harp.sfz'},
          ],
          'nodes': [
            {'id': 'sampler', 'type': 'aud.test.sampler'},
          ],
        },
      });
      await turn();
      graph.setString(graph.nodes.single, 'file', 'asset:piano');
      expect((lastEdits().first! as Map)['path'], 'mine.sfz');
      expect(graph.toDocument().assets.map((asset) => asset.path), [
        'mine.sfz',
        'harp.sfz',
      ]);
    });

    test('reports what it cannot read and goes on', () async {
      final errors = <AudGraphException>[];
      final messages = <AudNodeMessage>[];
      graph.errors.listen(errors.add);
      graph.messages.listen(messages.add);
      // A level that is no number is null in JSON.
      for (final value in [null, 0.5]) {
        answers.add({
          'kind': 'message',
          'node': 'sampler',
          'message': {
            'address': '/level',
            'arguments': [
              {'f': value},
            ],
          },
        });
      }
      await turn();
      expect(errors, [isError('AUD_ERROR_INVALID_ARGUMENT', 'message')]);
      expect(messages, hasLength(1));
    });

    test('hears nothing more once the link failed', () async {
      answers.addError(const FormatException('broken'));
      answers.add({'kind': 'adopted', 'revision': 9});
      answers.add({'kind': 'result', 'id': 9, 'code': -1, 'message': 'late'});
      await turn();
      expect(graph.isClosed, isTrue);
    });

    test('open() waits for its answer and fails with it', () async {
      const document = {
        'schema': 1,
        'nodes': [
          {'id': 'a', 'type': 'aud.test.unknown'},
        ],
      };
      const strange = {
        'kind': 'document',
        'document': document,
        'types': <Object?>[],
      };
      const refused = {'kind': 'result', 'code': -1, 'message': 'no document'};
      for (final (answer, message) in [
        (strange, 'document that cannot be read'),
        (refused, 'no document'),
      ]) {
        final others = StreamController<Map<String, Object?>>();
        final opening = AudRemoteGraph.open(
          AudGraphLink(send: (_) {}, received: others.stream),
        );
        // Meant for somebody else on the same connection.
        others.add({'kind': 'document', 'document': document});
        others.add({'kind': 'result', 'id': 1, 'revision': 1});
        others.add({'kind': 'adopted', 'revision': 1});
        others.add(answer);
        await expectLater(
          opening,
          throwsCode('AUD_ERROR_INVALID_ARGUMENT', message),
        );
        expect(others.hasListener, isFalse);
      }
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
