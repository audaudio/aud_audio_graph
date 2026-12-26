// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:test/test.dart';

void main() {
  group('AudNoteMap', () {
    test('names the node and its parameters', () {
      final graph = AudGraphFfi(listen: false);
      addTearDown(graph.dispose);
      final node = graph.createNode(AudNoteMap.typeId);
      expect(node.descriptor.params.map((param) => param.id), [
        AudNoteMap.channels,
        AudNoteMap.lowKey,
        AudNoteMap.highKey,
        AudNoteMap.shift,
        AudNoteMap.channelOut,
      ]);
      expect(
        node.descriptor.param(AudNoteMap.channels)!.defaultValue,
        AudNoteMap.mask([for (var c = 1; c <= 16; c++) c]),
      );
    });

    test('mask(channels) sets a bit per channel', () {
      expect(AudNoteMap.mask(const []), 0);
      expect(AudNoteMap.mask(const [1, 3, 16]), 32773);
      expect(AudNoteMap.mask(const [2, 2]), 2);
      expect(() => AudNoteMap.mask(const [0]), throwsRangeError);
      expect(() => AudNoteMap.mask(const [17]), throwsRangeError);
    });
  });
}
