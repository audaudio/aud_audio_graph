// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'aud_graph_constants.dart';

// #############################################################################
/// The node `aud.graph.pan`: it places a signal between left and right.
///
/// A mono input moves between the two outputs at constant power, 3 dB down
/// on both sides in the middle. A stereo input is balanced: the side the
/// sound moves away from fades, the other one stays, so the middle changes
/// nothing. The node takes a mono source as mono only when it is created
/// with `inputChannels: const [1]`; with the default of two channels the
/// graph spreads the source to both sides and the node balances it, 3 dB
/// louder in the middle.
abstract final class AudPan {
  /// The type id of the node.
  static const String typeId = AUD_GRAPH_PAN_TYPE_ID;

  /// The parameter with the place, from -1 (left) over 0 (middle) to 1
  /// (right); it ramps.
  static const String pan = 'pan';
}
