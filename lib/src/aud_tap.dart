// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'package:aud_audio_core/aud_audio_core.dart';

import 'aud_graph_constants.dart';

// #############################################################################
/// The node `aud.graph.tap`: it passes its audio through and shows it to
/// the control thread - `AudGraph.readTap` reads the recent samples,
/// `AudGraph.tapMeter` the level of the last block, `AudGraph.tapLevels`
/// the levels a meter shows. This class names its parameters and messages.
abstract final class AudTap {
  /// The type id of the node.
  static const String typeId = AUD_GRAPH_TAP_TYPE_ID;

  /// The parameter with the time a held peak stays before it falls by 20 dB
  /// per second, in seconds from 0 to 10; 1.5 by default.
  static const String hold = 'hold';

  /// The parameter with the level a sample counts as clipped from, in dBFS
  /// from -20 to 0; 0 by default.
  static const String limit = 'limit';

  // ...........................................................................
  /// The message that sets the count of the clipped samples to 0 and drops
  /// the held peak, for `AudGraph.sendMessage`.
  static final AudOscMessage clear = AudOscMessage('/clear');
}
