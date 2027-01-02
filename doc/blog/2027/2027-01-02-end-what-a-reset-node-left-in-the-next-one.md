<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->
# End what a reset node left in the next one

## Motivation

- A stop or a seek of the transport resets the nodes that ask for it, and no
  other. An arpeggiator asks for it, the instrument behind it may not
- At its reset the first node forgets what it plays. A note it had begun itself
  never got a note off, so the node behind it went on sounding for good, and
  with it everything that node passes its notes to
- A sustain or sostenuto pedal the first node had passed on stayed down as well.
  Every later note behind it then sounded on after its note off

## Cause

- What a reset node had sent out of the graph already ended. Only the way to
  another node was missing: the engine ended something there when its connection
  or its node went, and a reset node keeps both

## Strategy

- Each node remembers for every note and every pedal which node it came from. So
  the engine can end at a reset just what the reset node sent
- Mark it right before the next process call of the reset node. What the node
  ends itself in that call is done then. The next block ends the rest
- Mark as well what still waits for a node whose state is being saved or loaded

## What ends, and when

| What the next node holds | What it gets |
| --- | --- |
| a note the reset node forgot | one note off, in the block after |
| a note the reset node ends itself | that note off, no second one |
| sustain or sostenuto that is not up | CC64 or CC66 with the value 0 |
| a note the reset node begins again in that call | nothing, it goes on |
| a note or a pedal somebody else holds too | nothing, it goes on |

- A node with a fixed block size gets its process call later than the graph
  renders the next block. The engine waits for that call, as it does for a reset
  node whose own state is being saved
- A node that waits gets the forgotten note first and its note off one block
  later
- `aud_graph_stop` and `aud_graph_prepare` already closed the notes in every
  node. Now they also lift the pedals one node passed on to another

## What changes

- Who keeps a pedal down while the transport stops has to press it again, if it
  goes through a node that is reset. It was so outside the graph already
- A node that keeps a note through its reset on purpose loses it behind itself.
  A reset means that the node starts anew

## Result

- The C interface did not change. The comments of `aud_graph_transport` and
  `aud_graph_stop` say the new rule
- The engine needed one small function. It runs at a reset only and allocates
  nothing
- Sixteen new native tests, twelve of the first fourteen red before the change.
  To check them, the code was broken on purpose in six places, and every one is
  noticed
- 3,000 random runs with two players, fixed blocks, waiting nodes and resets:
  before, 1,502 notes were left hanging, now none. Where the two players use
  different pitches, no note ends early and none ends twice
- All 355 native tests pass under AddressSanitizer with
  UndefinedBehaviorSanitizer, RealtimeSanitizer and ThreadSanitizer

## Limits and Open Points

- The first note off of a pitch still ends it for everybody at an input. When
  the next node passes the note off on, it also ends the same note of somebody
  else further behind
- In a chain of several nodes that are all reset, each of them ends what it
  holds and passes that end on. The last one then gets several note offs for one
  note, as before, and now several times CC64 or CC66 with the value 0
- A pedal that comes straight from the event input of the graph to a node stays
  down in it after `aud_graph_stop`
