<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->
# End what a node holds of the one before it

## Motivation

- A node often plays another node: an arpeggiator plays an instrument, a split
  hands channels to several of them. When the first one was removed, the second
  could go on sounding for good:
  - A note the first node had begun itself never got a note off
  - A sustain pedal it had passed on stayed down, so the note off that did
    arrive ended nothing that could be heard
- The opposite happened as well. When two nodes played the same note into one
  input and one of them was removed, the note of the other was cut off
- A removed connection ended too much and too little: every note at that input,
  whoever played it, and no pedal

## Cause

- The engine kept the running notes of a node by the input they came in on. It
  did not know who played them, so it could end all of them or none
- A removed node therefore kept its connections until it had faded out, to pass
  on the note offs of what it had received. What it had begun itself was not
  among them

## Strategy

- Remember for every note and every pedal a node holds which connection it came
  over. A note two connections play is held by both
- Compare that with the connections of a program when the audio thread adopts
  it. What came over a connection that is no longer there ends, unless somebody
  else holds the same
- Treat the connections of a removed node like any other that is removed. They
  go at once, and nothing has to outlive them

## What ends, and when

| What the next node holds | What it gets with the next block |
| --- | --- |
| a note the removed node began itself | one note off |
| a note it passed on | one note off, no second one |
| sustain or sostenuto that is not up | CC64 or CC66 with the value 0 |
| a note or a pedal somebody else holds too | nothing, it goes on |
| a note of another connection, or one sent to the node directly | nothing |

- A note two of them hold ends with the first note off, as on any input, or when
  the last of them goes
- If the next node passes the note on, it ends there as well, in the nodes behind
  it and outside the graph
- A node whose state is being saved or loaded first gets what waited for it. Only
  then does the engine know what it holds, and ends it with the block after
- What finds no room in the events of the block follows with a later one

## What changes

- The events a removed node plays in its tail reach nobody. Its audio tail is
  heard as before
- A removed connection no longer cuts off what other connections play into the
  same input, and it lifts the pedals that went over it
- A connection that goes and comes back before the next block was never gone,
  whatever else changed at the same input

## Result

- The C interface did not change. The comments of `aud_graph_remove_node` and
  `aud_graph_disconnect_events` say the new rule
- Each node needs about 3.5 KB more, allocated with the node, and a note or a
  pedal costs about 5 ns more with ten notes held, measured on an Apple Silicon
  Mac. Nothing allocates on the audio thread
- The engine lost three mechanisms: the connections that outlived their node, the
  order of the nodes that made them work, and the lists of what had been removed
- Twenty-two new native tests. One lets nodes come and go in front of another one
  while a thread plays. To check the tests, the code was broken on purpose in
  seventeen places: fifteen are noticed, one showed a check nobody needed, which
  is gone, and one only costs time
- All 339 native tests pass under AddressSanitizer with
  UndefinedBehaviorSanitizer, RealtimeSanitizer and ThreadSanitizer

## Limits and Open Points

- A node remembers 288 notes and pedals. One that two connections hold counts
  twice; one beyond that does not end with its connection
- The release of an event source and `aud_graph_close_notes` still end every note
  at their input, whoever plays it
- A node that is reset with the transport and forgets a note it began leaves it
  sounding in a node behind it that is not reset itself. What the engine now
  remembers is enough to end that one too
