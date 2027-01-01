<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->
# End what a removed node sent out

## Motivation

- A node can play out of the graph, to the host that renders it. When such a
  node was removed, something could sound on there for good:
  - a note the node had begun itself, like an arpeggiator does, never got a
    note off
  - a sustain pedal the node had passed on stayed down, so that even the notes
    that did get their note off went on
- The graph itself was silent by then, and nothing was left in it that could
  have ended the note

## Cause

- A removed node stays until its fade or its tail has passed. It kept its
  connection out of the graph that long, and the engine handed it the note offs
  of the notes it had received, for it to pass on
- That ends what came in and nothing else. The engine hands a node no note off
  for a note it began itself, and no pedal
- Once the node was done, the engine only forgot what the node had left outside

## Strategy

- Treat the connection of a removed node out of the graph like one that is
  removed alone. Since 1.8.2 the engine knows what left over each connection and
  ends exactly that
- End it at once and not when the node is done. A tail may last up to ten
  seconds, and so long the note would have gone on
- Cut the connection with the same block. Otherwise the node would pass on the
  note off of a note that has ended already

## What ends, and when

| What the removed node left outside | What leaves the graph, in the next block |
| --- | --- |
| a note it began itself | one note off |
| a note it passed on | one note off, no second one from the node |
| sustain or sostenuto that is not up | CC64 or CC66 with the value 0 |
| the same note as another connection | its own note off, the other goes on |

- What finds no room in the event output of the host follows with the block
  after, also when the node is gone by then
- It is the same for a transaction, for `aud_host_edit` and for `aud_host_load`,
  where the nodes of the document before go
- A removal that is rolled back, or whose commit fails, ends nothing

## What changes for a node with a tail

- Its audio tail is heard as before
- The events it plays during the tail reach the nodes behind it, but no longer
  the host. An echo of notes that leaves the graph stops with the removal

## Result

- The C interface did not change; the comment of `aud_graph_remove_node` says
  the rule
- The repair made the engine smaller: the step that forgot the entries of a
  finished node has nothing left to do and is gone
- Seven new native tests, and one that now covers a removal without a
  disconnection too. Five of them fail with the engine before. One lets nodes
  come and go while a thread plays
- All 306 native tests pass under AddressSanitizer with
  UndefinedBehaviorSanitizer, RealtimeSanitizer and ThreadSanitizer

## Limits and Open Points

- The engine keeps 256 notes and pedals outside the graph. One beyond that is
  not ended when its node goes, not even by the node
- A note a removed node began itself goes on in a node behind it, and outside if
  that one passes it on. The engine knows the input a note came in on and not who
  plays it, so it can not end that note alone
- A node that is reset when the transport stops or jumps, or when the graph
  stops, and forgets a note of its own with that, leaves it sounding as well
