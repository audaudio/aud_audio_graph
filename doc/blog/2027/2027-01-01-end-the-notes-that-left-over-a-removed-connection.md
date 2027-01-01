<!--
@license
Copyright (c) Audanika. All Rights Reserved.

Use of this source code is governed by terms that can be
found in the LICENSE file in the root of this package.
-->
# End the notes that left over a removed connection

## Motivation

- An event connection can lead out of the graph, to the host that renders it:
  straight from its event input, or from a node
- When such a connection was removed while a note was held, the host never got
  the note off. The key came up later, but the way was gone by then, and
  whatever the host plays held the note for good
- It happened with `aud_host_load`, with `aud_host_edit` and with a
  transaction of one's own alike

## Cause

- The engine ends the notes of a removed connection at the input of the node it
  led to. It knows them, because it tracks the notes of every event input
- Out of the graph there is no such input. Events were handed on and forgotten

## Strategy

- Keep a list of what left the graph and has not ended, and end it when its
  connection goes
- Note the connection with each entry. At the input of a node the engine does
  not know who plays a note, so a removed connection ends them all. Here it
  knows, so a connection ends what left over it and nothing else
- Count a pedal as held too. A note off alone ends nothing for a receiver whose
  sustain pedal is down
- Stay within the realtime contract: the list has a fixed size and belongs to
  the graph, nothing is allocated while it renders

## What ends, and when

| What happens | What leaves the graph |
| --- | --- |
| a connection goes, a note is held on it | one note off, in the next block |
| the same note left over another one too | that one goes on until its note off |
| sustain or sostenuto is not up | CC64 or CC66 with the value 0 |
| the connection is back before the next block | nothing |
| the event output of the host is full | the rest, with the next block |

- The note offs stand at the start of the block, before what it plays
- A note ends in the kind of MIDI it began in, 1.0 or 2.0, a pedal as well
- An event the host had no room for never left. A note on that was dropped gets
  no note off, and a note off that was dropped leaves its note in the list
- It is the same for a host that renders through `aud_graph_render_host` and
  for one that takes `AUD_NOTIFY_EVENT`

## Limits

- The list takes 256 notes and pedals. A note beyond that leaves as before, but
  nothing ends it when its connection goes
- Pedals are lifted outside the graph only. At the input of a node a removed
  connection ends the notes, as it did before

## Result

- The C interface did not change; the comment of `aud_graph_disconnect_events`
  says the rule
- 20 new native tests. Two of them, for a load and for an edit, showed the fault
  before the repair; one lets connections come and go while a thread plays
- All 299 native tests pass under AddressSanitizer with
  UndefinedBehaviorSanitizer, RealtimeSanitizer and ThreadSanitizer

## Open Points

- A node that is removed keeps its connection until it is done and hands on the
  note offs it gets. A note it began itself, and a pedal it handed on, still do
  not end outside. That was so before and is not repaired here
