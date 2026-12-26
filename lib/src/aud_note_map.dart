// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'aud_graph_constants.dart';

// #############################################################################
/// The node `aud.graph.note_map`: it passes on the MIDI of chosen channels,
/// of the notes only those within a range of keys, and shifts them.
///
/// A note off, a pressure and a bend of a note follow its note on, so a note
/// that is held while a parameter changes ends where it began. A note that
/// would leave the keys from 0 to 127 is dropped. Events that belong to no
/// MIDI channel pass unchanged.
abstract final class AudNoteMap {
  /// The type id of the node.
  static const String typeId = AUD_GRAPH_NOTE_MAP_TYPE_ID;

  /// The parameter with the channels the node takes, as a [mask]; all by
  /// default.
  static const String channels = 'channels';

  /// The parameter with the lowest key that passes, 0 by default.
  static const String lowKey = 'low_key';

  /// The parameter with the highest key that passes, 127 by default.
  static const String highKey = 'high_key';

  /// The parameter with the semitones the notes are shifted by, from -48 to
  /// 48.
  static const String shift = 'shift';

  /// The parameter with the MIDI channel everything leaves on, from 1 to 16;
  /// 0, the default, keeps the channel it came on.
  static const String channelOut = 'channel_out';

  /// The value of [AudNoteMap.channels] that takes the MIDI channels
  /// [channels], each from 1 to 16; throws a [RangeError] for another one.
  static double mask(Iterable<int> channels) {
    var mask = 0;
    for (final channel in channels) {
      RangeError.checkValueInInterval(channel, 1, 16, 'channels');
      mask |= 1 << (channel - 1);
    }
    return mask.toDouble();
  }
}
