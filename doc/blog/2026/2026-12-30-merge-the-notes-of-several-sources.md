<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->

# Merge the notes of several sources

## Motivation

- Several sources often play one instrument: a keyboard, a sequencer, a pad.
  When two of them hold the same key, the instrument gets two note ons, and the
  first note off ends the tone while the other source still holds it
- The graph had nodes that route notes, by channel and by key. None of them knew
  who holds a tone

## Strategy

- Every source plays an event input of its own, so the node knows it by the
  input alone
- The engine tracks the running notes of a node per input already. No node had
  more than one input, so these paths had never run: they were proven first,
  with a test node of eight inputs
- What holds a tone open is ended input by input. A source that goes leaves the
  tones of the others alone

## The node

- `aud.graph.note_merge` has 64 event inputs and one output. A tone begins with
  the first note on and ends with the last note off
- A note on of a tone that sounds strikes it again, or is dropped: the parameter
  `retrigger` is a mask of the channels
- An input holds a tone once. A second note on of the same input adds nothing,
  and one note off ends its hold
- A note off of an input that does not hold the tone changes nothing while
  another one does
- All notes off, and the modes that imply it, end the notes of their channel for
  every input. Everything else passes as it came, the pedals included
- The rules are a class without a graph, in a header of its own. A random test
  of 100,000 messages compares them with a second, shorter version of them

## A removed connection ends its notes

- This changes what an existing graph does. A note that came over an event
  connection stayed open when the connection was removed, for its note off had
  no way any more
- Now the block that adopts the edit ends the notes at that input, with one note
  off each. The tracker knows the input and not the connection, so the notes of
  another connection to the same input end too
- A connection that goes with the node in front of it is as before: that node
  hands on its note offs

## A call for one input

- `aud_graph_close_notes`, in Dart `AudGraph.closeNotes`, ends the notes of one
  event input of any node
- It has its place among the events sent. A note on sent before it for the next
  block ends too, one sent after it goes on

## A fault this found

- A node that is removed hands on its last note offs over its connections. The
  compiler kept these connections, but no longer the order they ask for: a
  target that was created before the node ran first, and the note offs were lost
- The tests had always created the sender first. A test that plays, switches and
  edits at random found it. The order now holds until the node is gone

## Result

- 50 new native tests under the address, the realtime and the thread sanitizer,
  among them one that edits the graph on one thread while another renders

## Open Points

- An event cancelled in the same block it was sent for still sounds: the call
  takes back only what waits. That was so before and holds for every node
- The node keeps 256 notes, all inputs together. A second one in front of an
  input has 256 of its own
