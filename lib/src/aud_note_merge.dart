// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'aud_graph_constants.dart';
import 'aud_note_map.dart';

// #############################################################################
/// The node `aud.graph.note_merge`: several sources, each on an event input of
/// its own, play one target, and every tone sounds once.
///
/// A tone begins with the first note on and ends with the last note off of the
/// inputs. An input holds a tone once, however often it strikes it, and ends no
/// tone it does not hold while another input does. A message that ends the
/// notes of a channel ends them for every input. Everything that is no note
/// passes unchanged, the pedals included.
///
/// Connect a source to the input `n` with `connectEvents(source, merge,
/// toPort: n)`, or play it with the port `n` of an event or an event source;
/// the ports count from 0 to [inputs] - 1.
abstract final class AudNoteMerge {
  /// The type id of the node.
  static const String typeId = AUD_GRAPH_NOTE_MERGE_TYPE_ID;

  /// The number of event inputs, one for each source.
  static const int inputs = AUD_NOTE_MERGE_NUM_INPUTS;

  /// The parameter with the channels, as a [mask], on which a note on of a tone
  /// that sounds strikes it again; on the others it is dropped. All by default.
  static const String retrigger = 'retrigger';

  /// The value of [retrigger] with the MIDI channels [channels], each from 1 to
  /// 16; throws a [RangeError] for another one.
  static double mask(Iterable<int> channels) => AudNoteMap.mask(channels);
}
