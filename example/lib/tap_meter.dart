// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'dart:async';
import 'dart:math';

import 'package:aud_audio_graph/aud_audio_graph_ffi.dart';
import 'package:material_ui/material_ui.dart';

// #############################################################################
/// Shows the levels a tap reads behind an oscillator and a pan. The example
/// opens no audio device: a timer renders the next frames offline, moves the
/// sound from side to side and swells it.
class TapMeter extends StatefulWidget {
  /// Creates the meter.
  const TapMeter({super.key});

  @override
  State<TapMeter> createState() => _TapMeterState();
}

class _TapMeterState extends State<TapMeter> {
  static const int _framesPerTick = 1600; // 30 ticks per second at 48 kHz

  final AudGraphFfi _graph = AudGraphFfi(
    maxFrames: 256,
    outputChannels: const [2],
  );
  late final AudNode _gain;
  late final AudNode _pan;
  late final AudNode _tap;
  late final Timer _timer;
  List<AudTapLevels> _levels = const [];
  int _ticks = 0;

  @override
  void initState() {
    super.initState();
    final osc = _graph.createNode('aud.graph.oscillator', name: 'osc');
    _gain = _graph.createNode(
      'aud.core.gain',
      name: 'gain',
      inputChannels: const [1],
      outputChannels: const [1],
    );
    _pan = _graph.createNode(
      AudPan.typeId,
      name: 'pan',
      inputChannels: const [1],
    );
    _tap = _graph.createNode(AudTap.typeId, name: 'tap');
    _graph.setParam(_tap, AudTap.hold, 1);
    _graph.setParam(_tap, AudTap.limit, -6);
    _graph.transaction((tx) {
      tx.connect(osc, _gain);
      tx.connect(_gain, _pan);
      tx.connect(_pan, _tap);
      tx.connect(_tap, _graph.io);
    });
    _graph.start();
    _timer = Timer.periodic(const Duration(milliseconds: 33), (_) => _tick());
  }

  // Renders the next frames and reads the levels they had.
  void _tick() {
    final seconds = _ticks++ / 30;
    final swell = 0.5 - 0.5 * cos(2 * pi * seconds / 4);
    _graph.setParam(_gain, 'gain', 2 * swell, rampFrames: _framesPerTick);
    _graph.setParam(
      _pan,
      AudPan.pan,
      sin(2 * pi * seconds / 6),
      rampFrames: _framesPerTick,
    );
    AudOfflineRenderer(_graph).render(frames: _framesPerTick);
    setState(() => _levels = _graph.tapLevels(_tap));
  }

  @override
  void dispose() {
    _timer.cancel();
    _graph.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => Column(
    crossAxisAlignment: CrossAxisAlignment.stretch,
    children: [
      for (final levels in _levels) ...[
        Text(
          '${levels.channel == 0 ? 'Left' : 'Right'}: '
          'peak ${_decibels(levels.peak)}, rms ${_decibels(levels.rms)}, '
          'held ${_decibels(levels.held)}, clipped ${levels.clipped}',
        ),
        SizedBox(height: 16, child: CustomPaint(painter: _BarPainter(levels))),
      ],
      TextButton(
        onPressed: () => _graph.sendMessage(_tap, AudTap.clear),
        child: const Text('Clear'),
      ),
    ],
  );
}

// .............................................................................
String _decibels(double level) => level < 1e-3
    ? '-inf dB'
    : '${(20 * log(level) / ln10).toStringAsFixed(1)} dB';

// The peak as a bar, the average inside it and the held peak as a line, from
// -60 to 0 dBFS.
class _BarPainter extends CustomPainter {
  const _BarPainter(this.levels);

  final AudTapLevels levels;

  @override
  void paint(Canvas canvas, Size size) {
    double x(double level) => level < 1e-3
        ? 0
        : size.width * (1 + 20 * log(level) / ln10 / 60).clamp(0, 1);
    void bar(double right, Color color) => canvas.drawRect(
      Rect.fromLTRB(0, 0, right, size.height),
      Paint()..color = color,
    );
    bar(size.width, const Color(0xFFE0E0E0));
    bar(x(levels.peak), const Color(0xFF81C784));
    bar(x(levels.rms), const Color(0xFF388E3C));
    final held = x(levels.held);
    canvas.drawRect(
      Rect.fromLTRB(max(0, held - 3), 0, held, size.height),
      Paint()
        ..color = levels.isClipped
            ? const Color(0xFFD32F2F)
            : const Color(0xFF1B5E20),
    );
  }

  @override
  bool shouldRepaint(_BarPainter oldDelegate) => oldDelegate.levels != levels;
}
