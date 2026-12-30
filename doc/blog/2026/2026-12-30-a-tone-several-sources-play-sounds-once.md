<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# A tone several sources play sounds once

## Motivation

- A keyboard, a sequencer and an arpeggiator play one sampler. Two of them play
  the same key at the same time, and one lets go
- Until now the sampler got two note ons and, with the first note off, silence:
  the tone ended while the other source still held it
- To know who holds a tone, a node has to know who played it. The engine tells
  the event inputs of a node apart, but no node had more than one

## Strategy

- Every source gets an event input of its own, and a node in front of the target
  keeps who holds which tone
- First prove notes at several inputs in the engine, with a node of the tests,
  then build on them
- Whoever goes ends what it held, and only that: at its input
- Keep the rules apart from the graph, so that they can be tested without one

## The note merge

- `aud.graph.note_merge` has 64 event inputs and one event output. Of a tone the
  first note on leaves and the last note off
- In between, a note on strikes the tone again or is dropped. `retrigger` says
  which, per MIDI channel
- A hold is a flag of an input and no count: the engine keeps a running note
  once and closes it with one note off, and a count would outlive that
- A note off of an input that does not hold the tone is dropped while another
  one does, so a sender may end everything it ever began and harms nobody
- All notes off and its relatives end their channel for every input. Pedals and
  all the rest pass as they came
- Events sent ahead count when they sound, because the engine hands them over in
  that order. The node has no line of code for time

## Notes end at their input

- A released event source closed every note of its node. It closes those of its
  own input now
- A removed event connection left its notes sounding until the next stop,
  because no note off could come over it any more. The engine closes them. This
  is a change of behaviour for every node behind a connection
- `aud_graph_close_notes` ends what sounds at one input, in its place among the
  events. What waits for its time stays
- A program that is replaced before the audio thread saw it hands its removed
  connections on to the next one. One that was made again meanwhile was never
  gone for the audio thread, so it ends nothing

## Faults on the way

- A removed node hands on the note offs it gets while it goes. When it was
  created after the node it played, it ran behind that node in the block, and
  the note offs were lost: the notes sounded until the next stop
- The compiler puts such a node in front of its target again. Where a new
  connection made a circle of it, the route is given up and its notes end like
  those of a removed connection
- A note that began in MIDI 2.0 and ended in MIDI 1.0 stayed in the tracker of
  its node until the next stop, and 256 of them left no room for others. The
  tracker counts a note once now, whatever the kind

## The same from another process

- `AudRemoteGraph.sendMidi` played the first input of a node, at once. It takes
  an input, a sample position and an id now; `cancel` takes back what waits and
  `closeNotes` ends what sounds at an input
- The instance says that it can. Before one that cannot, a call that needs it
  throws and sends nothing
- `aud_graph_cancel` missed an event that came with it in one block and was due
  in that block: it never waited in the scheduler. It takes it out of the block
  now
- `aud_graph_cancel_ids` takes back a range of ids at once: who keeps a range to
  itself takes back all it sent and nothing of others

## Result

- 100,000 random messages at eight inputs, in both kinds of MIDI, give what a
  model of a few lines gives, and nothing ever sounds twice
- Ten recorded sequences give what `MidiNoteMatrix` of `aud_midi_state_matrix`
  gives for them, which keeps the same rules for one stream
- A test plays, closes, connects and disconnects while another thread renders:
  at the end no tone is open

## Open Points

- Two connections into one input are one source to the engine: when one goes,
  the notes of both end
- When the engine ends the notes of the target alone, e.g. at a target that asks
  for a reset with the transport, the node goes on holding them
- A mute per channel is not built
- The RealtimeSanitizer did not run: no compiler on the development machine has
  it. The debug watchdog found no allocation on the audio thread
