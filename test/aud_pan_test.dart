// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import 'package:aud_audio_core/aud_audio_core.dart';
import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:test/test.dart';

void main() {
  /// Renders ones through a pan that rests at [pan]; returns both factors.
  (double, double) factorsAt(double pan, {required int inputChannels}) {
    final graph = AudGraphFfi(listen: false, inputChannels: [inputChannels]);
    addTearDown(graph.dispose);
    final node = graph.createNode(
      AudPan.typeId,
      inputChannels: [inputChannels],
    );
    graph.setParam(node, AudPan.pan, pan);
    graph.transaction((tx) {
      tx.connect(graph.io, node);
      tx.connect(node, graph.io);
    });
    graph.start();
    final ones = Float32List(64)..fillRange(0, 64, 1);
    final [output] = AudOfflineRenderer(graph).render(
      frames: 64,
      inputs: [
        [for (var c = 0; c < inputChannels; c++) ones],
      ],
    );
    expect(output[0], everyElement(output[0].first));
    expect(output[1], everyElement(output[1].first));
    return (output[0].first, output[1].first);
  }

  group('AudPan', () {
    test('names the node and its parameter', () {
      expect(AudPan.typeId, 'aud.graph.pan');
      expect(AudPan.pan, 'pan');
    });

    test('moves a mono signal at constant power', () {
      for (final (pan, left, right) in [
        (-1.0, 1.0, 0.0),
        (-0.5, cos(pi / 8), sin(pi / 8)),
        (0.0, sqrt1_2, sqrt1_2),
        (0.5, sin(pi / 8), cos(pi / 8)),
        (1.0, 0.0, 1.0),
      ]) {
        final factors = factorsAt(pan, inputChannels: 1);
        expect(factors.$1, closeTo(left, 1e-6), reason: 'left at $pan');
        expect(factors.$2, closeTo(right, 1e-6), reason: 'right at $pan');
        expect(
          factors.$1 * factors.$1 + factors.$2 * factors.$2,
          closeTo(1, 1e-6),
        );
      }
      expect(factorsAt(-1, inputChannels: 1).$2, 0);
      expect(factorsAt(1, inputChannels: 1).$1, 0);
    });

    test('balances a stereo signal', () {
      for (final (pan, left, right) in [
        (-1.0, 1.0, 0.0),
        (-0.5, 1.0, sqrt1_2),
        (0.0, 1.0, 1.0),
        (0.5, sqrt1_2, 1.0),
        (1.0, 0.0, 1.0),
      ]) {
        final factors = factorsAt(pan, inputChannels: 2);
        expect(factors.$1, closeTo(left, 1e-6), reason: 'left at $pan');
        expect(factors.$2, closeTo(right, 1e-6), reason: 'right at $pan');
      }
      expect(factorsAt(-1, inputChannels: 2).$2, 0);
      expect(factorsAt(1, inputChannels: 2).$1, 0);
    });

    test('renders the golden sweep from left to right', () {
      final graph = AudGraphFfi(listen: false, maxFrames: 256);
      addTearDown(graph.dispose);
      final osc = graph.createNode('aud.graph.oscillator');
      final pan = graph.createNode(AudPan.typeId, inputChannels: const [1]);
      graph.setParam(pan, AudPan.pan, -1);
      graph.transaction((tx) {
        tx.connect(osc, pan);
        tx.connect(pan, graph.io);
      });
      graph.start();
      // 50 ms from the left to the right.
      graph.setParam(
        pan,
        AudPan.pan,
        1,
        rampFrames: 2400,
        at: const AudTimestamp.sample(600),
      );
      final wav = AudOfflineRenderer(graph)
          .renderWav(frames: 4800, blockSizes: const [256, 100, 37]);
      final file = File('test/goldens/pan_sweep.wav');
      if (Platform.environment['UPDATE_GOLDENS'] == '1') {
        AudWavFile.write(file.path, wav);
      }
      final golden = AudWavFile.read(file.path);
      expect(golden.frames, wav.frames);
      expect(golden.channels, hasLength(2));
      for (var c = 0; c < 2; c++) {
        for (var i = 0; i < wav.frames; i++) {
          expect(
            wav.channels[c][i],
            closeTo(golden.channels[c][i], 1e-5),
            reason: 'channel $c, frame $i',
          );
        }
      }
      expect(wav.channels[1].sublist(0, 600), everyElement(0));
      expect(wav.channels[0].sublist(3100), everyElement(0));
    });
  });
}
