// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_core/aud_audio_core.dart';
import 'package:aud_audio_graph/aud_audio_graph.dart';
import 'package:test/test.dart';

void main() {
  group('AudTapLevels', () {
    test('carries the levels of a channel', () {
      final levels = AudTapLevels.example(channel: 1);
      expect(levels.toJson(), {
        'channel': 1,
        'peak': 0.5,
        'rms': 0.25,
        'held': 0.75,
        'clipped': 0,
      });
      expect(
        '$levels',
        'AudTapLevels(1: peak 0.5, rms 0.25, held 0.75, clipped 0)',
      );
    });

    test('isClipped tells whether a sample reached the limit', () {
      expect(AudTapLevels.example().isClipped, isFalse);
      expect(AudTapLevels.example(clipped: 3).isClipped, isTrue);
    });

    test('fromMessage reads the message of a tap only', () {
      AudTapLevels? read(String path, List<Object?> arguments) =>
          AudTapLevels.fromMessage(
            AudNodeMessage(node: 2, message: AudOscMessage(path, arguments)),
          );
      expect(
        read(AudTap.levelsPath, [1, 0.5, 0.25, 0.75, 3]),
        AudTapLevels.example(channel: 1, clipped: 3),
      );
      // As it comes from another process
      expect(
        read(AudTap.levelsPath, [1, 0.5, 0.25, 0.75, const AudOscInt64(3)]),
        AudTapLevels.example(channel: 1, clipped: 3),
      );
      expect(read('/reduction', [1, 0.5, 0.25, 0.75, 3]), isNull);
      expect(read(AudTap.levelsPath, [1, 0.5]), isNull);
      expect(read(AudTap.levelsPath, ['1', 0.5, 0.25, 0.75, 3]), isNull);
    });

    test('compares by value', () {
      expect(AudTapLevels.example(), AudTapLevels.example());
      expect(AudTapLevels.example().hashCode, AudTapLevels.example().hashCode);
      for (final other in [
        AudTapLevels.example(channel: 1),
        AudTapLevels.example(peak: 1),
        AudTapLevels.example(rms: 1),
        AudTapLevels.example(held: 1),
        AudTapLevels.example(clipped: 1),
      ]) {
        expect(AudTapLevels.example() == other, isFalse);
      }
    });
  });
}
