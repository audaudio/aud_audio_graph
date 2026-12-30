// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:test/test.dart';

void main() {
  group('AudNoteMerge', () {
    test('names the node, its inputs and its parameter', () {
      final graph = AudGraphFfi(listen: false);
      addTearDown(graph.dispose);
      final node = graph.createNode(AudNoteMerge.typeId);
      expect(node.descriptor.eventInputs.map((port) => port.id), [
        for (var n = 1; n <= AudNoteMerge.inputs; n++) 'in$n',
      ]);
      expect(node.descriptor.eventOutputs.single.id, 'out');
      expect(node.descriptor.params.single.id, AudNoteMerge.retrigger);
      expect(
        node.descriptor.param(AudNoteMerge.retrigger)!.defaultValue,
        AudNoteMerge.mask([for (var c = 1; c <= 16; c++) c]),
      );
    });

    test('mask(channels) sets a bit per channel', () {
      expect(AudNoteMerge.mask(const []), 0);
      expect(AudNoteMerge.mask(const [1, 3, 16]), 32773);
      expect(() => AudNoteMerge.mask(const [17]), throwsRangeError);
    });

    test('keeps its place in a document', () {
      final graph = AudGraphFfi(listen: false);
      addTearDown(graph.dispose);
      final split = graph.createNode(AUD_GRAPH_CHANNEL_SPLIT_TYPE_ID);
      final merge = graph.createNode(AudNoteMerge.typeId, name: 'merge');
      graph.transaction((tx) {
        tx.connectEvents(split, merge, toPort: AudNoteMerge.inputs - 1);
        tx.connectEvents(merge, graph.io);
      });
      graph.setParam(
        merge,
        AudNoteMerge.retrigger,
        AudNoteMerge.mask(const [2]),
      );
      final document = graph.toDocument();
      final other = AudGraphFfi.fromDocument(
        AudGraphDocument.fromJson(document.toJson()),
        listen: false,
      );
      addTearDown(other.dispose);
      expect(other.toDocument(), document);
      expect(other.eventConnections, hasLength(2));
      expect(other.paramsOf(other.nodeNamed('merge')!), {
        AudNoteMerge.retrigger: 2.0,
      });
    });
  });
}
