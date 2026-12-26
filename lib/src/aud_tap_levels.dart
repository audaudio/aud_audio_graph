// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_core/aud_audio_core.dart';

import 'aud_node_message.dart';
import 'aud_tap.dart';

// #############################################################################
/// The levels of one channel of a tap, linear: 1 is 0 dBFS.
class AudTapLevels {
  /// Creates the levels of [channel].
  const AudTapLevels({
    required this.channel,
    required this.peak,
    required this.rms,
    required this.held,
    required this.clipped,
  });

  /// The levels a tap sent as [message], null for any other message. Also of
  /// a tap in another process, whose count of 64 bits is an [AudOscInt64].
  static AudTapLevels? fromMessage(AudNodeMessage message) {
    if (message.path != AudTap.levelsPath) return null;
    return switch (message.arguments) {
      [
        final int channel,
        final double peak,
        final double rms,
        final double held,
        final int clipped || AudOscInt64(value: final clipped),
      ] =>
        AudTapLevels(
          channel: channel,
          peak: peak,
          rms: rms,
          held: held,
          clipped: clipped,
        ),
      _ => null,
    };
  }

  /// Example levels for tests and docs.
  factory AudTapLevels.example({
    int? channel,
    double? peak,
    double? rms,
    double? held,
    int? clipped,
  }) => AudTapLevels(
    channel: channel ?? 0,
    peak: peak ?? 0.5,
    rms: rms ?? 0.25,
    held: held ?? 0.75,
    clipped: clipped ?? 0,
  );

  // ...........................................................................
  /// The channel of the tap.
  final int channel;

  /// The highest absolute sample since the last reading, or since the last
  /// message: no peak in between is lost.
  final double peak;

  /// The root mean square of the last 300 ms; it moves every 10 ms.
  final double rms;

  /// The highest absolute sample, held for a while, then falling by 20 dB
  /// per second until a sample is higher.
  final double held;

  /// The samples at or above the limit of the tap since it was prepared or
  /// cleared.
  final int clipped;

  /// Whether a sample reached the limit since the tap was prepared or
  /// cleared.
  bool get isClipped => clipped > 0;

  // ...........................................................................
  /// The levels as JSON.
  Map<String, Object?> toJson() => {
    'channel': channel,
    'peak': peak,
    'rms': rms,
    'held': held,
    'clipped': clipped,
  };

  @override
  bool operator ==(Object other) =>
      other is AudTapLevels &&
      other.channel == channel &&
      other.peak == peak &&
      other.rms == rms &&
      other.held == held &&
      other.clipped == clipped;

  @override
  int get hashCode => Object.hash(channel, peak, rms, held, clipped);

  @override
  String toString() =>
      'AudTapLevels($channel: peak $peak, rms $rms, held $held, '
      'clipped $clipped)';
}
