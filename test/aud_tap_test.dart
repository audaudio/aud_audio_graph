// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_graph/aud_audio_graph.dart';
import 'package:test/test.dart';

void main() {
  group('AudTap', () {
    test('names the node, its parameters and its messages', () {
      expect(AudTap.typeId, 'aud.graph.tap');
      expect(AudTap.hold, 'hold');
      expect(AudTap.limit, 'limit');
      expect(AudTap.interval, 'interval');
      expect(AudTap.levelsPath, '/levels');
      expect(AudTap.clear.address, '/clear');
      expect(AudTap.clear.arguments, isEmpty);
    });
  });
}
