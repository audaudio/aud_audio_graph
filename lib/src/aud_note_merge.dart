// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

import 'aud_graph_constants.dart';
import 'aud_note_map.dart';

// #############################################################################
/// The node `aud.graph.note_merge`: it takes the MIDI of several sources, each
/// on an event input of its own, and hands it on to one target, so that a tone
/// several of them play sounds once.
///
/// Of a tone - a group, a channel and a key - the first note on leaves and the
/// last note off. An input holds a tone from its note on to its note off, a
/// second note on adds nothing to that. A note off of an input that does not
/// hold the tone is dropped while another one does. All sound off, all notes
/// off and the modes that imply it end the tones of their channel for every
/// input. Everything else passes unchanged.
///
/// Give each source an input of its own: `connectEvents(source, merge, toPort:
/// 3)`, an event with the port 3, or an event source on it.
abstract final class AudNoteMerge {
  /// The type id of the node.
  static const String typeId = AUD_GRAPH_NOTE_MERGE_TYPE_ID;

  /// The number of event inputs, one per source.
  static const int inputs = AUD_NOTE_MERGE_NUM_INPUTS;

  /// The parameter with the channels, as a [mask], on which a note on of a
  /// tone that sounds strikes it again: a note off, then the note on. On the
  /// others it is dropped. All by default.
  static const String retrigger = 'retrigger';

  /// The value of [retrigger] for the MIDI channels [channels], each from 1 to
  /// 16; throws a [RangeError] for another one.
  static double mask(Iterable<int> channels) => AudNoteMap.mask(channels);
}
