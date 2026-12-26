// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:async';

import 'package:aud_audio_core/aud_audio_core.dart';
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:test/test.dart';

/// A graph to test, the engine that renders it, and what lets time pass.
typedef GraphSubject = ({
  AudGraphClient graph,
  AudGraphFfi engine,
  Future<void> Function() settle,
});

/// The suite every [AudGraphClient] passes, whatever graph is behind it: an app
/// must not see which one it has. [create] makes a graph of [kind] with one mono
/// output and no input.
void testAudGraphClient(String kind, Future<GraphSubject> Function() create) {
  Matcher throwsCode(String name) => throwsA(
    isA<AudGraphException>().having((error) => error.name, 'name', name),
  );

  group('AudGraphClient of $kind', () {
    late GraphSubject subject;
    late AudGraphClient graph;
    setUp(() async {
      subject = await create();
      graph = subject.graph;
    });

    /// The level the engine renders.
    double level() =>
        AudOfflineRenderer(subject.engine)
            .render(frames: 256)
            .first
            .first
            .fold(0, (peak, v) => v.abs() > peak ? v.abs() : peak);

    /// A square wave of [amplitude]: its level is its amplitude.
    AudNode square(String name, double amplitude) => graph.createNode(
      'aud.graph.oscillator',
      name: name,
      outputChannels: const [1],
      preset: AudNodePreset(
        typeId: 'aud.graph.oscillator',
        params: {'waveform': 2, 'amplitude': amplitude},
      ),
    );

    test('describes the graph and its node types', () {
      expect(graph.io.isGraph, isTrue);
      expect(graph.io.name, 'graph');
      expect(graph.io.inputChannels, [1]);
      expect(graph.io.outputChannels, isEmpty);
      expect(
        graph.io.descriptor.toJson(),
        subject.engine.io.descriptor.toJson(),
      );
      expect(graph.nodes, isEmpty);
      expect(graph.nodeNamed('graph'), graph.io);
      expect(graph.nodeNamed('osc'), isNull);
      expect(graph.nodeTypes, subject.engine.nodeTypes);
    });

    test('builds a chain that sounds once it is adopted', () async {
      final osc = square('osc', 0.25);
      final gain = graph.createNode(
        'aud.core.gain',
        inputChannels: const [1],
        outputChannels: const [1],
      );
      expect(graph.nodes, [osc, gain]);
      expect(gain.name, 'n${gain.handle}');
      expect(graph.nodeNamed('osc'), osc);
      expect(graph.connections, isEmpty);
      final revision = graph.transaction((tx) {
        expect(tx.graph, graph);
        tx.connect(osc, gain);
        tx.connect(gain, graph.io, lowLatency: true);
        tx.connectEvents(graph.io, osc);
      });
      expect(revision, greaterThan(0));
      // What there was before any transaction.
      await graph.adopted(0);
      expect(graph.connections.map((c) => (c.from, c.to, c.lowLatency)), [
        (osc.handle, gain.handle, false),
        (gain.handle, 0, true),
      ]);
      expect(graph.eventConnections.single.to, osc.handle);
      var adopted = false;
      unawaited(graph.adopted(revision).then((_) => adopted = true));
      await Future<void>.delayed(Duration.zero);
      expect(adopted, isFalse);
      await subject.settle();
      expect(adopted, isTrue);
      await graph.adopted(revision);
      expect(level(), closeTo(0.25, 1e-6));
    });

    test('sets parameters, by index and by id', () async {
      final osc = square('osc', 0.25);
      // Before the first transaction, with it and after it.
      graph.setParam(osc, 'amplitude', 0.5);
      final first = graph.transaction((tx) => tx.connect(osc, graph.io));
      await subject.settle();
      await graph.adopted(first);
      expect(level(), closeTo(0.5, 1e-6));
      graph.setParam(osc, 1, 0.125);
      expect(graph.paramsOf(osc)['amplitude'], 0.125);
      await subject.settle();
      expect(level(), closeTo(0.125, 1e-6));
      graph.setParam(
        osc,
        'amplitude',
        0.75,
        rampFrames: 10,
        at: AudTimestamp.sample(subject.engine.samplePosition + 100),
      );
      await subject.settle();
      expect(level(), closeTo(0.75, 1e-6));
      expect(() => graph.setParam(osc, 'nothing', 0), throwsArgumentError);
      expect(() => graph.setParam(osc, 9, 0), throwsArgumentError);
    });

    test('removes, disconnects and connects again', () async {
      final a = square('a', 0.25);
      final b = square('b', 0.5);
      final mixer = graph.createNode(
        'aud.graph.mixer',
        name: 'mixer',
        inputChannels: List.filled(8, 1),
        outputChannels: const [1],
      );
      graph.transaction((tx) {
        tx
          ..connect(a, mixer)
          ..connect(b, mixer, toBus: 1)
          ..connect(mixer, graph.io)
          ..connectEvents(graph.io, a)
          ..connectEvents(graph.io, b);
      });
      await subject.settle();
      graph.transaction((tx) {
        tx
          ..disconnect(a, mixer)
          ..disconnectEvents(graph.io, a);
      });
      await subject.settle();
      expect(level(), closeTo(0.5, 1e-6));
      final last = graph.transaction((tx) {
        tx
          ..remove(b)
          ..connect(a, mixer, toBus: 1);
      });
      expect(graph.nodes, [a, mixer]);
      expect(graph.nodeNamed('b'), isNull);
      expect(graph.connections, hasLength(2));
      expect(graph.eventConnections, isEmpty);
      await subject.settle();
      await graph.adopted(last);
      expect(level(), closeTo(0.25, 1e-6));
      // The name is free again.
      final again = square('b', 0.125);
      expect(again, isNot(b));
    });

    test('changes the latency flag of a connection', () async {
      final osc = square('osc', 0.25);
      graph
        ..transaction((tx) => tx.connect(osc, graph.io))
        ..transaction((tx) => tx.connect(osc, graph.io, lowLatency: true));
      expect(graph.connections.single.lowLatency, isTrue);
      await subject.settle();
      expect(level(), closeTo(0.25, 1e-6));
    });

    test('takes back a transaction that throws', () async {
      final osc = square('osc', 0.25);
      graph.transaction((tx) => tx.connect(osc, graph.io));
      final connections = graph.connections;
      for (final (edits, code)
          in <(void Function(AudGraphTransaction), String)>[
            ((tx) => tx.disconnect(graph.io, osc), 'AUD_ERROR_NOT_FOUND'),
            ((tx) => tx.disconnectEvents(graph.io, osc), 'AUD_ERROR_NOT_FOUND'),
            (
              (tx) => tx.connect(osc, graph.io, fromBus: 3),
              'AUD_ERROR_INVALID_ARGUMENT',
            ),
            (
              (tx) => tx.connectEvents(graph.io, osc, toPort: 7),
              'AUD_ERROR_INVALID_ARGUMENT',
            ),
            ((tx) => tx.remove(graph.io), 'AUD_ERROR_INVALID_ARGUMENT'),
            ((tx) => tx.graph.transaction((_) {}), 'AUD_ERROR_STATE'),
          ]) {
        expect(
          () => graph.transaction((tx) {
            tx.disconnect(osc, graph.io);
            edits(tx);
          }),
          throwsCode(code),
        );
      }
      expect(
        () => graph.transaction((tx) {
          tx.remove(osc);
          throw const FormatException('mine');
        }),
        throwsFormatException,
      );
      expect(graph.connections, connections);
      expect(graph.nodes, [osc]);
      await subject.settle();
      expect(level(), closeTo(0.25, 1e-6));
    });

    test('keeps a node a failed transaction created', () async {
      late AudNode osc;
      expect(
        () => graph.transaction((tx) {
          osc = square('osc', 0.25);
          tx.connect(osc, graph.io);
          throw const FormatException();
        }),
        throwsFormatException,
      );
      expect(graph.nodes, [osc]);
      graph.transaction((tx) => tx.connect(osc, graph.io));
      await subject.settle();
      expect(level(), closeTo(0.25, 1e-6));
    });

    test('refuses nodes that do not fit', () {
      square('osc', 0.25);
      expect(() => square('osc', 0.25), throwsArgumentError);
      expect(
        () => graph.createNode('aud.core.gain', name: 'no id'),
        throwsArgumentError,
      );
      expect(
        () => graph.createNode('aud.nothing'),
        throwsCode('AUD_ERROR_UNKNOWN_TYPE'),
      );
      expect(
        () => graph.createNode('aud.core.gain', inputChannels: const [999]),
        throwsCode('AUD_ERROR_FORMAT'),
      );
      expect(
        () => graph.createNode(
          'aud.core.gain',
          preset: const AudNodePreset(
            typeId: 'aud.core.gain',
            params: {'nothing': 1},
          ),
        ),
        throwsArgumentError,
      );
    });

    test('sends messages and hears the answers', () async {
      final osc = square('osc', 0.25);
      final tap = graph.createNode(
        AudTap.typeId,
        name: 'tap',
        inputChannels: const [1],
        outputChannels: const [1],
      );
      expect(
        () => graph.sendMessage(tap, AudTap.clear),
        throwsCode('AUD_ERROR_STATE'),
      );
      graph.transaction((tx) {
        tx
          ..connect(osc, tap)
          ..connect(tap, graph.io);
      });
      await subject.settle();
      final messages = <AudNodeMessage>[];
      final subscription = graph.messages.listen(messages.add);
      graph.sendMessage(tap, AudTap.clear);
      graph.setParam(tap, AudTap.interval, 1 / 60);
      for (var i = 0; i < 4; i++) {
        await subject.settle();
      }
      expect(messages, isNotEmpty);
      expect(messages.first.node, tap.handle);
      expect(messages.first.path, AudTap.levelsPath);
      expect(
        () => graph.sendMessage(osc, AudOscMessage('/x')),
        throwsCode('AUD_ERROR_UNSUPPORTED'),
      );
      await subscription.cancel();
    });

    test('writes a document the engine loads', () async {
      final osc = square('osc', 0.25);
      graph.transaction((tx) {
        tx
          ..connect(osc, graph.io, lowLatency: true)
          ..connectEvents(graph.io, osc);
      });
      await subject.settle();
      final document = graph.toDocument(name: 'Mine');
      expect(document.name, 'Mine');
      expect(document.outputChannels, [1]);
      expect(document.nodes.single.id, 'osc');
      final loaded = AudGraphFfi.fromDocument(document, listen: false);
      addTearDown(loaded.dispose);
      loaded.start();
      AudOfflineRenderer(loaded).render(frames: 512);
      final output = AudOfflineRenderer(loaded).render(frames: 256);
      expect(output.first.first.first.abs(), closeTo(0.25, 1e-6));
    });

    test('knows no string of a node without one', () {
      final osc = square('osc', 0.25);
      expect(graph.stringsOf(osc), isEmpty);
      expect(() => graph.setString(osc, 'file', 'x'), throwsArgumentError);
    });
  });
}
