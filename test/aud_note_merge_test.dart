// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_core/aud_audio_core.dart';
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:aud_midi_standard/aud_midi_standard.dart';
import 'package:test/test.dart';

void main() {
  late AudGraphFfi graph;
  setUp(() => graph = AudGraphFfi(listen: false));
  tearDown(() => graph.dispose());

  // What leaves [graph] through its event input while [play] sends.
  List<MidiMessage?> leaving(AudGraphFfi graph, void Function() play) {
    final left = <MidiMessage?>[];
    final heard = graph.notifications.listen((notification) {
      if (notification is AudEventNotification) {
        left.add((notification.event as AudUmpEvent).message);
      }
    });
    play();
    AudOfflineRenderer(graph).render(frames: 256);
    graph.pump();
    heard.cancel();
    return left;
  }

  AudEvent event(MidiMessage message, int port) =>
      AudUmpEvent.fromMessage(message, port: port).single;

  const on = MidiNoteOn(channel: 0, note: 60, velocity: 100);
  const again = MidiNoteOn(channel: 0, note: 60, velocity: 90);
  const off = MidiNoteOff(channel: 0, note: 60, velocity: 64);

  group('AudNoteMerge', () {
    test('names the node, its inputs and its parameter', () {
      final node = graph.createNode(AudNoteMerge.typeId);
      expect(node.descriptor.eventInputs.map((port) => port.id), [
        for (var n = 1; n <= AudNoteMerge.inputs; n++) 'in$n',
      ]);
      expect(node.descriptor.eventOutputs.single.id, 'out');
      expect(node.descriptor.params.single.id, AudNoteMerge.retrigger);
      expect(
        node.descriptor.params.single.defaultValue,
        AudNoteMerge.mask([for (var c = 1; c <= 16; c++) c]),
      );
    });

    test('mask(channels) sets a bit per channel', () {
      expect(AudNoteMerge.mask(const []), 0);
      expect(AudNoteMerge.mask(const [1, 3, 16]), 32773);
      expect(() => AudNoteMerge.mask(const [0]), throwsRangeError);
      expect(() => AudNoteMerge.mask(const [17]), throwsRangeError);
    });

    test('plays a tone of two inputs once', () {
      final merge = graph.createNode(AudNoteMerge.typeId);
      graph.transaction((tx) => tx.connectEvents(merge, graph.io));
      graph.start();
      void play(MidiMessage message, int port) =>
          graph.sendEvent(merge, event(message, port));
      expect(
        leaving(graph, () {
          play(on, 0);
          play(again, AudNoteMerge.inputs - 1);
        }),
        [on, off, again],
      );
      expect(leaving(graph, () => play(off, 0)), isEmpty);
      expect(leaving(graph, () => play(off, AudNoteMerge.inputs - 1)), [off]);
      // Another channel strikes again, this one drops.
      graph.setParam(
        merge,
        AudNoteMerge.retrigger,
        AudNoteMerge.mask(const [2]),
      );
      expect(
        leaving(graph, () {
          play(on, 0);
          play(again, 1);
        }),
        [on],
      );
    });

    test('keeps its inputs and its switch in a document', () {
      final merge = graph.createNode(AudNoteMerge.typeId, name: 'merge');
      final first = graph.createNode(AudNoteMap.typeId, name: 'first');
      final second = graph.createNode(AudNoteMap.typeId, name: 'second');
      graph.setParam(merge, AudNoteMerge.retrigger, 0);
      graph.transaction((tx) {
        tx.connectEvents(first, merge, toPort: 5);
        tx.connectEvents(second, merge, toPort: AudNoteMerge.inputs - 1);
        tx.connectEvents(merge, graph.io);
      });
      final document = AudGraphDocument.fromJson(graph.toDocument().toJson());
      final copy = AudGraphFfi.fromDocument(document, listen: false);
      addTearDown(copy.dispose);
      expect(copy.toDocument(), graph.toDocument());
      copy.start();
      expect(
        leaving(copy, () {
          copy.sendEvent(copy.nodeNamed('first')!, event(on, 0));
          copy.sendEvent(copy.nodeNamed('second')!, event(again, 0));
        }),
        [on],
      );
      // The headless host knows the node and takes the document.
      final host = AudHost(graph);
      addTearDown(host.dispose);
      final type = host.nodeTypes.singleWhere(
        (type) => type.typeId == AudNoteMerge.typeId,
      );
      expect(type.eventInputs, hasLength(AudNoteMerge.inputs));
      host.loadDocument(document);
      expect(
        host.saveDocument().eventConnections.map((c) => c.toPort),
        containsAll([5, AudNoteMerge.inputs - 1]),
      );
    });
  });
}
