<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->
# End what a reset node forgot

## Motivation

- A node can play out of the graph, to the host that renders it. The engine
  resets a node when the transport stops or jumps, if the node asks for it, and
  every node when the graph stops or is prepared again
- A note the node had begun itself, like an arpeggiator does, sounded on outside
  for good if the node forgot it with the reset. There was no note off in any of
  the blocks that followed
- A note that went straight from the event input of the graph to its output got
  none either when the graph stopped

## Cause

- With a reset the engine hands a node the note offs of the notes it received.
  That ends what came in, and what the node passed on, but not what it began
- A node is meant to end its own notes. One that only clears its memory in its
  reset has no way back: it no longer knows the note
- The engine has known what sounds outside since 1.8.2, but asked for it only
  when a connection or a node went

## Strategy

- Give the node the first chance. It gets the reset and one process call, in
  which it can end its notes itself or begin them again
- End the rest with the block after that call. What the node ended is no longer
  listed by then, so nothing ends twice
- Count the process call of the node and not the block of the graph. A node that
  needs blocks of a fixed size may get its next call some blocks later, and a
  node whose state is being saved waits as well. The engine would be too early
  for both if it only waited for one block
- Treat pedals like notes: a sustain pedal that stays down keeps the notes of an
  instrument sounding that did get their note off

## What ends, and when

| What sounds outside | Stop or jump of the transport | Stop or prepare of the graph |
| --- | --- | --- |
| from a node that is reset | after its next process call | after its next process call |
| from a node that is not reset | goes on | does not occur, all of them end |
| straight from the event input | goes on | with the first block |

- It ends with one note off, or with CC64 or CC66 and the value 0
- A note the node begins in the block of its reset goes on, also when it is one
  that it forgot a moment before
- What finds no room in the event output of the host follows with the block
  after

## What changes for a player

- A pedal that is pressed while the transport stops is lifted outside if it went
  through a node that is reset. It works again when it is pressed anew. The
  engine can not tell whether the node or the player pressed it

## Result

- The C interface did not change. The comments of `aud_graph_stop`,
  `aud_graph_prepare` and `aud_graph_transport` say the rule
- The engine needs one more flag per node and no memory on the audio thread
- Thirteen new native tests: every kind of reset with a node that forgets and
  one that ends its notes itself, fixed blocks, a parked node, pedals, little
  room outside and a node that is removed right after. Eleven fail with the
  engine before
- All 319 native tests pass under AddressSanitizer with
  UndefinedBehaviorSanitizer, RealtimeSanitizer and ThreadSanitizer

## Limits and Open Points

- The engine keeps 256 notes and pedals outside the graph. One beyond that is
  not ended by a reset
- A node that ends its notes later than in its next process call after the reset
  sends a second note off, which ends nothing
- A note a reset node forgot goes on in a node behind it that is not reset
  itself, and outside if that one passes it on. The engine knows the input a note
  came in on and not who plays it, so it can not end that note alone
